/* discovery.c -- beacon codec, the shared UDP socket, broadcast targets.
 *
 * Feature macros, for THIS file only: getifaddrs() and the IFF_* flags are
 * not POSIX. glibc hides IFF_UP/IFF_BROADCAST unless _DEFAULT_SOURCE is
 * defined, and macOS hides SO_REUSEPORT unless _DARWIN_C_SOURCE is. Each
 * macro is ignored by the other system. */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "discovery.h"
#include "netio.h"
#include "proto.h"

#define LOOPBACK_BROADCAST "127.255.255.255"

void beacon_build(uint8_t out[BEACON_LEN], const struct beacon *b)
{
    size_t nick_len = strlen(b->nick);

    memset(out, 0, BEACON_LEN);           /* key and nick padding are zeros */
    memcpy(out, FRAME_MAGIC, 4);
    out[4] = FRAME_VERSION;
    out[5] = TYPE_BEACON;
    be16_put(out + 6, b->tcp_port);
    be32_put(out + 8, b->instance_id);
    be32_put(out + 44, (uint32_t)nick_len);
    memcpy(out + 48, b->nick, nick_len);
}

int beacon_parse(const uint8_t *buf, size_t len, struct beacon *b)
{
    uint32_t nick_len;

    if (len != BEACON_LEN)
        return -1;
    if (memcmp(buf, FRAME_MAGIC, 4) != 0 || buf[4] != FRAME_VERSION ||
        buf[5] != TYPE_BEACON)
        return -1;
    nick_len = be32_get(buf + 44);
    if (nick_len < 1 || nick_len > NICK_MAX)
        return -1;
    b->tcp_port = be16_get(buf + 6);
    if (b->tcp_port == 0)
        return -1;
    b->instance_id = be32_get(buf + 8);
    memcpy(b->nick, buf + 48, nick_len);
    b->nick[nick_len] = '\0';
    return 0;
}

int discovery_open(void)
{
    struct sockaddr_in sa;
    int one = 1;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;
    /* Linux: SO_REUSEADDR on every socket lets them share 47474, and each
     * one receives every broadcast. macOS/BSD also need SO_REUSEPORT for
     * the second bind (see notes.md, beacon-share-port). */
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) < 0)
        goto fail;
#if defined(SO_REUSEPORT) && !defined(__linux__)
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one) < 0)
        goto fail;
#endif
    if (setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one) < 0)
        goto fail;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons(BEACON_PORT);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0)
        goto fail;
    return fd;
fail:
    close(fd);
    return -1;
}

int discovery_random_id(uint32_t *id)
{
    uint8_t b[4];
    int fd = open("/dev/urandom", O_RDONLY);   /* exists on Linux and macOS */
    ssize_t got;

    if (fd < 0)
        return -1;
    got = read_all(fd, b, sizeof b);
    close(fd);
    if (got != (ssize_t)sizeof b)
        return -1;
    *id = be32_get(b);
    return 0;
}

static int send_to(int fd, const uint8_t *buf, struct in_addr dst)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(BEACON_PORT);
    sa.sin_addr = dst;
    return sendto(fd, buf, BEACON_LEN, 0, (struct sockaddr *)&sa,
                  sizeof sa) == BEACON_LEN;
}

int beacon_send_all(int udp_fd, const uint8_t beacon[BEACON_LEN],
                    const struct in_addr *override)
{
    struct ifaddrs *list;               /* owned here: freed below */
    struct in_addr lo;
    int sent = 0;

    if (override != NULL)
        return send_to(udp_fd, beacon, *override);

    inet_pton(AF_INET, LOOPBACK_BROADCAST, &lo);
    sent += send_to(udp_fd, beacon, lo);

    if (getifaddrs(&list) != 0)
        return sent;
    for (struct ifaddrs *i = list; i != NULL; i = i->ifa_next) {
        if (i->ifa_addr == NULL || i->ifa_addr->sa_family != AF_INET)
            continue;
        if (!(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK) ||
            !(i->ifa_flags & IFF_BROADCAST) || i->ifa_broadaddr == NULL)
            continue;
        sent += send_to(udp_fd, beacon,
                        ((struct sockaddr_in *)i->ifa_broadaddr)->sin_addr);
    }
    freeifaddrs(list);
    return sent;
}

int ip_is_local(struct in_addr ip)
{
    struct ifaddrs *list;               /* owned here: freed below */
    int local = 0;

    if ((ntohl(ip.s_addr) >> 24) == 127)
        return 1;
    if (getifaddrs(&list) != 0)
        return 0;
    for (struct ifaddrs *i = list; i != NULL; i = i->ifa_next) {
        if (i->ifa_addr != NULL && i->ifa_addr->sa_family == AF_INET &&
            ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr == ip.s_addr) {
            local = 1;
            break;
        }
    }
    freeifaddrs(list);
    return local;
}

int same_host(struct in_addr a, struct in_addr b)
{
    if (a.s_addr == b.s_addr)
        return 1;
    return ip_is_local(a) && ip_is_local(b);
}
