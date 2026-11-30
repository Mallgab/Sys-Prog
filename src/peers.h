/* peers.h -- the table of open TCP connections to other chats. */
#ifndef PEERS_H
#define PEERS_H

#include <stdint.h>

#include "frame.h"

#define PEERS_MAX 32

struct peer {
    int fd;                      /* owned by the table: closed by peers_remove */
    uint32_t id;                 /* instance id; 0 until we know it */
    char nick[NICK_MAX + 1];     /* "" until its HELLO arrives */
    int hello_done;              /* its HELLO arrived: it has "joined" */
};

struct peers {
    struct peer list[PEERS_MAX];
    int count;                   /* list[0 .. count-1] are in use */
};

void peers_init(struct peers *ps);

/* Adds a connection. id may be 0 (an accepted connection: HELLO tells us).
 * Returns the entry, or NULL if the table is full (the caller keeps fd). */
struct peer *peers_add(struct peers *ps, int fd, uint32_t id);

struct peer *peers_find_fd(struct peers *ps, int fd);
struct peer *peers_find_id(struct peers *ps, uint32_t id);

/* Closes the entry's fd and removes it. The LAST entry moves into its place,
 * so pointers into the table are invalid afterwards: look entries up again
 * by fd or id. */
void peers_remove(struct peers *ps, struct peer *p);

#endif
