/* frame.c -- encode and decode every wire format. The only file that knows
 * the field order: to change a format, change its offsets here. */
#include <string.h>

#include "frame.h"

static const uint8_t MAGIC[4] = { 'C', 'H', 'A', 'T' };

/* Header: magic (4) | version (1) | type (1) | reserved (2) | length (4). */
enum {
    HDR_MAGIC    = 0,
    HDR_VERSION  = 4,
    HDR_TYPE     = 5,
    HDR_RESERVED = 6,
    HDR_LEN      = 8
};

/* HELLO: instance_id (4) | nick_len (1) | nick. */
enum {
    HELLO_ID       = 0,
    HELLO_NICK_LEN = 4,
    HELLO_NICK     = 5
};

/* MSG: timestamp (8, seconds since 1970) | text (the rest). */
enum {
    MSG_TIMESTAMP = 0,
    MSG_TEXT      = 8
};

/* Beacon: magic (4) | version (1) | type (1) | port (2) | id (4) | nick_len (1) | nick. */
enum {
    BC_MAGIC    = 0,
    BC_VERSION  = 4,
    BC_TYPE     = 5,
    BC_PORT     = 6,
    BC_ID       = 8,
    BC_NICK_LEN = 12,
    BC_NICK     = 13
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

/* Cast before shifting: p[0] << 24 on a plain int could overflow. */
uint32_t get_be32(const uint8_t *p)
{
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

/* No control characters: a nick is printed, so no escape sequences. */
int nick_valid(const char *nick, size_t len)
{
    if (len == 0 || len > NICK_MAX)
        return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)nick[i];
        if (c < 0x20 || c == 0x7f)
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

/* The length is checked here, before anyone allocates or waits for the
 * payload. An unknown type is not an error: the receiver ignores it. */
int frame_header_decode(const uint8_t in[FRAME_HEADER_LEN], uint8_t *type,
                        uint32_t *payload_len)
{
    uint32_t len;

    if (memcmp(in + HDR_MAGIC, MAGIC, 4) != 0)
        return FRAME_BAD_MAGIC;
    if (in[HDR_VERSION] != FRAME_VERSION)
        return FRAME_BAD_VERSION;
    len = get_be32(in + HDR_LEN);
    if (len > FRAME_MAX_PAYLOAD)
        return FRAME_TOO_LONG;
    *type = in[HDR_TYPE];
    *payload_len = len;
    return FRAME_OK;
}

/* ---------- payloads ---------- */

/* The nick was already checked by main.c (1..NICK_MAX bytes). */
size_t hello_encode(uint8_t *out, uint32_t instance_id, const char *nick)
{
    size_t n = strlen(nick);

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

/* A beacon must have exactly the right length, a valid nick and port != 0. */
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
