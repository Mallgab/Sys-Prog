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
 * Exception: if 6 s after its first beacon the lower one still has not
 * connected, the higher one connects anyway. That happens when the lower
 * one cannot reach us (it sits behind NAT, e.g. Linux on a Chromebook or in
 * WSL, or our firewall blocks it), but we can reach it. Not if anything at
 * its address ever connected to us: then it CAN reach us, and it stayed
 * away for a reason (e.g. it refused our key). If both connect at
 * once, both sides keep the connection the LOWER id started (on_hello).
 *
 * Every frame payload is encrypted (crypto.h) unless --plain is given.
 * Writes never block: frames wait in each peer's output buffer (peers.h),
 * and a file goes out one 32 KiB chunk per loop pass (filexfer.h). */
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
#include "filexfer.h"
#include "frame.h"
#include "net.h"
#include "peers.h"
#include "ui.h"

#define CONNECT_TIMEOUT_MS 1000
#define FALLBACK_AFTER_MS  6000    /* higher id connects after this long */
#define HELLO_DEADLINE_MS  10000   /* a connection must say HELLO by then */
#define RETRY_AFTER_MS     10000   /* after a failed connect (each try can
                                      freeze the loop for up to 1 s) */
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
    uint32_t next_file_id;         /* the last file id we used */
    struct in_addr reached_by[16]; /* other machines that have connected to us */
    int n_reached_by;
    int reached_locally;           /* a chat on this machine has connected to us */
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

/* Queues one frame for p and writes what the socket takes now.
 * Returns 0, or -1 if the connection should be closed. */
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

/* Closes a connection. A peer that had joined gets exactly one "left" line:
 * after this it is no longer in the table, so it cannot be closed twice.
 * A file still coming from it is deleted (by peers_remove). */
static void close_peer(struct app *a, struct peer *p)
{
    if (p->recv.active)
        ui_status("stopped receiving %s from %s; deleted the partial file",
                  p->recv.path, p->nick);
    if (p->send.active)
        ui_status("stopped sending %s to %s", p->send.name, p->nick);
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

    /* If it connected to us we may not know its id, but then we will not
     * "connect anyway" to it either: see reached_from(). */
    if (h != NULL)
        h->refused = 1;
}

/* 1 if some connection from this address has come in: chats there can
 * reach us, so they do not need the "connect anyway" rule. */
static int reached_from(const struct app *a, struct in_addr ip)
{
    /* One machine can be heard as 127.0.0.1 AND as its LAN address (Linux
     * delivers both broadcasts), so all its addresses count as one. */
    if (discovery_is_local(ip))
        return a->reached_locally;
    for (int i = 0; i < a->n_reached_by; i++)
        if (a->reached_by[i].s_addr == ip.s_addr)
            return 1;
    return 0;
}

/* Takes ownership of fd: adds it to the table and sends our HELLO.
 * outgoing: 1 if we connected, 0 if we accepted. */
static void add_connection(struct app *a, int fd, uint32_t id, int outgoing)
{
    struct peer *p = peers_add(&a->peers, fd, id);

    if (p == NULL) {
        fprintf(stderr, "chat: too many peers, closing a new connection\n");
        close(fd);                 /* the table did not take it, so it is ours */
        return;
    }
    p->outgoing = outgoing;
    p->since_ms = now_ms();
    if (send_hello(a, p) != 0)
        close_peer(a, p);
}

static void on_accept(struct app *a)
{
    struct sockaddr_in sa;
    socklen_t sl = sizeof sa;
    int fd = accept(a->listen_fd, (struct sockaddr *)&sa, &sl);

    if (fd < 0)
        return;                    /* e.g. EINTR or the client gave up */
    if (discovery_is_local(sa.sin_addr))
        a->reached_locally = 1;
    else if (!reached_from(a, sa.sin_addr) && a->n_reached_by < 16)
        a->reached_by[a->n_reached_by++] = sa.sin_addr;
    add_connection(a, fd, 0, 0);   /* id 0: its HELLO will tell us who it is */
}

/* The UDP socket is readable: one beacon. */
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

    /* The connect rule. */
    if (peers_find_id(&a->peers, h->id) != NULL)
        return;                    /* already connected to this instance */
    if (h->refused)
        return;                    /* different key: trying again cannot help */
    if (a->my_id > h->id &&
        (now - h->first_heard_ms < FALLBACK_AFTER_MS || reached_from(a, h->ip)))
        return;                    /* it has the lower id: it connects to us */
    if (now < h->next_try_ms)
        return;                    /* failed recently: do not freeze the loop again */

    fd = net_connect(h->ip, h->tcp_port, CONNECT_TIMEOUT_MS);
    if (fd < 0) {
        if (!h->connect_failed)    /* say it once, not at every beacon */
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

/* A connection that has not sent HELLO 10 s after it was opened is closed.
 * Otherwise 32 idle "nc" connections would fill the table and keep every
 * real chat out. Downward loop: close_peer moves entries. */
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
    int joined_before = 0;

    if (hello_decode(pl, len, &id, nick) != FRAME_OK) {
        ui_status("refused a bad HELLO (only one side uses --plain?); closing that connection");
        mark_refused(a, p);
        close_peer(a, p);
        return;
    }
    if (p->hello_done)
        return;                    /* a second HELLO changes nothing */
    if (id == a->my_id) {
        close_peer(a, p);          /* we connected to ourselves */
        return;
    }
    other = NULL;                  /* another connection to the same instance? */
    for (int i = 0; i < a->peers.count; i++)
        if (&a->peers.list[i] != p && a->peers.list[i].id == id)
            other = &a->peers.list[i];
    if (other != NULL) {
        /* Both sides connected at once. Keep the connection the LOWER id
         * started: both sides compute the same answer, so both close the
         * same one. p was started by the lower id if we started it and we
         * are lower, or it started it and it is lower. */
        int p_by_lower = p->outgoing ? (a->my_id < id) : (id < a->my_id);
        int fd = p->fd;
        if (!p_by_lower) {
            peers_remove(&a->peers, p);    /* silently: other stays */
            return;
        }
        joined_before = other->hello_done;
        peers_remove(&a->peers, other);    /* silently: p takes over */
        p = peers_find_fd(&a->peers, fd);  /* removing moved the entries */
    }
    p->id = id;
    memcpy(p->nick, nick, sizeof nick);
    p->hello_done = 1;
    if (!joined_before)
        ui_status("%s joined", p->nick);
}

/* FILE_BEGIN / FILE_DATA / FILE_END from p. Returns -1 only for a payload
 * that breaks the format (the caller closes the connection); a transfer
 * that fails is stopped and reported, but the chat goes on. */
static int on_file_frame(struct app *a, struct peer *p, uint8_t type,
                         const uint8_t *pl, uint32_t len)
{
    struct xfer_in *x = &p->recv;
    const char *why = "";
    uint32_t id;
    (void)a;

    if (!p->hello_done)
        return -1;                 /* files only after HELLO */
    if (type == FT_FILE_BEGIN) {
        uint64_t size;
        char name[FILE_NAME_MAX + 1];
        if (file_begin_decode(pl, len, &id, &size, name) != FRAME_OK)
            return -1;             /* includes unsafe names like "../x" */
        if (x->active) {
            ui_status("%s started a new file; deleted the unfinished %s", p->nick, x->path);
            xfer_in_abort(x);
        }
        if (xfer_in_begin(x, id, size, name, &why) != 0)
            ui_status("cannot save %s from %s: %s", name, p->nick, why);
        else
            ui_status("receiving %s from %s (%llu bytes)", x->path, p->nick,
                      (unsigned long long)size);
    } else if (type == FT_FILE_DATA) {
        const uint8_t *data;
        size_t n;
        if (file_data_decode(pl, len, &id, &data, &n) != FRAME_OK)
            return -1;
        if (!x->active || id != x->id)
            return 0;              /* a transfer we did not start: ignore */
        if (xfer_in_data(x, data, n, &why) != 0) {
            ui_status("stopped receiving %s from %s: %s; deleted it", x->path, p->nick, why);
            xfer_in_abort(x);
        }
    } else {
        uint8_t hash[FILE_HASH_LEN];
        if (file_end_decode(pl, len, &id, hash) != FRAME_OK)
            return -1;
        if (!x->active || id != x->id)
            return 0;
        if (xfer_in_end(x, hash, &why) == 0)
            ui_status("received %s (%llu bytes, hash OK)", x->path,
                      (unsigned long long)x->size);
        else
            ui_status("%s from %s: %s; deleted it", x->path, p->nick, why);
    }
    return 0;
}

/* Acts on one whole frame from p. p may be closed when this returns. */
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
    case FT_FILE_BEGIN:
    case FT_FILE_DATA:
    case FT_FILE_END:
        if (on_file_frame(a, p, type, payload, len) != 0) {
            ui_status("refused a bad file frame from %s; closing that connection",
                      p->hello_done ? p->nick : "a new connection");
            close_peer(a, p);
        }
        break;
    case FT_BYE:
        close_peer(a, p);          /* prints "* nick left" */
        break;
    default:
        break;                     /* unknown type: ignore, keep the connection */
    }
}

/* A peer socket is readable: ONE read(), then every whole frame that is now
 * in its buffer. Half a frame just waits there for the next read, so a peer
 * that stops in the middle of a frame cannot freeze the loop. */
static void on_peer(struct app *a, int fd)
{
    struct peer *p = peers_find_fd(&a->peers, fd);
    ssize_t r;

    if (p == NULL)
        return;                    /* closed earlier in this loop pass */
    r = peer_read(p);
    if (r <= 0) {                  /* closed, or a read error */
        close_peer(a, p);
        return;
    }
    for (;;) {
        uint8_t type;
        uint8_t *payload;          /* owned here after RECV_OK: freed below */
        uint32_t len;
        size_t used;
        int why = 0;
        int rc;

        p = peers_find_fd(&a->peers, fd);
        if (p == NULL)
            return;                /* the last frame closed it (BYE, bad frame) */
        rc = frame_parse(p->in, p->in_len, &type, &payload, &len, &used, &why);
        if (rc == RECV_MORE)
            return;                /* the rest has not arrived yet */
        if (rc == RECV_ERROR) {
            close_peer(a, p);
            return;
        }
        if (rc == RECV_BAD) {
            ui_status("refused a frame from %s: %s; closing that connection",
                      p->hello_done ? p->nick : "a new connection", frame_result_str(why));
            if (why == FRAME_BAD_MAC)
                mark_refused(a, p);
            close_peer(a, p);
            return;
        }
        peer_consume(p, used);     /* before handling: the handler may close p */
        handle_frame(a, p, type, payload, len);
        free(payload);             /* free(NULL) is fine for empty payloads */
    }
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
        if (send_frame(p, FT_MSG, payload, n) != 0)
            close_peer(a, p);
    }
}

/* /file PATH: starts sending the file to every peer that has joined. Each
 * peer gets its own open file and its own progress, so a slow peer does not
 * hold back a fast one. The chunks go out from pump_files(). */
static void start_file(struct app *a, const char *arg, size_t len)
{
    char path[4096];
    int started = 0;
    uint64_t size = 0;
    const char *why = "";

    while (len > 0 && arg[0] == ' ') { arg++; len--; }          /* trim */
    while (len > 0 && arg[len - 1] == ' ') len--;
    if (len == 0 || len >= sizeof path) {
        ui_status("usage: /file PATH");
        return;
    }
    memcpy(path, arg, len);
    path[len] = '\0';
    a->next_file_id++;
    for (int i = 0; i < a->peers.count; i++) {
        struct peer *p = &a->peers.list[i];
        if (!p->hello_done)
            continue;
        if (p->send.active) {
            ui_status("still sending %s to %s; send this one when it is done",
                      p->send.name, p->nick);
            continue;
        }
        if (xfer_out_start(&p->send, path, a->next_file_id, &why) != 0) {
            ui_status("cannot send %s: %s", path, why);
            return;                /* the same reason for every peer */
        }
        size = p->send.size;
        started++;
    }
    if (started > 0)
        ui_status("sending %s (%llu bytes) to %d peer(s)", path,
                  (unsigned long long)size, started);
    else if (a->peers.count == 0)
        ui_status("no peers connected");
}

/* 1 if some peer has a file to send and an empty output buffer, i.e. the
 * next chunk could be made right now (so poll() must not sleep). */
static int files_ready(const struct app *a)
{
    for (int i = 0; i < a->peers.count; i++)
        if (a->peers.list[i].send.active && a->peers.list[i].out_len == 0)
            return 1;
    return 0;
}

/* One chunk per peer per loop pass, and only to a peer whose previous
 * chunk has left the buffer: a fast LAN fills quickly, a slow peer just
 * gets its next chunk later. Downward loop: close_peer moves entries. */
static void pump_files(struct app *a)
{
    static uint8_t payload[XFER_PAYLOAD_MAX];   /* owner: pump_files */

    for (int i = a->peers.count - 1; i >= 0; i--) {
        struct peer *p = &a->peers.list[i];
        uint8_t type;
        int done;
        size_t n;

        if (!p->send.active || p->out_len > 0)
            continue;
        n = xfer_out_next(&p->send, &type, payload, &done);
        if (send_frame(p, type, payload, n) != 0) {
            close_peer(a, p);
            continue;
        }
        if (done) {
            if (p->send.failed)
                ui_status("could not read all of %s; %s will delete it", p->send.name, p->nick);
            else
                ui_status("sent %s to %s (%llu bytes)", p->send.name, p->nick,
                          (unsigned long long)p->send.size);
            xfer_out_stop(&p->send);
        }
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
    case CMD_FILE:    start_file(a, line + 6, len - 6); break;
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
        expire_silent(&a);

        fds[0].fd = a.listen_fd;
        fds[1].fd = a.disc.fd;
        fds[2].fd = a.in.open ? STDIN_FILENO : -1;   /* poll() skips fd -1 */
        for (int i = 0; i < npeers; i++)
            fds[3 + i].fd = a.peers.list[i].fd;
        for (int i = 0; i < 3 + npeers; i++) {
            fds[i].events = POLLIN;
            fds[i].revents = 0;
        }
        for (int i = 0; i < npeers; i++)       /* bytes waiting: tell us when */
            if (a.peers.list[i].out_len > 0)   /* the socket takes more */
                fds[3 + i].events |= POLLOUT;

        /* Sleep until data arrives or the next beacon is due (at most 1 s),
         * but not at all while a file chunk can be made right away. */
        wait = a.disc.next_send_ms - now_ms();
        if (wait < 0 || files_ready(&a))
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
        for (int i = 0; i < npeers; i++) {
            struct peer *p;
            if (fds[3 + i].revents & (POLLIN | POLLHUP | POLLERR))
                on_peer(&a, fds[3 + i].fd);
            p = peers_find_fd(&a.peers, fds[3 + i].fd);
            if (p != NULL && (fds[3 + i].revents & POLLOUT) && peer_flush(p) != 0)
                close_peer(&a, p);
        }
        pump_files(&a);
        if (fds[0].revents & POLLIN)
            on_accept(&a);
        if (fds[1].revents & POLLIN)
            on_beacon(&a);
        /* POLLNVAL too: macOS cannot poll some files (e.g. stdin from
         * /dev/null) and says so; read() then returns 0 = end of input. */
        if (fds[2].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))
            on_stdin(&a);
    }

    /* Clean shutdown: BYE to every peer, then close every fd and free every
     * buffer. Best effort: a peer that is not reading may miss the BYE, but
     * it still sees the connection close. */
    while (a.peers.count > 0) {
        struct peer *p = &a.peers.list[a.peers.count - 1];
        if (p->send.active)
            ui_status("stopped sending %s to %s", p->send.name, p->nick);
        if (p->recv.active)
            ui_status("stopped receiving %s; deleted the partial file", p->recv.path);
        (void)send_frame(p, FT_BYE, NULL, 0);
        peers_remove(&a.peers, p);
    }
    discovery_close(&a.disc);
    close(a.listen_fd);
    net_set_key(NULL);             /* wipes the key */
    ui_status("bye");
    return 0;
}
