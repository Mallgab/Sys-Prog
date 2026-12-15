/* net.h -- TCP sockets, and building and parsing whole frames (sealed with
 * crypto.h when a key is set). */
#ifndef NET_H
#define NET_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>

/* Listens on 0.0.0.0:port; port 0 = any free port, the real one goes to
 * *actual_port. Returns the fd or -1. */
int net_listen(uint16_t port, uint16_t *actual_port);

/* Connects, giving up after timeout_ms. Returns a blocking fd or -1. */
int net_connect(struct in_addr ip, uint16_t port, int timeout_ms);

/* Encryption on (32-byte key, copied) or off (NULL: the old key is wiped). */
void net_set_key(const uint8_t *key);

/* Builds header + (sealed) payload in a static buffer, valid until the next
 * call. Returns NULL if it would be too long or no nonce could be made. */
const uint8_t *frame_build(uint8_t type, const uint8_t *payload, uint32_t len,
                           size_t *total);

/* OK: a whole frame was taken. MORE: wait for more bytes.
 * BAD: bad header or MAC, *why says which. */
enum recv_result {
    RECV_OK,
    RECV_MORE,
    RECV_BAD
};

/* Takes the first whole frame from the avail bytes in buf, without
 * blocking. On RECV_OK, out (the caller's FRAME_MAX_PAYLOAD bytes) holds the
 * plaintext of *len bytes, and *used is the frame's size on the wire. */
int frame_parse(const uint8_t *buf, size_t avail, uint8_t *type, uint8_t *out,
                uint32_t *len, size_t *used, int *why);

#endif
