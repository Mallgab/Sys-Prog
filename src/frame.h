/* frame.h -- the wire formats: the TCP frame, its payloads, the UDP beacon.
 * Big endian, written byte by byte with shifts: no C struct is ever sent.
 *   TCP frame:  "CHAT" (4) | version (1) | type (1) | reserved (2) | length (4) | payload
 *   UDP beacon: "CHAT" (4) | version (1) | type (1) | tcp_port (2) | id (4) | nick_len (1) | nick */
#ifndef FRAME_H
#define FRAME_H

#include <stddef.h>
#include <stdint.h>

#define FRAME_VERSION      1
#define FRAME_HEADER_LEN   12
#define FRAME_MAX_PAYLOAD  65536u
#define NICK_MAX           31

/* Frame types. Any other type is ignored by the receiver. */
enum frame_type {
    FT_HELLO      = 0x01,
    FT_MSG        = 0x02,
    FT_BYE        = 0x06,
    FT_BEACON     = 0x10
};

/* Results of the decode functions. BAD_MAC comes from frame_parse (net.c). */
enum frame_result {
    FRAME_OK          =  0,
    FRAME_BAD_MAGIC   = -1,
    FRAME_BAD_VERSION = -2,
    FRAME_TOO_LONG    = -3,
    FRAME_BAD_PAYLOAD = -4,
    FRAME_BAD_MAC     = -5
};

#define HELLO_MAX_LEN   (4 + 1 + NICK_MAX)
#define MSG_HEAD_LEN    8
#define MSG_TEXT_MAX    (FRAME_MAX_PAYLOAD - MSG_HEAD_LEN)
#define BEACON_MAX_LEN  (13 + NICK_MAX)

/* Big-endian helpers: explicit shifts work the same on any CPU. */
void     put_be16(uint8_t *p, uint16_t v);
void     put_be32(uint8_t *p, uint32_t v);
void     put_be64(uint8_t *p, uint64_t v);
uint16_t get_be16(const uint8_t *p);
uint32_t get_be32(const uint8_t *p);
uint64_t get_be64(const uint8_t *p);

const char *frame_result_str(int r);

/* 1..NICK_MAX bytes, no control characters. */
int nick_valid(const char *nick, size_t len);

/* Header. decode checks magic, version and the 64 KiB limit. */
void frame_header_encode(uint8_t out[FRAME_HEADER_LEN], uint8_t type,
                         uint32_t payload_len);
int  frame_header_decode(const uint8_t in[FRAME_HEADER_LEN], uint8_t *type,
                         uint32_t *payload_len);

/* HELLO: instance_id (4) | nick_len (1) | nick. */
size_t hello_encode(uint8_t *out, uint32_t instance_id, const char *nick);
int    hello_decode(const uint8_t *p, uint32_t len, uint32_t *instance_id,
                    char nick[NICK_MAX + 1]);

/* MSG: timestamp (8) | text. decode's *text points into p, not 0-terminated. */
size_t msg_encode(uint8_t *out, uint64_t timestamp, const char *text,
                  size_t text_len);
int    msg_decode(const uint8_t *p, uint32_t len, uint64_t *timestamp,
                  const char **text, size_t *text_len);

/* Beacon (UDP). */
size_t beacon_encode(uint8_t *out, uint16_t tcp_port, uint32_t instance_id,
                     const char *nick);
int    beacon_decode(const uint8_t *p, size_t len, uint16_t *tcp_port,
                     uint32_t *instance_id, char nick[NICK_MAX + 1]);

#endif
