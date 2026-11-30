/* peers.h -- the table of open TCP connections to other chats.
 *
 * Every frame for a peer is first appended to that peer's output buffer and
 * then written with send(MSG_DONTWAIT): a write NEVER blocks the loop. What
 * the socket does not take now stays buffered, and the loop asks poll() for
 * POLLOUT until it is gone. (With blocking writes, two chats sending files
 * to each other could both wait in write() forever: neither would read.) */
#ifndef PEERS_H
#define PEERS_H

#include <stddef.h>
#include <stdint.h>

#include "filexfer.h"
#include "frame.h"

#define PEERS_MAX     32
#define PEER_OUT_MAX  (1024 * 1024)   /* a peer this far behind is closed */

struct peer {
    int fd;                      /* owned by the table: closed by peers_remove */
    uint32_t id;                 /* instance id; 0 until we know it */
    char nick[NICK_MAX + 1];     /* "" until its HELLO arrives */
    int hello_done;              /* its HELLO arrived: it has "joined" */
    int outgoing;                /* 1 = we connected to it, 0 = it connected to us */
    uint8_t *out;                /* bytes not sent yet; malloc'd, owned by the
                                    entry, freed by peers_remove */
    size_t out_len, out_cap;
    struct xfer_out send;        /* a file we are sending to it */
    struct xfer_in recv;         /* a file it is sending to us */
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

/* Appends n bytes to the peer's output buffer. Returns 0, or -1 if the
 * buffer would grow past PEER_OUT_MAX (the peer is not reading) or memory
 * ran out. */
int peer_queue(struct peer *p, const uint8_t *bytes, size_t n);

/* Writes as much of the output buffer as the socket takes now, without
 * waiting. Returns 0 (maybe with bytes left: wait for POLLOUT), or -1 if the
 * connection failed. */
int peer_flush(struct peer *p);

/* Stops its file transfers (deleting a partial download), frees its buffer,
 * closes its fd and removes it. The LAST entry moves into its place, so
 * pointers into the table are invalid afterwards: look entries up again by
 * fd or id. */
void peers_remove(struct peers *ps, struct peer *p);

#endif
