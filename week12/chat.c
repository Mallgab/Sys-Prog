/* chat -- the P2P terminal chat (rung 1 + rung 2 discovery).
 *
 *   ./chat --nick NAME [--port P] [--connect IP:PORT]... [--listen-only]
 *          [--seconds N] [--broadcast ADDR]
 *
 * One thread, one poll() loop over: the listening socket, every peer in the
 * peers.h table, stdin, and the UDP beacon socket.
 *
 * stdout carries only the graded lines (PEER, OK, IGNORE, REJECT, CLOSE,
 * LOST, MSG, rejected:). Discovery lines ("DISCOVERY join/lost ...") and
 * diagnostics go to stderr.
 *
 * Split: chat.c owns the sockets, the peer table and the poll loop (rung 1).
 * mesh.c makes the rung 2 decisions (beacons, who connects, dedup, expiry)
 * and calls back into chat.c to connect, add and drop connections.
 *
 * Memory: this program never calls malloc. All buffers are static or on
 * main's stack, sized for the protocol maximum, with their owner stated.
 * (getifaddrs in discovery.c allocates, and frees before it returns.) */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "mesh.h"
#include "netio.h"
#include "peers.h"
#include "peers_api.h"
#include "proto.h"

#define DEFAULT_PORT       47475
#define CONNECT_MAX        PEERS_MAX
#define CONNECT_TIMEOUT_MS 1000   /* an unreachable peer must not stall us */
#define STDIN_BUF          4096   /* a longer line is sent in 4096-byte pieces */
#define POLL_TICK_MS       1000

struct options {
    const char *nick;
    int port;
    int listen_only;
    long seconds;                         /* 0 = run until a signal */
    int nconnect;
    struct sockaddr_in connect_to[CONNECT_MAX];
    int has_broadcast;                    /* --broadcast given */
    struct in_addr broadcast;
};

/* Bytes read from stdin that do not yet end in '\n'. */
struct line_buf {
    int fd;                               /* -1 once stdin is closed */
    char buf[STDIN_BUF];
    size_t len;
};

/* Set by SIGINT/SIGTERM; the loop does the actual shutdown. */
static volatile sig_atomic_t g_stop = 0;

/* Receive buffer for every peer's payload. Owner: chat.c (static storage).
 * Valid only until the next frame_read_report call. */
static uint8_t g_rx[FRAME_MAX_PAYLOAD];

/* Build buffer for outgoing HELLO / MESSAGE payloads. Owner: chat.c. */
static uint8_t g_tx[FRAME_MAX_PAYLOAD];

static const char *g_nick;                /* points into argv, never freed */
static long g_rejected = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void usage(void)
{
    fprintf(stderr, "usage: chat --nick NAME [--port P] [--connect IP:PORT]"
                    " [--listen-only] [--seconds N] [--broadcast ADDR]\n");
}

long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---------- command line ---------- */

/* Parses a decimal number in [min, max]. Returns 0 or -1. */
static int parse_long(const char *s, long min, long max, long *out)
{
    char *end;
    long v;

    errno = 0;
    v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v < min || v > max)
        return -1;
    *out = v;
    return 0;
}

/* Parses "A.B.C.D:PORT" (IPv4 only). Returns 0 or -1. */
static int parse_addr(const char *s, struct sockaddr_in *sa)
{
    char host[64];
    const char *colon = strrchr(s, ':');
    size_t host_len;
    long port;

    if (colon == NULL)
        return -1;
    host_len = (size_t)(colon - s);
    if (host_len == 0 || host_len >= sizeof host)
        return -1;
    memcpy(host, s, host_len);
    host[host_len] = '\0';
    if (parse_long(colon + 1, 1, 65535, &port) != 0)
        return -1;

    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &sa->sin_addr) != 1)
        return -1;
    return 0;
}

static int parse_args(int argc, char **argv, struct options *o)
{
    long v;

    memset(o, 0, sizeof *o);
    o->port = DEFAULT_PORT;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int has_value = (i + 1 < argc);

        if (strcmp(a, "--nick") == 0 && has_value) {
            o->nick = argv[++i];
        } else if (strcmp(a, "--port") == 0 && has_value) {
            if (parse_long(argv[++i], 1, 65535, &v) != 0)
                return -1;
            o->port = (int)v;
        } else if (strcmp(a, "--connect") == 0 && has_value) {
            if (o->nconnect >= CONNECT_MAX ||
                parse_addr(argv[++i], &o->connect_to[o->nconnect]) != 0)
                return -1;
            o->nconnect++;
        } else if (strcmp(a, "--listen-only") == 0) {
            o->listen_only = 1;
        } else if (strcmp(a, "--seconds") == 0 && has_value) {
            if (parse_long(argv[++i], 1, 86400L * 365, &v) != 0)
                return -1;
            o->seconds = v;
        } else if (strcmp(a, "--broadcast") == 0 && has_value) {
            if (inet_pton(AF_INET, argv[++i], &o->broadcast) != 1)
                return -1;
            o->has_broadcast = 1;
        } else {
            return -1;                    /* unknown argument or missing value */
        }
    }
    if (o->nick == NULL)
        return -1;
    if (strlen(o->nick) < 1 || strlen(o->nick) > NICK_MAX)
        return -1;
    return 0;
}

/* ---------- sockets ---------- */

static int open_listener(int port)
{
    struct sockaddr_in sa;
    int one = 1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    /* Lets a restarted chat bind the port while old connections are still
     * in TIME_WAIT (see notes.md, no-reuse-bind). */
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) < 0)
        goto fail;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0)
        goto fail;
    if (listen(fd, PEERS_MAX) < 0)
        goto fail;
    return fd;
fail:
    close(fd);
    return -1;
}

/* connect() with a time limit: the socket is non-blocking only while
 * connecting, then back to blocking for read_all/write_all.
 * Returns the fd (the caller then owns it) or -1 with errno set. */
int connect_peer(const struct sockaddr_in *sa)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int flags, err = 0;
    socklen_t len = sizeof err;
    struct pollfd w;

    if (fd < 0)
        return -1;
    flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        goto fail;
    if (connect(fd, (const struct sockaddr *)sa, sizeof *sa) < 0) {
        if (errno != EINPROGRESS)
            goto fail;
        w.fd = fd;
        w.events = POLLOUT;
        w.revents = 0;
        if (poll(&w, 1, CONNECT_TIMEOUT_MS) != 1) {
            errno = ETIMEDOUT;
            goto fail;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0)
            goto fail;
        if (err != 0) {
            errno = err;
            goto fail;
        }
    }
    if (fcntl(fd, F_SETFL, flags) < 0)    /* blocking again */
        goto fail;
    return fd;
fail:
    err = errno;
    close(fd);
    errno = err;
    return -1;
}

/* ---------- sending ---------- */

static int send_hello(int fd)
{
    struct frame f;

    f.type = TYPE_HELLO;
    f.reserved = 0;
    f.payload_len = (uint32_t)hello_build(g_tx, sizeof g_tx, g_nick);
    f.payload = g_tx;
    return frame_write(fd, &f);
}

static int send_bye(int fd)
{
    struct frame f;

    f.type = TYPE_BYE;
    f.reserved = 0;
    f.payload_len = 0;
    f.payload = NULL;
    return frame_write(fd, &f);
}

/* ---------- connections (also called by mesh.c) ---------- */

/* Takes ownership of a freshly connected or accepted fd.
 * Returns 0, or -1 if the table was full (fd is then closed). */
int add_connection(struct peers *p, int fd)
{
    if (peers_add(p, fd) < 0) {
        fprintf(stderr, "chat: peer table full, refusing fd %d\n", fd);
        close(fd);                        /* still ours: peers_add failed */
        return -1;
    }
    printf("PEER fd=%d\n", fd);
    if (send_hello(fd) != FRAME_OK) {
        /* Not dropped here: the next read reports the loss as LOST. */
        fprintf(stderr, "chat: HELLO to fd %d failed: %s\n", fd,
                strerror(errno));
    }
    return 0;
}

/* Closes peer[i]'s socket and removes it from the table. why is the loss
 * reason for the discovery line ("closed", "bye", "reject"), or NULL at our
 * own shutdown. */
void drop_peer(struct peers *p, size_t i, const char *why)
{
    mesh_forget_fd(p->peer[i].fd, why);   /* discovery's side of the loss */
    close(p->peer[i].fd);
    peers_remove(p, i);
}

/* ---------- receiving ---------- */

/* One MESSAGE frame to every peer. Removes peers whose write fails, so the
 * loop runs DOWNWARD (peers_remove moves the last slot into the hole). */
static void send_line(struct peers *p, const char *text, size_t len)
{
    struct frame f;

    if (len == 0)
        return;                           /* an empty line sends nothing */
    f.type = TYPE_MESSAGE;
    f.reserved = 0;
    f.payload_len = (uint32_t)message_build(g_tx, sizeof g_tx, time(NULL),
                                            text, len);
    f.payload = g_tx;

    for (size_t k = p->count; k > 0; k--) {
        size_t i = k - 1;
        if (frame_write(p->peer[i].fd, &f) != FRAME_OK) {
            printf("LOST fd=%d\n", p->peer[i].fd);
            drop_peer(p, i, "closed");
        }
    }
}

static void reject_peer(struct peers *p, size_t i, const char *line)
{
    printf("%s\nCLOSE reason=reject\n", line);
    g_rejected++;
    drop_peer(p, i, "reject");
}

static void print_msg(const char *nick, time_t ts, const uint8_t *text,
                      size_t len)
{
    struct tm tm;

    if (localtime_r(&ts, &tm) == NULL)
        memset(&tm, 0, sizeof tm);
    printf("MSG %s %02d:%02d:%02d ", nick[0] != '\0' ? nick : "?",
           tm.tm_hour, tm.tm_min, tm.tm_sec);
    fwrite(text, 1, len, stdout);         /* exactly len bytes, no NUL */
    putchar('\n');
}

/* peer[i] is readable: decode one frame and act on it. */
static void handle_peer(struct peers *p, size_t i)
{
    struct peer *pr = &p->peer[i];
    struct frame f;
    char line[REPORT_LINE_MAX];
    int rc = frame_read_report(pr->fd, &f, g_rx, sizeof g_rx,
                               line, sizeof line);

    if (rc == FRAME_EOF || rc == FRAME_ERR) {
        printf("LOST fd=%d\n", pr->fd);   /* ended without BYE */
        drop_peer(p, i, "closed");
        return;
    }
    if (rc == FRAME_BAD) {
        reject_peer(p, i, line);
        return;
    }

    /* rc == FRAME_OK: a whole frame of a known or unknown type. */
    if (f.type == TYPE_HELLO) {
        char nick[NICK_MAX + 1];
        if (hello_parse(&f, nick) != 0) {
            reject_peer(p, i, "REJECT reason=hello");
            return;
        }
        printf("%s\n", line);
        memcpy(pr->nick, nick, sizeof nick);
    } else if (f.type == TYPE_MESSAGE) {
        time_t ts;
        const uint8_t *text;
        size_t text_len;
        if (message_parse(&f, &ts, &text, &text_len) != 0) {
            reject_peer(p, i, "REJECT reason=message");
            return;
        }
        printf("%s\n", line);
        print_msg(pr->nick, ts, text, text_len);
    } else if (f.type == TYPE_BYE) {
        printf("%s\nCLOSE reason=bye\n", line);
        drop_peer(p, i, "bye");
    } else {
        printf("%s\n", line);             /* IGNORE: keep the connection */
    }
}

/* stdin is readable: read what is there and send every complete line. */
static void handle_stdin(struct peers *p, struct line_buf *in)
{
    ssize_t r = read(in->fd, in->buf + in->len, sizeof in->buf - in->len);
    char *nl;

    if (r < 0) {
        if (errno == EINTR)
            return;
        perror("chat: read stdin");
        in->fd = -1;
        return;
    }
    if (r == 0) {                         /* EOF: send a last unfinished line */
        send_line(p, in->buf, in->len);
        in->len = 0;
        in->fd = -1;                      /* keep running, stop polling stdin */
        return;
    }
    in->len += (size_t)r;

    while ((nl = memchr(in->buf, '\n', in->len)) != NULL) {
        size_t line_len = (size_t)(nl - in->buf);
        size_t rest = in->len - line_len - 1;
        send_line(p, in->buf, line_len);  /* without the '\n' */
        memmove(in->buf, nl + 1, rest);
        in->len = rest;
    }
    if (in->len == sizeof in->buf) {      /* full and no newline: send it */
        send_line(p, in->buf, in->len);
        in->len = 0;
    }
}

static void accept_one(struct peers *p)
{
    int fd = accept(p->listen_fd, NULL, NULL);

    if (fd < 0) {
        if (errno != EINTR)
            perror("chat: accept");
        return;
    }
    add_connection(p, fd);
}

/* ---------- main ---------- */

static void install_signals(void)
{
    struct sigaction sa;

    signal(SIGPIPE, SIG_IGN);             /* a dead peer gives EPIPE instead */
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;                      /* no SA_RESTART: poll() returns EINTR */
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

/* How long poll() may sleep: until the next tick, beacon or deadline.
 * Returns -1 when the --seconds deadline has passed. */
static int poll_timeout(long deadline)
{
    long now = now_ms();
    long timeout = POLL_TICK_MS;

    if (deadline > 0) {
        if (deadline - now <= 0)
            return -1;
        if (deadline - now < timeout)
            timeout = deadline - now;
    }
    if (mesh_fd() >= 0) {
        long to_beacon = mesh_next_beacon_ms() - now;
        if (to_beacon < 0)
            to_beacon = 0;
        if (to_beacon < timeout)
            timeout = to_beacon;
    }
    return (int)timeout;
}

int main(int argc, char **argv)
{
    struct options o;
    struct peers p;                       /* the whole table, on main's stack */
    static struct line_buf in;            /* 4 KiB, static to keep the stack small */
    long deadline = 0;
    int listen_fd;

    if (parse_args(argc, argv, &o) != 0) {
        usage();
        return 2;
    }
    g_nick = o.nick;
    setvbuf(stdout, NULL, _IOLBF, 0);     /* each line reaches the log at once */
    install_signals();

    listen_fd = open_listener(o.port);
    if (listen_fd < 0) {
        fprintf(stderr, "chat: cannot listen on port %d: %s\n", o.port,
                strerror(errno));
        return 1;
    }
    peers_init(&p, listen_fd);
    in.fd = o.listen_only ? -1 : STDIN_FILENO;
    in.len = 0;
    mesh_start(o.nick, o.port, o.has_broadcast ? &o.broadcast : NULL);

    for (int c = 0; c < o.nconnect; c++) {
        int fd = connect_peer(&o.connect_to[c]);
        if (fd < 0)
            fprintf(stderr, "chat: --connect %d failed: %s\n", c + 1,
                    strerror(errno));
        else
            add_connection(&p, fd);
    }

    if (o.seconds > 0)
        deadline = now_ms() + o.seconds * 1000;

    while (!g_stop) {
        struct pollfd extra[2];           /* [0] stdin, [1] UDP beacons */
        int timeout, r;

        mesh_tick(&p);                    /* beacon due? anyone expired? */
        timeout = poll_timeout(deadline);
        if (timeout < 0)
            break;                        /* --seconds is up */

        extra[0].fd = in.fd;
        extra[0].events = POLLIN;
        extra[0].revents = 0;
        extra[1].fd = mesh_fd();
        extra[1].events = POLLIN;
        extra[1].revents = 0;
        r = peers_poll(&p, extra, 2, timeout);
        if (r < 0) {
            if (errno == EINTR)
                continue;                 /* the while condition sees g_stop */
            perror("chat: poll");
            break;
        }
        if (r == 0)
            continue;

        /* Peers first, DOWNWARD: handle_peer may remove peer[i], which moves
         * the last peer (already handled) into slot i. */
        for (size_t k = p.count; k > 0; k--) {
            size_t i = k - 1;
            if (p.pfd[1 + i].revents & (POLLIN | POLLHUP | POLLERR))
                handle_peer(&p, i);
        }
        if (p.pfd[0].revents & POLLIN)
            accept_one(&p);
        if (extra[0].revents & (POLLIN | POLLHUP | POLLERR))
            handle_stdin(&p, &in);
        if (extra[1].revents & POLLIN)
            mesh_handle_beacon(&p);
    }

    /* Clean shutdown: BYE to everyone, close everything, last line. */
    for (size_t k = p.count; k > 0; k--) {
        size_t i = k - 1;
        send_bye(p.peer[i].fd);           /* failure is fine: it is leaving */
        drop_peer(&p, i, NULL);
    }
    close(listen_fd);
    mesh_stop();
    printf("rejected: %ld\n", g_rejected);
    return 0;
}
