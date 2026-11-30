/* frame.h -- the wire formats: the TCP frame, its payloads, and the UDP beacon.
 *
 * Every field order lives in frame.c, as named offsets. Integers are big
 * endian and are always written and read byte by byte with shifts; no C
 * struct is ever sent over a socket.
 *
 * TCP frame:  magic "CHAT" (4) | version (1) | type (1) | reserved (2)
 *             | payload_len (4, big endian) | payload (payload_len bytes)
 * UDP beacon: magic "CHAT" (4) | version (1) | type = beacon (1)
 *             | tcp_port (2) | instance_id (4) | nick_len (1) | nick */
#ifndef FRAME_H
#define FRAME_H

#include <stddef.h>
#include <stdint.h>

#define FRAME_VERSION      1
#define FRAME_HEADER_LEN   12
#define FRAME_MAX_PAYLOAD  65536u      /* 64 KiB, checked before allocating */
#define NICK_MAX           31          /* bytes, without the terminating 0 */

/* Frame types. Any other value is ignored by the receiver. */
enum frame_type {
    FT_HELLO      = 0x01,   /* instance_id + nick */
    FT_MSG        = 0x02,   /* 8-byte timestamp + text */
    FT_FILE_BEGIN = 0x03,   /* phase 4 */
    FT_FILE_DATA  = 0x04,   /* phase 4 */
    FT_FILE_END   = 0x05,   /* phase 4 */
    FT_BYE        = 0x06,   /* empty */
    FT_BEACON     = 0x10    /* UDP only, never inside a TCP frame */
};

/* Results of the decode functions. */
enum frame_result {
    FRAME_OK          =  0,
    FRAME_BAD_MAGIC   = -1,
    FRAME_BAD_VERSION = -2,
    FRAME_TOO_LONG    = -3,   /* payload_len > FRAME_MAX_PAYLOAD */
    FRAME_BAD_PAYLOAD = -4,   /* the payload does not match its type */
    FRAME_BAD_MAC     = -5    /* decryption failed: wrong key, or changed bytes */
};

#define HELLO_MAX_LEN   (4 + 1 + NICK_MAX)
#define MSG_HEAD_LEN    8
#define MSG_TEXT_MAX    (FRAME_MAX_PAYLOAD - MSG_HEAD_LEN)
#define BEACON_MAX_LEN  (13 + NICK_MAX)

/* Big-endian helpers: explicit shifts, so the code works on any CPU. */
void     put_be16(uint8_t *p, uint16_t v);
void     put_be32(uint8_t *p, uint32_t v);
void     put_be64(uint8_t *p, uint64_t v);
uint16_t get_be16(const uint8_t *p);
uint32_t get_be32(const uint8_t *p);
uint64_t get_be64(const uint8_t *p);

/* Text for a frame_result, for log lines. */
const char *frame_result_str(int r);

/* A nick is valid if it has 1..NICK_MAX bytes and no control characters. */
int nick_valid(const char *nick, size_t len);

/* ---- TCP frame header ---- */
void frame_header_encode(uint8_t out[FRAME_HEADER_LEN], uint8_t type,
                         uint32_t payload_len);
/* Checks magic, version and the length limit. Returns FRAME_OK or an error. */
int  frame_header_decode(const uint8_t in[FRAME_HEADER_LEN], uint8_t *type,
                         uint32_t *payload_len);

/* ---- payloads ---- */
/* out must have room for HELLO_MAX_LEN bytes. Returns the payload length. */
size_t hello_encode(uint8_t *out, uint32_t instance_id, const char *nick);
/* nick receives a 0-terminated copy. */
int    hello_decode(const uint8_t *p, uint32_t len, uint32_t *instance_id,
                    char nick[NICK_MAX + 1]);

/* out must have room for MSG_HEAD_LEN + text_len bytes;
 * text_len must be <= MSG_TEXT_MAX. Returns the payload length. */
size_t msg_encode(uint8_t *out, uint64_t timestamp, const char *text,
                  size_t text_len);
/* *text points INTO p (borrowed, not 0-terminated). */
int    msg_decode(const uint8_t *p, uint32_t len, uint64_t *timestamp,
                  const char **text, size_t *text_len);

/* ---- UDP beacon ---- */
/* out must have room for BEACON_MAX_LEN bytes. Returns the beacon length. */
size_t beacon_encode(uint8_t *out, uint16_t tcp_port, uint32_t instance_id,
                     const char *nick);
int    beacon_decode(const uint8_t *p, size_t len, uint16_t *tcp_port,
                     uint32_t *instance_id, char nick[NICK_MAX + 1]);

#endif
