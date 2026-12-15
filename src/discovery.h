/* discovery.h -- finding other chats with UDP broadcast beacons on port 47474,
 * and the table of chats heard (not the TCP connections: that is peers.h). */
#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>

#include "frame.h"

#define DISC_PORT           47474
#define BEACON_INTERVAL_MS  2000
#define HEARD_TIMEOUT_MS    10000
#define HEARD_MAX           64

/* A chat whose beacon we heard: ip is where the beacon came from.
 * first_heard_ms, next_try_ms, connect_failed and refused are for the
 * connect rule in main.c. */
struct heard {
    int used;
    uint32_t id;
    char nick[NICK_MAX + 1];
    struct in_addr ip;
    uint16_t tcp_port;
    long last_heard_ms;
    long first_heard_ms;
    long next_try_ms;
    int connect_failed;
    int refused;
};

/* The UDP socket, our beacon (built once) and a fixed table of chats heard. */
struct discovery {
    int fd;
    uint32_t my_id;
    uint8_t beacon[BEACON_MAX_LEN];
    size_t beacon_len;
    long next_send_ms;
    struct heard heard[HEARD_MAX];
};

/* 4 random bytes, never 0. Returns 0 or -1. */
int discovery_random_id(uint32_t *id);

int discovery_open(struct discovery *d, uint32_t my_id, uint16_t tcp_port,
                   const char *nick);

void discovery_send_if_due(struct discovery *d, long now_ms);

/* Reads one datagram. Returns the entry it refreshed (*is_new if new), or
 * NULL if it was our own beacon or malformed. */
struct heard *discovery_receive(struct discovery *d, long now_ms, int *is_new);

/* 1 if ip is this machine (127.x or one of our interface addresses). */
int discovery_is_local(struct in_addr ip);

struct heard *discovery_find(struct discovery *d, uint32_t id);

/* Removes chats silent for HEARD_TIMEOUT_MS; their ids go to gone[]. */
int discovery_expire(struct discovery *d, long now_ms, uint32_t *gone, int max);

void discovery_close(struct discovery *d);

#endif
