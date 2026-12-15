/* peers.h -- the table of open TCP connections, each with an input and an
 * output buffer, so that no read or write ever blocks the poll loop. */
#ifndef PEERS_H
#define PEERS_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "frame.h"

#define PEERS_MAX     32
#define PEER_OUT_MAX  (1024 * 1024)
#define PEER_IN_SIZE  (FRAME_HEADER_LEN + FRAME_MAX_PAYLOAD)

/* One connection. id is 0 and nick "" until its HELLO arrives (hello_done).
 * in and out are malloc'd, owned by the entry and freed by peers_remove. */
struct peer {
    int fd;
    uint32_t id;
    char nick[NICK_MAX + 1];
    int hello_done;
    int outgoing;
    long since_ms;
    uint8_t *in;
    size_t in_len;
    uint8_t *out;
    size_t out_len, out_cap;
};

/* list[0 .. count-1] are in use. */
struct peers {
    struct peer list[PEERS_MAX];
    int count;
};

void peers_init(struct peers *ps);

/* id may be 0 (accepted: HELLO tells us). NULL if the table is full. */
struct peer *peers_add(struct peers *ps, int fd, uint32_t id);

struct peer *peers_find_fd(struct peers *ps, int fd);
struct peer *peers_find_id(struct peers *ps, uint32_t id);

/* ONE read() into the input buffer. Returns > 0 if still connected,
 * 0 if the peer closed, -1 on an error. */
ssize_t peer_read(struct peer *p);

/* Drops the first n bytes (a handled frame) from the input buffer. */
void peer_consume(struct peer *p, size_t n);

/* Appends to the output buffer. -1 if it would pass PEER_OUT_MAX
 * (the peer is not reading) or memory ran out. */
int peer_queue(struct peer *p, const uint8_t *bytes, size_t n);

/* Sends what the socket takes now, without waiting. Bytes may remain:
 * then wait for POLLOUT. -1 if the connection failed. */
int peer_flush(struct peer *p);

/* Frees the buffers, closes the fd. The last entry moves into the hole:
 * pointers into the table are invalid afterwards. */
void peers_remove(struct peers *ps, struct peer *p);

#endif
