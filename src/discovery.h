/* discovery.h -- finding other chats with UDP broadcast beacons, and the table
 * of instances we have heard (which is NOT the table of TCP connections:
 * that is peers.h). No server is involved: every chat both sends and listens. */
#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>

#include "frame.h"

#define DISC_PORT           47474
#define BEACON_INTERVAL_MS  2000
#define HEARD_TIMEOUT_MS    10000   /* not heard for 10 s = gone */
#define HEARD_MAX           64

/* One instance whose beacon we heard. */
struct heard {
    int used;                       /* 0 = free slot */
    uint32_t id;
    char nick[NICK_MAX + 1];
    struct in_addr ip;              /* where its beacon came from */
    uint16_t tcp_port;              /* the port it listens on */
    long last_heard_ms;
    long first_heard_ms;            /* for the "connect anyway" rule (main.c) */
    long next_try_ms;               /* no connect attempt before this */
    int connect_failed;             /* the last attempt failed (reported once) */
    int refused;                    /* it refused our key: do not reconnect */
};

struct discovery {
    int fd;                         /* UDP socket bound to 0.0.0.0:47474 */
    uint32_t my_id;
    uint8_t beacon[BEACON_MAX_LEN]; /* our beacon, built once */
    size_t beacon_len;
    long next_send_ms;
    struct heard heard[HEARD_MAX];  /* fixed table, no allocation */
};

/* 4 random bytes for the instance id (chat_random). Never 0.
 * Returns 0 or -1. */
int discovery_random_id(uint32_t *id);

/* Opens the shared UDP socket and builds our beacon. Returns 0 or -1. */
int discovery_open(struct discovery *d, uint32_t my_id, uint16_t tcp_port,
                   const char *nick);

/* Sends our beacon if BEACON_INTERVAL_MS has passed since the last one. */
void discovery_send_if_due(struct discovery *d, long now_ms);

/* The UDP socket is readable: reads one datagram. Returns the table entry it
 * refreshed, or NULL if the datagram was ours or malformed. *is_new is set
 * when this instance was not in the table before. */
struct heard *discovery_receive(struct discovery *d, long now_ms, int *is_new);

/* 1 if ip is this machine: 127.x.x.x or the address of one of our network
 * interfaces. A chat on the same machine can be heard under any of them. */
int discovery_is_local(struct in_addr ip);

/* The entry for instance id, or NULL. */
struct heard *discovery_find(struct discovery *d, uint32_t id);

/* Removes every entry not heard for HEARD_TIMEOUT_MS and writes their ids to
 * gone[] (at most max). Returns how many were removed. */
int discovery_expire(struct discovery *d, long now_ms, uint32_t *gone, int max);

void discovery_close(struct discovery *d);

#endif
