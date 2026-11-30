/* net.h -- reliable reads and writes, TCP sockets, and whole frames. */
#ifndef NET_H
#define NET_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* Reads exactly n bytes, retrying short reads and EINTR.
 * Returns n; fewer than n if the peer closed first (0 = closed before any
 * byte); -1 on an error (errno set). */
ssize_t read_all(int fd, void *buf, size_t n);

/* Writes exactly n bytes, retrying short writes and EINTR.
 * Returns n, or -1 on an error (EPIPE if the peer is gone: SIGPIPE is ignored). */
ssize_t write_all(int fd, const void *buf, size_t n);

/* TCP listening socket on 0.0.0.0:port. port 0 = any free port.
 * *actual_port receives the real port. Returns the fd or -1. */
int net_listen(uint16_t port, uint16_t *actual_port);

/* Connects to ip:port, giving up after timeout_ms so an unreachable peer
 * cannot freeze the loop. Returns a blocking fd (owned by the caller) or -1. */
int net_connect(struct in_addr ip, uint16_t port, int timeout_ms);

/* Turns encryption on (key = 32 bytes, copied) or off (key = NULL, the old
 * key is wiped). With a key, every frame_build seals the payload and every
 * frame_parse opens it (see crypto.h); without one, payloads go in the clear. */
void net_set_key(const uint8_t *key);

/* Builds one whole frame (header + payload, sealed if a key is set) and
 * returns a pointer to it, with its length in *total; the bytes stay valid
 * until the next call (a static buffer owned by net.c). payload may be NULL
 * when len is 0. Returns NULL if it would be too long or no nonce could be
 * made. The caller queues the bytes for a peer (peers.h). */
const uint8_t *frame_build(uint8_t type, const uint8_t *payload, uint32_t len,
                           size_t *total);

enum recv_result {
    RECV_OK,       /* one whole frame was taken from the buffer */
    RECV_MORE,     /* not a whole frame yet: wait for more bytes */
    RECV_BAD,      /* the header broke the rules, or (with a key) the MAC
                      was wrong; *why says which */
    RECV_ERROR     /* out of memory */
};

/* Takes the first frame from buf, which holds the avail bytes received so
 * far from one peer, and opens it if a key is set (then *payload and *len
 * are the PLAINTEXT). Never blocks and never reads a socket: the caller
 * appends what read() returned and calls this again (peers.h).
 * On RECV_OK, *used is the frame's size on the wire (remove that many bytes
 * from the buffer) and *payload is a malloc'd buffer of *len bytes that the
 * CALLER owns and must free() (NULL when *len is 0). On every other result
 * *payload is NULL and nothing needs freeing. For RECV_BAD, *why is a
 * frame_result (bad magic, too long, bad MAC, ...). */
int frame_parse(const uint8_t *buf, size_t avail, uint8_t *type, uint8_t **payload,
                uint32_t *len, size_t *used, int *why);

#endif
