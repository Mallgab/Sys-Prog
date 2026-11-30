/* discovery.c -- UDP broadcast beacons on port 47474 and the "heard" table. */
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "crypto.h"
#include "discovery.h"

int discovery_random_id(uint32_t *id)
{
    uint8_t b[4];

    do {
        if (chat_random(b, sizeof b) != 0)
            return -1;
        *id = get_be32(b);
    } while (*id == 0);                      /* 0 means "not known yet" */
    return 0;
}

int discovery_open(struct discovery *d, uint32_t my_id, uint16_t tcp_port,
                   const char *nick)
{
    struct sockaddr_in sa;
    int one = 1;

    memset(d, 0, sizeof *d);
    d->my_id = my_id;
    d->beacon_len = beacon_encode(d->beacon, tcp_port, my_id, nick);
    d->next_send_ms = 0;                     /* the first beacon goes out at once */

    d->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (d->fd < 0)
        return -1;
    /* Several chats on one machine all bind 47474: REUSEADDR + REUSEPORT.
     * A broadcast is then delivered to every one of them. */
    if (setsockopt(d->fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) < 0 ||
        setsockopt(d->fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one) < 0 ||
        setsockopt(d->fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one) < 0)
        goto fail;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons(DISC_PORT);
    if (bind(d->fd, (struct sockaddr *)&sa, sizeof sa) < 0)
        goto fail;
    return 0;
fail:
    close(d->fd);
    d->fd = -1;
    return -1;
}

static void send_to(int fd, const uint8_t *buf, size_t len, struct in_addr dst)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr = dst;
    sa.sin_port = htons(DISC_PORT);
    /* A failed send is not fatal: the next beacon comes in 2 s. */
    (void)sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
}

void discovery_send_if_due(struct discovery *d, long now_ms)
{
    struct ifaddrs *list, *ifa;          /* owned here: freed below */
    struct in_addr lo;

    if (now_ms < d->next_send_ms)
        return;
    d->next_send_ms = now_ms + BEACON_INTERVAL_MS;

    /* 1. Chats on this machine. */
    inet_pton(AF_INET, "127.255.255.255", &lo);
    send_to(d->fd, d->beacon, d->beacon_len, lo);

    /* 2. Chats on every network we are on (Wi-Fi, Ethernet, VM network). */
    if (getifaddrs(&list) != 0)
        return;
    for (ifa = list; ifa != NULL; ifa = ifa->ifa_next) {
        if (ifa->ifa_addr == NULL || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK) ||
            !(ifa->ifa_flags & IFF_BROADCAST) || ifa->ifa_broadaddr == NULL)
            continue;
        send_to(d->fd, d->beacon, d->beacon_len,
                ((struct sockaddr_in *)ifa->ifa_broadaddr)->sin_addr);
    }
    freeifaddrs(list);
}

int discovery_is_local(struct in_addr ip)
{
    struct ifaddrs *list, *ifa;
    int local = (ntohl(ip.s_addr) >> 24) == 127;

    if (local || getifaddrs(&list) != 0)
        return local;
    for (ifa = list; ifa != NULL && !local; ifa = ifa->ifa_next)
        if (ifa->ifa_addr != NULL && ifa->ifa_addr->sa_family == AF_INET &&
            ((struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr == ip.s_addr)
            local = 1;
    freeifaddrs(list);
    return local;
}

struct heard *discovery_find(struct discovery *d, uint32_t id)
{
    for (int i = 0; i < HEARD_MAX; i++)
        if (d->heard[i].used && d->heard[i].id == id)
            return &d->heard[i];
    return NULL;
}

struct heard *discovery_receive(struct discovery *d, long now_ms, int *is_new)
{
    uint8_t buf[BEACON_MAX_LEN + 1];     /* +1: a too-long datagram is visible */
    struct sockaddr_in from;
    socklen_t from_len = sizeof from;
    char nick[NICK_MAX + 1];
    uint16_t port;
    uint32_t id;
    struct heard *h;
    ssize_t r;

    *is_new = 0;
    r = recvfrom(d->fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &from_len);
    if (r < 0)
        return NULL;
    if (beacon_decode(buf, (size_t)r, &port, &id, nick) != FRAME_OK)
        return NULL;                     /* malformed: drop it */
    if (id == d->my_id)
        return NULL;                     /* our own beacon came back */

    h = discovery_find(d, id);
    if (h == NULL) {
        for (int i = 0; i < HEARD_MAX && h == NULL; i++)
            if (!d->heard[i].used)
                h = &d->heard[i];
        if (h == NULL)
            return NULL;                 /* table full: ignore newcomers */
        h->used = 1;
        h->id = id;
        h->ip = from.sin_addr;           /* first address heard: connect here */
        h->refused = 0;
        h->first_heard_ms = now_ms;
        h->next_try_ms = 0;
        h->connect_failed = 0;
        *is_new = 1;
    }
    memcpy(h->nick, nick, sizeof nick);
    h->tcp_port = port;
    h->last_heard_ms = now_ms;
    return h;
}

int discovery_expire(struct discovery *d, long now_ms, uint32_t *gone, int max)
{
    int n = 0;

    for (int i = 0; i < HEARD_MAX; i++) {
        struct heard *h = &d->heard[i];
        if (!h->used || now_ms - h->last_heard_ms < HEARD_TIMEOUT_MS)
            continue;
        if (n < max)
            gone[n++] = h->id;
        h->used = 0;
    }
    return n;
}

void discovery_close(struct discovery *d)
{
    if (d->fd >= 0)
        close(d->fd);
    d->fd = -1;
}
