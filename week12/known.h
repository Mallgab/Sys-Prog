/* known.h -- the discovery peer list: every instance whose beacon we heard,
 * and which TCP connection (if any) belongs to it.
 *
 * Fixed array with a "used" flag per slot: removing never moves another
 * entry, so loops over it may remove in any direction. No allocation; the
 * list lives wherever the caller puts it (chat.c: static storage). */
#ifndef KNOWN_H
#define KNOWN_H

#include <netinet/in.h>
#include <stdint.h>

#include "discovery.h"
#include "proto.h"

#define KNOWN_MAX 32

enum known_state {
    KNOWN_SEEN,    /* beacon heard, no connection yet: may link or connect */
    KNOWN_LINKED,  /* fd is this instance's connection */
    KNOWN_DONE     /* its connection ended; never connect to this id again */
};

struct known {
    int used;
    uint32_t id;
    struct in_addr ip;          /* where to connect (loopback preferred) */
    uint16_t port;              /* its TCP listen port, from the beacon */
    char nick[NICK_MAX + 1];
    long last_heard_ms;         /* monotonic clock */
    int fd;                     /* linked connection, -1 if none */
    enum known_state state;
    int lost_announced;         /* the one loss line has been printed */
};

struct known_list {
    struct known k[KNOWN_MAX];
};

struct known *known_find_id(struct known_list *l, uint32_t id);
struct known *known_find_fd(struct known_list *l, int fd);

/* Takes a free slot for a new instance. Returns NULL if the list is full. */
struct known *known_add(struct known_list *l, const struct beacon *b,
                        struct in_addr ip, long now_ms);

void known_remove(struct known *k);

#endif
