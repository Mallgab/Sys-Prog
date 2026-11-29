/* discovery.h -- the UDP discovery beacon (spec 2.5) and its socket.
 * A beacon is NOT a frame: it has its own 80-byte layout and its own parser,
 * and it never goes near the frame decoder. */
#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>

#include "proto.h"

#define BEACON_PORT         47474
#define BEACON_LEN          80
#define BEACON_INTERVAL_MS  2000
#define BEACON_EXPIRY_MS    10000

/* Beacon layout:
 *   0  4  magic "RBSC"        4  1  version 1        5  1  type 0x01
 *   6  2  tcp_port (BE)       8  4  instance_id      12 32 public key (zeros)
 *   44 4  nick_len (BE)       48 32 nick, zero padded */
struct beacon {
    uint16_t tcp_port;
    uint32_t instance_id;           /* the 4 bytes read big endian */
    char nick[NICK_MAX + 1];        /* zero terminated copy */
};

/* Fills out with exactly BEACON_LEN bytes. */
void beacon_build(uint8_t out[BEACON_LEN], const struct beacon *b);

/* Returns 0 if buf is a valid beacon (exactly 80 bytes, magic, version,
 * type 0x01, nick_len 1..31, tcp_port != 0), -1 to drop it. */
int beacon_parse(const uint8_t *buf, size_t len, struct beacon *b);

/* UDP socket bound to 0.0.0.0:47474 that several instances can share,
 * with SO_BROADCAST. Returns the fd (owned by the caller) or -1. */
int discovery_open(void);

/* 4 random bytes from /dev/urandom. Returns 0 or -1. */
int discovery_random_id(uint32_t *id);

/* Sends one beacon to 127.255.255.255 and to the broadcast address of every
 * up, non-loopback IPv4 interface; or only to *override if it is non-NULL.
 * Returns how many sendto() calls succeeded. */
int beacon_send_all(int udp_fd, const uint8_t beacon[BEACON_LEN],
                    const struct in_addr *override);

/* 1 if ip belongs to this machine (127.0.0.0/8 or an interface address). */
int ip_is_local(struct in_addr ip);

/* 1 if a and b are the same host: equal, or both local to this machine.
 * Needed because one instance's beacons arrive from 127.0.0.1 AND from its
 * Wi-Fi address, while its TCP connection shows only one of them. */
int same_host(struct in_addr a, struct in_addr b);

#endif
