/* mesh.c -- rung 2 decisions: beacons heard -> who connects, which
 * connection belongs to which instance (dedup), and expiry. See mesh.h for
 * the split with chat.c.
 *
 * Memory: no allocation. All state is in g_disc (static storage, owner:
 * mesh.c). A struct known never owns its fd: chat.c's peer table does, and
 * k->fd is only a reference that is cleared when chat.c drops the peer. */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "discovery.h"
#include "known.h"
#include "mesh.h"
#include "peers.h"

/* Discovery state. Owner: mesh.c (static storage, g_disc). */
struct discovery {
    int udp_fd;                           /* -1 if discovery could not start */
    uint32_t my_id;
    uint8_t beacon[BEACON_LEN];           /* our beacon, built once */
    long next_beacon_ms;
    const struct in_addr *override;       /* NULL, or &options.broadcast */
    struct known_list known;
};

static struct discovery g_disc = { .udp_fd = -1 };


static void print_lost(struct known *k, const char *why)
{
    if (k->lost_announced)
        return;                           /* exactly one loss line per peer */
    fprintf(stderr, "DISCOVERY lost nick=%s id=%08x reason=%s\n",
            k->nick, (unsigned)k->id, why);
    k->lost_announced = 1;
}

static void link_known(struct known *k, int fd)
{
    k->fd = fd;
    k->state = KNOWN_LINKED;
}

/* k is a heard instance with no connection yet (KNOWN_SEEN). Find out if
 * one of our connections already belongs to it; if not, connect when the
 * connect rule says it is our turn. This is the dedup: never two
 * connections to one instance. */
static void link_or_connect(struct peers *p, struct known *k)
{
    struct sockaddr_in sa;

    for (size_t i = 0; i < p->count; i++) {
        struct peer *pr = &p->peer[i];
        struct sockaddr_in pa;
        socklen_t len = sizeof pa;

        if (known_find_fd(&g_disc.known, pr->fd) != NULL)
            continue;                     /* belongs to another instance */
        if (getpeername(pr->fd, (struct sockaddr *)&pa, &len) < 0)
            continue;
        if (!same_host(pa.sin_addr, k->ip))
            continue;
        /* (a) we connected to it (--connect): remote port = its TCP port */
        if (ntohs(pa.sin_port) == k->port) {
            link_known(k, pr->fd);
            return;
        }
        /* (c) a connection from that host with no HELLO yet: it may be this
         * instance. Decide at its next beacon instead of risking a
         * duplicate connection. */
        if (pr->nick[0] == '\0')
            return;
        /* (b) it connected to us: same host and the HELLO nick matches */
        if (strcmp(pr->nick, k->nick) == 0) {
            link_known(k, pr->fd);
            return;
        }
    }

    /* Connect rule: only the instance with the LOWER id connects. */
    if (g_disc.my_id >= k->id)
        return;                           /* it will connect to us */

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr = k->ip;
    sa.sin_port = htons(k->port);
    {
        int fd = connect_peer(&sa);
        if (fd < 0) {
            fprintf(stderr, "chat: connect to %s (id %08x) failed: %s\n",
                    k->nick, (unsigned)k->id, strerror(errno));
            return;                       /* still KNOWN_SEEN: retry next beacon */
        }
        if (add_connection(p, fd) == 0)
            link_known(k, fd);
    }
}

/* The UDP socket is readable: take one datagram. */
void mesh_handle_beacon(struct peers *p)
{
    uint8_t buf[BEACON_LEN + 1];          /* +1 so an 81-byte datagram is seen */
    struct sockaddr_in from;
    socklen_t from_len = sizeof from;
    struct beacon b;
    struct known *k;
    ssize_t r;
    long now = now_ms();

    r = recvfrom(g_disc.udp_fd, buf, sizeof buf, 0,
                 (struct sockaddr *)&from, &from_len);
    if (r < 0)
        return;
    if (beacon_parse(buf, (size_t)r, &b) != 0)
        return;                           /* not exactly a valid beacon: drop */
    if (b.instance_id == g_disc.my_id)
        return;                           /* our own */

    k = known_find_id(&g_disc.known, b.instance_id);
    if (k == NULL) {
        k = known_add(&g_disc.known, &b, from.sin_addr, now);
        if (k == NULL) {
            fprintf(stderr, "chat: discovery list full\n");
            return;
        }
        fprintf(stderr, "DISCOVERY join nick=%s id=%08x addr=%s:%u\n",
                k->nick, (unsigned)k->id, inet_ntoa(from.sin_addr),
                (unsigned)k->port);
    } else if ((ntohl(k->ip.s_addr) >> 24) != 127) {
        /* The same instance is heard from 127.0.0.1 and from its Wi-Fi
         * address; once we have the loopback one, keep it. */
        k->ip = from.sin_addr;
    }
    k->last_heard_ms = now;

    if (k->state == KNOWN_SEEN)
        link_or_connect(p, k);
}

/* A peer not heard for 10 s is lost (this is what catches "wireless off":
 * TCP itself stays silent for minutes). */
static void expire_known(struct peers *p)
{
    long now = now_ms();

    for (int j = 0; j < KNOWN_MAX; j++) {
        struct known *k = &g_disc.known.k[j];
        if (!k->used || now - k->last_heard_ms < BEACON_EXPIRY_MS)
            continue;
        print_lost(k, "expired");
        if (k->fd >= 0) {
            for (size_t i = 0; i < p->count; i++) {
                if (p->peer[i].fd == k->fd) {
                    printf("LOST fd=%d\n", k->fd);
                    drop_peer(p, i, NULL);
                    break;
                }
            }
        }
        known_remove(k);
    }
}

static void maybe_send_beacon(void)
{
    long now = now_ms();

    if (g_disc.udp_fd < 0 || now < g_disc.next_beacon_ms)
        return;
    if (beacon_send_all(g_disc.udp_fd, g_disc.beacon, g_disc.override) == 0)
        fprintf(stderr, "chat: no beacon could be sent\n");
    g_disc.next_beacon_ms = now + BEACON_INTERVAL_MS;
}

void mesh_start(const char *nick, int port, const struct in_addr *override)
{
    struct beacon me;

    memset(&g_disc, 0, sizeof g_disc);
    for (int j = 0; j < KNOWN_MAX; j++)
        g_disc.known.k[j].fd = -1;
    g_disc.override = override;
    g_disc.udp_fd = -1;

    if (discovery_random_id(&g_disc.my_id) != 0) {
        perror("chat: /dev/urandom; discovery off");
        return;
    }
    g_disc.udp_fd = discovery_open();
    if (g_disc.udp_fd < 0) {
        perror("chat: UDP 47474; discovery off");
        return;
    }
    memset(&me, 0, sizeof me);
    me.tcp_port = (uint16_t)port;
    me.instance_id = g_disc.my_id;
    memcpy(me.nick, nick, strlen(nick) + 1);
    beacon_build(g_disc.beacon, &me);
    g_disc.next_beacon_ms = now_ms();     /* first beacon right away */
    fprintf(stderr, "DISCOVERY self nick=%s id=%08x port=%d\n",
            nick, (unsigned)g_disc.my_id, port);
}

int mesh_fd(void)
{
    return g_disc.udp_fd;
}

long mesh_next_beacon_ms(void)
{
    return g_disc.next_beacon_ms;
}

void mesh_tick(struct peers *p)
{
    maybe_send_beacon();
    expire_known(p);
}

void mesh_forget_fd(int fd, const char *why)
{
    struct known *k = known_find_fd(&g_disc.known, fd);

    if (k == NULL)
        return;                           /* a --connect peer never heard */
    if (why != NULL)
        print_lost(k, why);
    k->fd = -1;
    k->state = KNOWN_DONE;                /* never reconnect to this instance */
}

void mesh_stop(void)
{
    if (g_disc.udp_fd >= 0)
        close(g_disc.udp_fd);
    g_disc.udp_fd = -1;
}
