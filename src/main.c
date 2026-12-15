/* main.c -- command line, the connect rule and the one poll() loop.
 *   ./chat --nick NAME [--port P] [--key PASSPHRASE] [--plain]
 * One process, one thread: nothing is read before poll() says it is ready.
 * Connect rule: the LOWER instance id connects, so each pair gets one
 * connection; after 6 s the higher id connects anyway (for peers behind NAT). */
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "crypto.h"
#include "discovery.h"
#include "frame.h"
#include "net.h"
#include "peers.h"
#include "ui.h"

/* A failed connect is retried after RETRY_AFTER_MS, because each attempt
 * can freeze the loop for up to CONNECT_TIMEOUT_MS. A longer typed line
 * than LINE_MAX_BYTES is sent in pieces. */
#define CONNECT_TIMEOUT_MS 1000
#define FALLBACK_AFTER_MS  6000
#define HELLO_DEADLINE_MS  10000
#define RETRY_AFTER_MS     10000
#define LINE_MAX_BYTES     4096

/* Typed bytes that do not end in '\n' yet. open is 0 after end of input. */
struct line_buf {
    int open;
    char buf[LINE_MAX_BYTES];
    size_t len;
};

/* The whole program state (static in main). reached_by and reached_locally
 * record who has connected to us, for the "connect anyway" rule. */
struct app {
    const char *nick;
    uint32_t my_id;
    int listen_fd;
    struct discovery disc;
    struct peers peers;
    struct line_buf in;
    struct in_addr reached_by[16];
    int n_reached_by;
    int reached_locally;
};

/* Set by SIGINT/SIGTERM; the handler does nothing else. The loop sees the
 * flag and shuts down cleanly. */
static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void usage(void)
{
    fprintf(stderr, "usage: chat --nick NAME [--port P] [--key PASSPHRASE] [--plain]\n"
                    "  --nick NAME        1-31 characters, shown to the others\n"
                    "  --port P           TCP port to listen on (default 0 = any free port)\n"
                    "  --key PASSPHRASE   encrypt with this passphrase (default: \"%s\")\n"
                    "  --plain            no encryption: anyone on the network can read\n",
            CRYPTO_DEFAULT_PASSPHRASE);
}

/* The command line; strings point into argv, key NULL = default passphrase. */
struct options {
    const char *nick;
    uint16_t port;
    const char *key;
    int plain;
};

/* Returns -1 for a bad command line, also for --key together with --plain. */
static int parse_args(int argc, char **argv, struct options *o)
{
    memset(o, 0, sizeof *o);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--nick") == 0 && i + 1 < argc) {
            o->nick = argv[++i];
        } else if (strcmp(argv[i], "--key") == 0 && i + 1 < argc) {
            o->key = argv[++i];
            if (o->key[0] == '\0')
                return -1;
        } else if (strcmp(argv[i], "--plain") == 0) {
            o->plain = 1;
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            char *end;
            long v;
            errno = 0;
            v = strtol(argv[++i], &end, 10);
            if (errno != 0 || *end != '\0' || end == argv[i] || v < 0 || v > 65535)
                return -1;
            o->port = (uint16_t)v;
        } else {
            return -1;
        }
    }
    if (o->nick == NULL || !nick_valid(o->nick, strlen(o->nick)))
        return -1;
    if (o->plain && o->key != NULL)
        return -1;
    return 0;
}

/* ---------- connections ---------- */

/* Queues one frame and sends what the socket takes now.
 * -1 means: close this connection. */
static int send_frame(struct peer *p, uint8_t type, const uint8_t *payload, size_t len)
{
    size_t total;
    const uint8_t *frame = frame_build(type, payload, (uint32_t)len, &total);

    if (frame == NULL || peer_queue(p, frame, total) != 0)
        return -1;
    return peer_flush(p);
}

static int send_hello(struct app *a, struct peer *p)
{
    uint8_t payload[HELLO_MAX_LEN];
    size_t n = hello_encode(payload, a->my_id, a->nick);

    return send_frame(p, FT_HELLO, payload, n);
}

/* The only place that prints "left", once: after this the peer is no
 * longer in the table, so it cannot be closed twice. */
static void close_peer(struct app *a, struct peer *p)
{
    if (p->hello_done)
        ui_status("%s left", p->nick);
    peers_remove(&a->peers, p);
}

/* Different keys: remember it (if we know its id), so we do not reconnect
 * at every beacon. Without an id, reached_from() stops the retries. */
static void mark_refused(struct app *a, const struct peer *p)
{
    struct heard *h = p->id != 0 ? discovery_find(&a->disc, p->id) : NULL;

    if (h != NULL)
        h->refused = 1;
}

/* 1 if a connection from this address has come in: chats there can reach
 * us. All addresses of this machine (127.x and our LAN address) count as one. */
static int reached_from(const struct app *a, struct in_addr ip)
{
    if (discovery_is_local(ip))
        return a->reached_locally;
    for (int i = 0; i < a->n_reached_by; i++)
        if (a->reached_by[i].s_addr == ip.s_addr)
            return 1;
    return 0;
}

/* Takes over fd and sends our HELLO; a full table closes fd instead.
 * outgoing: 1 if we connected, 0 if we accepted. */
static void add_connection(struct app *a, int fd, uint32_t id, int outgoing)
{
    struct peer *p = peers_add(&a->peers, fd, id);

    if (p == NULL) {
        fprintf(stderr, "chat: too many peers, closing a new connection\n");
        close(fd);
        return;
    }
    p->outgoing = outgoing;
    p->since_ms = now_ms();
    if (send_hello(a, p) != 0)
        close_peer(a, p);
}

/* Records who reached us, then adds the connection with id 0: its HELLO
 * will tell us who it is. */
static void on_accept(struct app *a)
{
    struct sockaddr_in sa;
    socklen_t sl = sizeof sa;
    int fd = accept(a->listen_fd, (struct sockaddr *)&sa, &sl);

    if (fd < 0)
        return;
    if (discovery_is_local(sa.sin_addr))
        a->reached_locally = 1;
    else if (!reached_from(a, sa.sin_addr) && a->n_reached_by < 16)
        a->reached_by[a->n_reached_by++] = sa.sin_addr;
    add_connection(a, fd, 0, 0);
}

/* One beacon, then the connect rule. We do NOT connect if: already
 * connected; it refused our key; it has the lower id (unless 6 s passed and
 * it never reached us); or a connect to it failed less than 10 s ago. */
static void on_beacon(struct app *a)
{
    int is_new;
    long now = now_ms();
    struct heard *h = discovery_receive(&a->disc, now, &is_new);
    int fd;

    if (h == NULL)
        return;
    if (is_new)
        ui_status("found %s at %s:%u", h->nick, inet_ntoa(h->ip), (unsigned)h->tcp_port);

    if (peers_find_id(&a->peers, h->id) != NULL)
        return;
    if (h->refused)
        return;
    if (a->my_id > h->id &&
        (now - h->first_heard_ms < FALLBACK_AFTER_MS || reached_from(a, h->ip)))
        return;
    if (now < h->next_try_ms)
        return;

    /* A failure is reported once, not at every beacon. */
    fd = net_connect(h->ip, h->tcp_port, CONNECT_TIMEOUT_MS);
    if (fd < 0) {
        if (!h->connect_failed)
            fprintf(stderr, "chat: cannot connect to %s at %s:%u: %s (firewall or NAT on "
                            "its side?); trying again every %d s, and it may connect to us\n",
                    h->nick, inet_ntoa(h->ip), (unsigned)h->tcp_port, strerror(errno),
                    RETRY_AFTER_MS / 1000);
        h->connect_failed = 1;
        h->next_try_ms = now + RETRY_AFTER_MS;
        return;
    }
    h->connect_failed = 0;
    add_connection(a, fd, h->id, 1);
}

/* Closes connections with no HELLO after 10 s, so idle "nc" connections
 * cannot fill the table. Downward loop: close_peer moves entries. */
static void expire_silent(struct app *a)
{
    long now = now_ms();

    for (int i = a->peers.count - 1; i >= 0; i--) {
        struct peer *p = &a->peers.list[i];
        if (!p->hello_done && now - p->since_ms >= HELLO_DEADLINE_MS) {
            ui_status("closed a connection that sent no HELLO within %d s",
                      HELLO_DEADLINE_MS / 1000);
            close_peer(a, p);
        }
    }
}

/* Chats not heard for 10 s are gone: close their connection ("left"). */
static void expire_heard(struct app *a)
{
    uint32_t gone[HEARD_MAX];
    int n = discovery_expire(&a->disc, now_ms(), gone, HEARD_MAX);

    for (int i = 0; i < n; i++) {
        struct peer *p = peers_find_id(&a->peers, gone[i]);
        if (p != NULL)
            close_peer(a, p);
    }
}

/* A bad HELLO usually means only one side uses --plain. A second HELLO
 * changes nothing; a HELLO with our own id means we reached ourselves. */
static void on_hello(struct app *a, struct peer *p, const uint8_t *pl, uint32_t len)
{
    uint32_t id;
    char nick[NICK_MAX + 1];
    struct peer *other;
    int joined_before = 0;

    if (hello_decode(pl, len, &id, nick) != FRAME_OK) {
        ui_status("refused a bad HELLO (only one side uses --plain?); closing that connection");
        mark_refused(a, p);
        close_peer(a, p);
        return;
    }
    if (p->hello_done)
        return;
    if (id == a->my_id) {
        close_peer(a, p);
        return;
    }

    /* Both sides connected at once: keep the connection the LOWER id
     * started. Both compute the same answer, so both close the same one.
     * The loser is removed silently (no "left"). */
    other = NULL;
    for (int i = 0; i < a->peers.count; i++)
        if (&a->peers.list[i] != p && a->peers.list[i].id == id)
            other = &a->peers.list[i];
    if (other != NULL) {
        int p_by_lower = p->outgoing ? (a->my_id < id) : (id < a->my_id);
        int fd = p->fd;
        if (!p_by_lower) {
            peers_remove(&a->peers, p);
            return;
        }
        joined_before = other->hello_done;
        peers_remove(&a->peers, other);
        p = peers_find_fd(&a->peers, fd);
    }
    p->id = id;
    memcpy(p->nick, nick, sizeof nick);
    p->hello_done = 1;
    if (!joined_before)
        ui_status("%s joined", p->nick);
}

/* Acts on one whole frame; p may be closed afterwards. A message before
 * HELLO is refused; an unknown type is ignored. */
static void handle_frame(struct app *a, struct peer *p, uint8_t type,
                         const uint8_t *payload, uint32_t len)
{
    switch (type) {
    case FT_HELLO:
        on_hello(a, p, payload, len);
        break;
    case FT_MSG: {
        uint64_t ts;
        const char *text;
        size_t text_len;
        if (!p->hello_done || msg_decode(payload, len, &ts, &text, &text_len) != FRAME_OK) {
            ui_status("refused a %s; closing that connection",
                      p->hello_done ? "bad message" : "message sent before HELLO");
            close_peer(a, p);
            break;
        }
        ui_message(p->nick, ts, text, text_len);
        break;
    }
    case FT_BYE:
        close_peer(a, p);
        break;
    default:
        break;
    }
}

/* ONE read(), then every whole frame now in the buffer; half a frame waits
 * for the next read. payload is one static buffer reused for every frame:
 * nothing is allocated, and closing p cannot free it. The frame is consumed
 * before it is handled, and p is looked up again each time, because a
 * handler may close it. */
static void on_peer(struct app *a, int fd)
{
    static uint8_t payload[FRAME_MAX_PAYLOAD];
    struct peer *p = peers_find_fd(&a->peers, fd);
    ssize_t r;

    if (p == NULL)
        return;
    r = peer_read(p);
    if (r <= 0) {
        close_peer(a, p);
        return;
    }
    for (;;) {
        uint8_t type;
        uint32_t len;
        size_t used;
        int why = 0;
        int rc;

        p = peers_find_fd(&a->peers, fd);
        if (p == NULL)
            return;
        rc = frame_parse(p->in, p->in_len, &type, payload, &len, &used, &why);
        if (rc == RECV_MORE)
            return;
        if (rc == RECV_BAD) {
            ui_status("refused a frame from %s: %s; closing that connection",
                      p->hello_done ? p->nick : "a new connection", frame_result_str(why));
            if (why == FRAME_BAD_MAC)
                mark_refused(a, p);
            close_peer(a, p);
            return;
        }
        peer_consume(p, used);
        handle_frame(a, p, type, payload, len);
    }
}

/* ---------- typing ---------- */

/* Sends one line to every peer. Downward loop: closing a peer moves the
 * last entry into its place, and that one was already visited. */
static void send_text(struct app *a, const char *text, size_t len)
{
    static uint8_t payload[MSG_HEAD_LEN + LINE_MAX_BYTES];
    size_t n = msg_encode(payload, (uint64_t)time(NULL), text, len);

    for (int i = a->peers.count - 1; i >= 0; i--) {
        struct peer *p = &a->peers.list[i];
        if (send_frame(p, FT_MSG, payload, n) != 0)
            close_peer(a, p);
    }
}

static void list_peers(struct app *a)
{
    if (a->peers.count == 0)
        ui_status("no peers connected");
    for (int i = 0; i < a->peers.count; i++) {
        struct peer *p = &a->peers.list[i];
        struct sockaddr_in sa;
        socklen_t sl = sizeof sa;
        if (getpeername(p->fd, (struct sockaddr *)&sa, &sl) != 0)
            memset(&sa, 0, sizeof sa);
        ui_status("%s (id %08x) at %s:%u", p->hello_done ? p->nick : "(no HELLO yet)",
                  (unsigned)p->id, inet_ntoa(sa.sin_addr), (unsigned)ntohs(sa.sin_port));
    }
}

static void on_line(struct app *a, const char *line, size_t len)
{
    switch (ui_parse(line, len)) {
    case CMD_TEXT:    send_text(a, line, len); break;
    case CMD_PEERS:   list_peers(a); break;
    case CMD_HELP:    ui_help(); break;
    case CMD_QUIT:    g_stop = 1; break;
    case CMD_UNKNOWN: ui_status("unknown command, try /help"); break;
    case CMD_EMPTY:   break;
    }
}

/* Reads what was typed and handles every complete line. End of input
 * (Ctrl-D, end of a pipe) leaves; a full buffer with no newline is sent
 * as it is. */
static void on_stdin(struct app *a)
{
    struct line_buf *in = &a->in;
    ssize_t r = read(STDIN_FILENO, in->buf + in->len, sizeof in->buf - in->len);
    char *nl;

    if (r < 0) {
        if (errno != EINTR)
            g_stop = 1;
        return;
    }
    if (r == 0) {
        if (in->len > 0)
            on_line(a, in->buf, in->len);
        in->open = 0;
        g_stop = 1;
        return;
    }
    in->len += (size_t)r;
    while ((nl = memchr(in->buf, '\n', in->len)) != NULL) {
        size_t line_len = (size_t)(nl - in->buf);
        size_t rest = in->len - line_len - 1;
        on_line(a, in->buf, line_len);
        memmove(in->buf, nl + 1, rest);
        in->len = rest;
    }
    if (in->len == sizeof in->buf) {
        on_line(a, in->buf, in->len);
        in->len = 0;
    }
}

/* ---------- main ---------- */

/* SIGPIPE ignored: writing to a dead peer gives EPIPE instead of killing
 * us. No SA_RESTART, so Ctrl-C interrupts poll() at once. */
static void install_signals(void)
{
    struct sigaction sa;

    signal(SIGPIPE, SIG_IGN);
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

int main(int argc, char **argv)
{
    static struct app a;
    struct options opt;
    uint16_t port;
    const char *mode;

    if (parse_args(argc, argv, &opt) != 0) {
        usage();
        return 2;
    }
    a.nick = opt.nick;
    port = opt.port;

    /* The local copy of the key is wiped as soon as net.c has its own. */
    if (opt.plain) {
        mode = "PLAIN TEXT (--plain): anyone on the network can read";
    } else {
        uint8_t key[CRYPTO_KEY_LEN];
        chat_key_from_passphrase(key, opt.key != NULL ? opt.key : CRYPTO_DEFAULT_PASSPHRASE);
        net_set_key(key);
        chat_wipe(key, sizeof key);
        mode = opt.key != NULL ? "encrypted (XChaCha20-Poly1305, your --key)"
                               : "encrypted (XChaCha20-Poly1305, DEFAULT key: use --key)";
    }

    /* Line-buffered: each line appears at once, also in a pipe. */
    setvbuf(stdout, NULL, _IOLBF, 0);
    install_signals();

    if (discovery_random_id(&a.my_id) != 0) {
        perror("chat: random instance id");
        return 1;
    }
    a.listen_fd = net_listen(port, &port);
    if (a.listen_fd < 0) {
        perror("chat: TCP listen");
        return 1;
    }
    if (discovery_open(&a.disc, a.my_id, port, a.nick) != 0) {
        perror("chat: UDP port 47474");
        close(a.listen_fd);
        return 1;
    }
    peers_init(&a.peers);
    a.in.open = 1;
    ui_status("you are %s (id %08x), TCP port %u; looking for peers (UDP %d)",
              a.nick, (unsigned)a.my_id, (unsigned)port, DISC_PORT);
    ui_status("%s", mode);

    while (!g_stop) {
        struct pollfd fds[3 + PEERS_MAX];
        int npeers = a.peers.count;
        long wait;
        int r;

        discovery_send_if_due(&a.disc, now_ms());
        expire_heard(&a);
        expire_silent(&a);

        /* The poll list: listener, UDP socket, stdin (-1 after end of input,
         * poll skips it), then every peer; POLLOUT while it has bytes queued. */
        fds[0].fd = a.listen_fd;
        fds[1].fd = a.disc.fd;
        fds[2].fd = a.in.open ? STDIN_FILENO : -1;
        for (int i = 0; i < npeers; i++)
            fds[3 + i].fd = a.peers.list[i].fd;
        for (int i = 0; i < 3 + npeers; i++) {
            fds[i].events = POLLIN;
            fds[i].revents = 0;
        }
        for (int i = 0; i < npeers; i++)
            if (a.peers.list[i].out_len > 0)
                fds[3 + i].events |= POLLOUT;

        /* Sleep until something is ready or the next beacon is due (at most
         * 1 s). EINTR is a signal: the while condition checks g_stop. */
        wait = a.disc.next_send_ms - now_ms();
        if (wait < 0)
            wait = 0;
        if (wait > 1000)
            wait = 1000;
        r = poll(fds, (nfds_t)(3 + npeers), (int)wait);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            perror("chat: poll");
            break;
        }

        /* Peers first. Each fd is looked up again, so a peer closed earlier
         * in this pass is skipped. */
        for (int i = 0; i < npeers; i++) {
            struct peer *p;
            if (fds[3 + i].revents & (POLLIN | POLLHUP | POLLERR))
                on_peer(&a, fds[3 + i].fd);
            p = peers_find_fd(&a.peers, fds[3 + i].fd);
            if (p != NULL && (fds[3 + i].revents & POLLOUT) && peer_flush(p) != 0)
                close_peer(&a, p);
        }
        if (fds[0].revents & POLLIN)
            on_accept(&a);
        if (fds[1].revents & POLLIN)
            on_beacon(&a);

        /* POLLNVAL too: macOS cannot poll stdin from /dev/null; read() then
         * returns 0, end of input. */
        if (fds[2].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))
            on_stdin(&a);
    }

    /* Clean shutdown: BYE to every peer, close every fd, free every buffer,
     * wipe the key. A peer that is not reading may miss the BYE, but still
     * sees the connection close. */
    while (a.peers.count > 0) {
        struct peer *p = &a.peers.list[a.peers.count - 1];
        (void)send_frame(p, FT_BYE, NULL, 0);
        peers_remove(&a.peers, p);
    }
    discovery_close(&a.disc);
    close(a.listen_fd);
    net_set_key(NULL);
    ui_status("bye");
    return 0;
}
