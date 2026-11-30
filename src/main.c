/* main.c -- command line and the one poll() loop.
 *
 *   ./chat --nick NAME [--port P] [--key PASSPHRASE] [--plain]
 *
 * One process, one thread. Every loop pass:
 *   1. send our beacon if 2 s have passed; drop instances silent for 10 s
 *   2. poll() the listening socket, the UDP socket, stdin and every peer
 *   3. handle whatever poll() said is readable
 * Nothing is ever read before poll() reports it, so nothing waits on one
 * peer while another has data (except inside one frame; see README limits).
 *
 * Connect rule: when we hear a beacon from an instance we have no connection
 * to, we connect only if OUR instance id is LOWER. So every pair of chats
 * gets exactly one TCP connection, and N chats form a full mesh.
 *
 * Every frame payload is encrypted (crypto.h) unless --plain is given. */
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

#define CONNECT_TIMEOUT_MS 1000
#define LINE_MAX_BYTES     4096    /* a longer typed line is sent in pieces */

/* Bytes typed on stdin that do not end in '\n' yet. */
struct line_buf {
    int open;                      /* 0 after EOF */
    char buf[LINE_MAX_BYTES];
    size_t len;
};

/* The whole program state. Owner: main() (static storage in main). */
struct app {
    const char *nick;              /* points into argv */
    uint32_t my_id;
    int listen_fd;
    struct discovery disc;
    struct peers peers;
    struct line_buf in;
};

/* Set by SIGINT/SIGTERM. The handler does nothing else: the loop sees the
 * flag and shuts down cleanly (BYE to everyone, close everything). */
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

/* The command line. Strings point into argv. */
struct options {
    const char *nick;
    uint16_t port;
    const char *key;               /* NULL = the default passphrase */
    int plain;
};

/* Returns 0, or -1 for a bad command line. */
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
        return -1;                 /* a key and no encryption: contradiction */
    return 0;
}

/* ---------- connections ---------- */

static int send_hello(struct app *a, int fd)
{
    uint8_t payload[HELLO_MAX_LEN];
    size_t n = hello_encode(payload, a->my_id, a->nick);

    return frame_send(fd, FT_HELLO, payload, (uint32_t)n);
}

/* Closes a connection. A peer that had joined gets exactly one "left" line:
 * after this it is no longer in the table, so it cannot be closed twice. */
static void close_peer(struct app *a, struct peer *p)
{
    if (p->hello_done)
        ui_status("%s left", p->nick);
    peers_remove(&a->peers, p);
}

/* The peer refused our key (or we refused its). If we know its instance id
 * (we connected to it), remember that, so we do not reconnect to it at
 * every beacon: one "refused" line instead of one every 2 s. */
static void mark_refused(struct app *a, const struct peer *p)
{
    struct heard *h = p->id != 0 ? discovery_find(&a->disc, p->id) : NULL;

    if (h != NULL)
        h->refused = 1;
}

/* Takes ownership of fd: adds it to the table and sends our HELLO. */
static void add_connection(struct app *a, int fd, uint32_t id)
{
    struct peer *p = peers_add(&a->peers, fd, id);

    if (p == NULL) {
        fprintf(stderr, "chat: too many peers, closing a new connection\n");
        close(fd);                 /* the table did not take it, so it is ours */
        return;
    }
    if (send_hello(a, fd) != 0)
        close_peer(a, p);
}

static void on_accept(struct app *a)
{
    int fd = accept(a->listen_fd, NULL, NULL);

    if (fd < 0)
        return;                    /* e.g. EINTR or the client gave up */
    add_connection(a, fd, 0);      /* id 0: its HELLO will tell us who it is */
}

/* The UDP socket is readable: one beacon. */
static void on_beacon(struct app *a)
{
    int is_new;
    struct heard *h = discovery_receive(&a->disc, now_ms(), &is_new);
    int fd;

    if (h == NULL)
        return;
    if (is_new)
        ui_status("found %s at %s:%u", h->nick, inet_ntoa(h->ip), (unsigned)h->tcp_port);

    /* The connect rule. */
    if (peers_find_id(&a->peers, h->id) != NULL)
        return;                    /* already connected to this instance */
    if (a->my_id > h->id)
        return;                    /* it has the lower id: it connects to us */
    if (h->refused)
        return;                    /* different key: trying again cannot help */

    fd = net_connect(h->ip, h->tcp_port, CONNECT_TIMEOUT_MS);
    if (fd < 0) {
        fprintf(stderr, "chat: connect to %s failed: %s (retrying at its next beacon)\n",
                h->nick, strerror(errno));
        return;
    }
    add_connection(a, fd, h->id);
}

/* Instances not heard for 10 s are gone: close their connection. */
static void expire_heard(struct app *a)
{
    uint32_t gone[HEARD_MAX];
    int n = discovery_expire(&a->disc, now_ms(), gone, HEARD_MAX);

    for (int i = 0; i < n; i++) {
        struct peer *p = peers_find_id(&a->peers, gone[i]);
        if (p != NULL)
            close_peer(a, p);      /* prints "* nick left" */
    }
}

static void on_hello(struct app *a, struct peer *p, const uint8_t *pl, uint32_t len)
{
    uint32_t id;
    char nick[NICK_MAX + 1];
    struct peer *other;

    if (hello_decode(pl, len, &id, nick) != FRAME_OK) {
        ui_status("refused a bad HELLO (only one side uses --plain?); closing that connection");
        mark_refused(a, p);
        close_peer(a, p);
        return;
    }
    if (p->hello_done)
        return;                    /* a second HELLO changes nothing */
    other = peers_find_id(&a->peers, id);
    if (id == a->my_id || (other != NULL && other != p)) {
        close_peer(a, p);          /* ourselves, or a second connection to it */
        return;
    }
    p->id = id;
    memcpy(p->nick, nick, sizeof nick);
    p->hello_done = 1;
    ui_status("%s joined", p->nick);
}

/* A peer socket is readable: read exactly one frame and act on it. */
static void on_peer(struct app *a, int fd)
{
    struct peer *p = peers_find_fd(&a->peers, fd);
    uint8_t type;
    uint8_t *payload;              /* owned here after RECV_OK: freed at the end */
    uint32_t len;
    int why = 0;
    int r;

    if (p == NULL)
        return;                    /* closed earlier in this loop pass */
    r = frame_recv(fd, &type, &payload, &len, &why);
    if (r == RECV_CLOSED || r == RECV_ERROR) {
        close_peer(a, p);
        return;
    }
    if (r == RECV_BAD) {
        ui_status("refused a frame from %s: %s; closing that connection",
                  p->hello_done ? p->nick : "a new connection", frame_result_str(why));
        if (why == FRAME_BAD_MAC)
            mark_refused(a, p);
        close_peer(a, p);
        return;
    }

    switch (type) {
    case FT_HELLO:
        on_hello(a, p, payload, len);
        break;
    case FT_MSG: {
        uint64_t ts;
        const char *text;
        size_t text_len;
        if (msg_decode(payload, len, &ts, &text, &text_len) != FRAME_OK) {
            ui_status("refused a bad message; closing that connection");
            close_peer(a, p);
            break;
        }
        ui_message(p->hello_done ? p->nick : "?", ts, text, text_len);
        break;
    }
    case FT_BYE:
        close_peer(a, p);          /* prints "* nick left" */
        break;
    default:
        break;                     /* unknown type: ignore, keep the connection */
    }
    free(payload);                 /* free(NULL) is fine for empty payloads */
}

/* ---------- typing ---------- */

/* Sends one text line to every peer. A peer whose write fails is closed;
 * the loop runs DOWNWARD because peers_remove moves the last entry into
 * the hole, and the last entry has then already been visited. */
static void send_text(struct app *a, const char *text, size_t len)
{
    static uint8_t payload[MSG_HEAD_LEN + LINE_MAX_BYTES];   /* owner: send_text */
    size_t n = msg_encode(payload, (uint64_t)time(NULL), text, len);

    for (int i = a->peers.count - 1; i >= 0; i--) {
        struct peer *p = &a->peers.list[i];
        if (frame_send(p->fd, FT_MSG, payload, (uint32_t)n) != 0)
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

/* stdin is readable: read what is there and handle every complete line. */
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
    if (r == 0) {                  /* Ctrl-D or end of a pipe: leave */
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
    if (in->len == sizeof in->buf) {   /* full and no newline: send it anyway */
        on_line(a, in->buf, in->len);
        in->len = 0;
    }
}

/* ---------- main ---------- */

static void install_signals(void)
{
    struct sigaction sa;

    signal(SIGPIPE, SIG_IGN);      /* writing to a dead peer gives EPIPE instead */
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;               /* no SA_RESTART: poll() returns EINTR at once */
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

int main(int argc, char **argv)
{
    static struct app a;           /* zeroed; about 4 KiB + tables */
    struct options opt;
    uint16_t port;
    const char *mode;

    if (parse_args(argc, argv, &opt) != 0) {
        usage();
        return 2;
    }
    a.nick = opt.nick;
    port = opt.port;
    if (opt.plain) {
        mode = "PLAIN TEXT (--plain): anyone on the network can read";
    } else {
        uint8_t key[CRYPTO_KEY_LEN];   /* wiped as soon as net.c has its copy */
        chat_key_from_passphrase(key, opt.key != NULL ? opt.key : CRYPTO_DEFAULT_PASSPHRASE);
        net_set_key(key);
        chat_wipe(key, sizeof key);
        mode = opt.key != NULL ? "encrypted (XChaCha20-Poly1305, your --key)"
                               : "encrypted (XChaCha20-Poly1305, DEFAULT key: use --key)";
    }
    setvbuf(stdout, NULL, _IOLBF, 0);   /* each line appears at once, also in a pipe */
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

        fds[0].fd = a.listen_fd;
        fds[1].fd = a.disc.fd;
        fds[2].fd = a.in.open ? STDIN_FILENO : -1;   /* poll() skips fd -1 */
        for (int i = 0; i < npeers; i++)
            fds[3 + i].fd = a.peers.list[i].fd;
        for (int i = 0; i < 3 + npeers; i++) {
            fds[i].events = POLLIN;
            fds[i].revents = 0;
        }

        /* Sleep until data arrives or the next beacon is due (at most 1 s). */
        wait = a.disc.next_send_ms - now_ms();
        if (wait < 0)
            wait = 0;
        if (wait > 1000)
            wait = 1000;
        r = poll(fds, (nfds_t)(3 + npeers), (int)wait);
        if (r < 0) {
            if (errno == EINTR)
                continue;          /* a signal: the while condition checks g_stop */
            perror("chat: poll");
            break;
        }

        /* Peers first. on_peer looks each fd up again, so a peer closed
         * earlier in this pass is simply skipped. */
        for (int i = 0; i < npeers; i++)
            if (fds[3 + i].revents & (POLLIN | POLLHUP | POLLERR))
                on_peer(&a, fds[3 + i].fd);
        if (fds[0].revents & POLLIN)
            on_accept(&a);
        if (fds[1].revents & POLLIN)
            on_beacon(&a);
        if (fds[2].revents & (POLLIN | POLLHUP | POLLERR))
            on_stdin(&a);
    }

    /* Clean shutdown: BYE to every peer, then close every fd. */
    while (a.peers.count > 0) {
        struct peer *p = &a.peers.list[a.peers.count - 1];
        (void)frame_send(p->fd, FT_BYE, NULL, 0);   /* it may be gone already */
        peers_remove(&a.peers, p);
    }
    discovery_close(&a.disc);
    close(a.listen_fd);
    net_set_key(NULL);             /* wipes the key */
    ui_status("bye");
    return 0;
}
