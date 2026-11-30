/* frame.h -- the wire formats: the TCP frame, its payloads, and the UDP beacon.
 *
 * Every field order lives in frame.c, as named offsets. Integers are big
 * endian and are always written and read byte by byte with shifts; no C
 * struct is ever sent over a socket.
 *
 * TCP frame:  magic "CHAT" (4) | version (1) | type (1) | reserved (2)
 *             | payload_len (4, big endian) | payload (payload_len bytes)
 * UDP beacon: magic "CHAT" (4) | version (1) | type = beacon (1)
 *             | tcp_port (2) | instance_id (4) | nick_len (1) | nick
 *
 * File transfer payloads (file_id is chosen by the sender, per connection):
 *   FILE_BEGIN: file_id (4) | size (8) | name_len (1) | name
 *   FILE_DATA:  file_id (4) | data (1 .. 32 KiB)
 *   FILE_END:   file_id (4) | BLAKE2b-256 hash of the whole file (32) */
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
    FT_FILE_BEGIN = 0x03,   /* file_id + size + name */
    FT_FILE_DATA  = 0x04,   /* file_id + one chunk */
    FT_FILE_END   = 0x05,   /* file_id + hash */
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

#define FILE_NAME_MAX       255         /* bytes, without the terminating 0 */
#define FILE_CHUNK_MAX      32768u      /* 32 KiB of file data per FILE_DATA */
#define FILE_HASH_LEN       32
#define FILE_BEGIN_MAX_LEN  (13 + FILE_NAME_MAX)
#define FILE_DATA_HEAD_LEN  4           /* the data follows the file_id */
#define FILE_END_LEN        (4 + FILE_HASH_LEN)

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

/* A received file name is safe to put under downloads/: 1..FILE_NAME_MAX
 * bytes, no '/' or '\\', no "..", no control characters, not ".". */
int file_name_valid(const char *name, size_t len);

/* out must have room for FILE_BEGIN_MAX_LEN bytes; name must be valid.
 * Returns the payload length. */
size_t file_begin_encode(uint8_t *out, uint32_t file_id, uint64_t size, const char *name);
/* name receives a 0-terminated copy; an unsafe name is FRAME_BAD_PAYLOAD. */
int    file_begin_decode(const uint8_t *p, uint32_t len, uint32_t *file_id,
                         uint64_t *size, char name[FILE_NAME_MAX + 1]);

/* Writes the file_id; the caller puts the chunk right after it, at
 * out + FILE_DATA_HEAD_LEN. Returns FILE_DATA_HEAD_LEN. */
size_t file_data_encode_head(uint8_t *out, uint32_t file_id);
/* *data points INTO p (borrowed); 1 <= *n <= FILE_CHUNK_MAX. */
int    file_data_decode(const uint8_t *p, uint32_t len, uint32_t *file_id,
                        const uint8_t **data, size_t *n);

/* Returns FILE_END_LEN. */
size_t file_end_encode(uint8_t *out, uint32_t file_id, const uint8_t hash[FILE_HASH_LEN]);
int    file_end_decode(const uint8_t *p, uint32_t len, uint32_t *file_id,
                       uint8_t hash[FILE_HASH_LEN]);

/* ---- UDP beacon ---- */
/* out must have room for BEACON_MAX_LEN bytes. Returns the beacon length. */
size_t beacon_encode(uint8_t *out, uint16_t tcp_port, uint32_t instance_id,
                     const char *nick);
int    beacon_decode(const uint8_t *p, size_t len, uint16_t *tcp_port,
                     uint32_t *instance_id, char nick[NICK_MAX + 1]);

#endif
