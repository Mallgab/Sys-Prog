/* frame.c -- encode and decode every wire format. This is the ONE place that
 * knows the field order: to change a format, change its offsets here.
 * No allocation in this file: callers pass the buffers. */
#include <string.h>

#include "frame.h"

static const uint8_t MAGIC[4] = { 'C', 'H', 'A', 'T' };

/* TCP frame header. */
enum {
    HDR_MAGIC    = 0,    /* 4 bytes */
    HDR_VERSION  = 4,    /* 1 */
    HDR_TYPE     = 5,    /* 1 */
    HDR_RESERVED = 6,    /* 2, always 0 */
    HDR_LEN      = 8     /* 4, big endian; header ends at 12 */
};

/* HELLO payload. */
enum {
    HELLO_ID       = 0,  /* 4 */
    HELLO_NICK_LEN = 4,  /* 1 */
    HELLO_NICK     = 5   /* nick_len bytes */
};

/* MSG payload. */
enum {
    MSG_TIMESTAMP = 0,   /* 8, seconds since 1970 */
    MSG_TEXT      = 8    /* the rest of the payload */
};

/* FILE_BEGIN, FILE_DATA and FILE_END payloads. */
enum {
    FB_ID       = 0,     /* 4 */
    FB_SIZE     = 4,     /* 8, big endian */
    FB_NAME_LEN = 12,    /* 1 */
    FB_NAME     = 13,    /* name_len bytes */

    FD_ID       = 0,     /* 4 */
    FD_DATA     = 4,     /* the rest: 1 .. FILE_CHUNK_MAX bytes */

    FE_ID       = 0,     /* 4 */
    FE_HASH     = 4      /* 32; payload ends at 36 */
};

/* UDP beacon. */
enum {
    BC_MAGIC    = 0,     /* 4 */
    BC_VERSION  = 4,     /* 1 */
    BC_TYPE     = 5,     /* 1, FT_BEACON */
    BC_PORT     = 6,     /* 2 */
    BC_ID       = 8,     /* 4 */
    BC_NICK_LEN = 12,    /* 1 */
    BC_NICK     = 13     /* nick_len bytes */
};

/* ---------- big endian ---------- */

void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

void put_be64(uint8_t *p, uint64_t v)
{
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

uint32_t get_be32(const uint8_t *p)
{
    /* Cast before shifting: p[0] << 24 on a plain int could overflow. */
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

uint64_t get_be64(const uint8_t *p)
{
    return ((uint64_t)get_be32(p) << 32) | get_be32(p + 4);
}

/* ---------- helpers ---------- */

const char *frame_result_str(int r)
{
    switch (r) {
    case FRAME_OK:          return "ok";
    case FRAME_BAD_MAGIC:   return "bad magic";
    case FRAME_BAD_VERSION: return "bad version";
    case FRAME_TOO_LONG:    return "payload too long";
    case FRAME_BAD_PAYLOAD: return "bad payload";
    case FRAME_BAD_MAC:     return "authentication failed (wrong --key, or only one side uses --plain)";
    default:                return "unknown error";
    }
}

int nick_valid(const char *nick, size_t len)
{
    if (len == 0 || len > NICK_MAX)
        return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)nick[i];
        if (c < 0x20 || c == 0x7f)   /* no escape sequences in the terminal */
            return 0;
    }
    return 1;
}

/* ---------- TCP frame header ---------- */

void frame_header_encode(uint8_t out[FRAME_HEADER_LEN], uint8_t type,
                         uint32_t payload_len)
{
    memcpy(out + HDR_MAGIC, MAGIC, 4);
    out[HDR_VERSION] = FRAME_VERSION;
    out[HDR_TYPE] = type;
    put_be16(out + HDR_RESERVED, 0);
    put_be32(out + HDR_LEN, payload_len);
}

int frame_header_decode(const uint8_t in[FRAME_HEADER_LEN], uint8_t *type,
                        uint32_t *payload_len)
{
    uint32_t len;

    if (memcmp(in + HDR_MAGIC, MAGIC, 4) != 0)
        return FRAME_BAD_MAGIC;
    if (in[HDR_VERSION] != FRAME_VERSION)
        return FRAME_BAD_VERSION;
    len = get_be32(in + HDR_LEN);
    if (len > FRAME_MAX_PAYLOAD)       /* checked BEFORE anyone allocates */
        return FRAME_TOO_LONG;
    *type = in[HDR_TYPE];              /* an unknown type is not an error here */
    *payload_len = len;
    return FRAME_OK;
}

/* ---------- payloads ---------- */

size_t hello_encode(uint8_t *out, uint32_t instance_id, const char *nick)
{
    size_t n = strlen(nick);           /* main.c checked 1..NICK_MAX */

    put_be32(out + HELLO_ID, instance_id);
    out[HELLO_NICK_LEN] = (uint8_t)n;
    memcpy(out + HELLO_NICK, nick, n);
    return HELLO_NICK + n;
}

int hello_decode(const uint8_t *p, uint32_t len, uint32_t *instance_id,
                 char nick[NICK_MAX + 1])
{
    size_t n;

    if (len < HELLO_NICK)
        return FRAME_BAD_PAYLOAD;
    n = p[HELLO_NICK_LEN];
    if (len != HELLO_NICK + n || !nick_valid((const char *)p + HELLO_NICK, n))
        return FRAME_BAD_PAYLOAD;
    *instance_id = get_be32(p + HELLO_ID);
    memcpy(nick, p + HELLO_NICK, n);
    nick[n] = '\0';
    return FRAME_OK;
}

size_t msg_encode(uint8_t *out, uint64_t timestamp, const char *text,
                  size_t text_len)
{
    put_be64(out + MSG_TIMESTAMP, timestamp);
    memcpy(out + MSG_TEXT, text, text_len);
    return MSG_TEXT + text_len;
}

int msg_decode(const uint8_t *p, uint32_t len, uint64_t *timestamp,
               const char **text, size_t *text_len)
{
    if (len < MSG_TEXT)
        return FRAME_BAD_PAYLOAD;
    *timestamp = get_be64(p + MSG_TIMESTAMP);
    *text = (const char *)p + MSG_TEXT;
    *text_len = len - MSG_TEXT;
    return FRAME_OK;
}

/* ---------- file transfer ---------- */

int file_name_valid(const char *name, size_t len)
{
    if (len == 0 || len > FILE_NAME_MAX)
        return 0;
    if (len == 1 && name[0] == '.')
        return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\')
            return 0;                  /* also catches an embedded 0 byte */
        if (c == '.' && i + 1 < len && name[i + 1] == '.')
            return 0;                  /* "..": no way out of downloads/ */
    }
    return 1;
}

size_t file_begin_encode(uint8_t *out, uint32_t file_id, uint64_t size, const char *name)
{
    size_t n = strlen(name);

    put_be32(out + FB_ID, file_id);
    put_be64(out + FB_SIZE, size);
    out[FB_NAME_LEN] = (uint8_t)n;
    memcpy(out + FB_NAME, name, n);
    return FB_NAME + n;
}

int file_begin_decode(const uint8_t *p, uint32_t len, uint32_t *file_id,
                      uint64_t *size, char name[FILE_NAME_MAX + 1])
{
    size_t n;

    if (len < FB_NAME)
        return FRAME_BAD_PAYLOAD;
    n = p[FB_NAME_LEN];
    if (len != FB_NAME + n || !file_name_valid((const char *)p + FB_NAME, n))
        return FRAME_BAD_PAYLOAD;
    *file_id = get_be32(p + FB_ID);
    *size = get_be64(p + FB_SIZE);
    memcpy(name, p + FB_NAME, n);
    name[n] = '\0';
    return FRAME_OK;
}

size_t file_data_encode_head(uint8_t *out, uint32_t file_id)
{
    put_be32(out + FD_ID, file_id);
    return FD_DATA;
}

int file_data_decode(const uint8_t *p, uint32_t len, uint32_t *file_id,
                     const uint8_t **data, size_t *n)
{
    if (len <= FD_DATA || len - FD_DATA > FILE_CHUNK_MAX)
        return FRAME_BAD_PAYLOAD;      /* empty or bigger than one chunk */
    *file_id = get_be32(p + FD_ID);
    *data = p + FD_DATA;
    *n = len - FD_DATA;
    return FRAME_OK;
}

size_t file_end_encode(uint8_t *out, uint32_t file_id, const uint8_t hash[FILE_HASH_LEN])
{
    put_be32(out + FE_ID, file_id);
    memcpy(out + FE_HASH, hash, FILE_HASH_LEN);
    return FILE_END_LEN;
}

int file_end_decode(const uint8_t *p, uint32_t len, uint32_t *file_id,
                    uint8_t hash[FILE_HASH_LEN])
{
    if (len != FILE_END_LEN)
        return FRAME_BAD_PAYLOAD;
    *file_id = get_be32(p + FE_ID);
    memcpy(hash, p + FE_HASH, FILE_HASH_LEN);
    return FRAME_OK;
}

/* ---------- UDP beacon ---------- */

size_t beacon_encode(uint8_t *out, uint16_t tcp_port, uint32_t instance_id,
                     const char *nick)
{
    size_t n = strlen(nick);

    memcpy(out + BC_MAGIC, MAGIC, 4);
    out[BC_VERSION] = FRAME_VERSION;
    out[BC_TYPE] = FT_BEACON;
    put_be16(out + BC_PORT, tcp_port);
    put_be32(out + BC_ID, instance_id);
    out[BC_NICK_LEN] = (uint8_t)n;
    memcpy(out + BC_NICK, nick, n);
    return BC_NICK + n;
}

int beacon_decode(const uint8_t *p, size_t len, uint16_t *tcp_port,
                  uint32_t *instance_id, char nick[NICK_MAX + 1])
{
    size_t n;

    if (len < BC_NICK)
        return FRAME_BAD_PAYLOAD;
    if (memcmp(p + BC_MAGIC, MAGIC, 4) != 0)
        return FRAME_BAD_MAGIC;
    if (p[BC_VERSION] != FRAME_VERSION)
        return FRAME_BAD_VERSION;
    if (p[BC_TYPE] != FT_BEACON)
        return FRAME_BAD_PAYLOAD;
    n = p[BC_NICK_LEN];
    if (len != BC_NICK + n || !nick_valid((const char *)p + BC_NICK, n))
        return FRAME_BAD_PAYLOAD;
    *tcp_port = get_be16(p + BC_PORT);
    if (*tcp_port == 0)
        return FRAME_BAD_PAYLOAD;
    *instance_id = get_be32(p + BC_ID);
    memcpy(nick, p + BC_NICK, n);
    nick[n] = '\0';
    return FRAME_OK;
}
