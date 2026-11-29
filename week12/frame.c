/* frame.c -- the frame header in memory: big-endian helpers, the header
 * checks (decoder steps 2-5), and frame_encode / frame_decode from frame.h.
 * No I/O and no allocation in this file. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "frame.h"
#include "proto.h"

/* ---- big-endian helpers: most significant byte first ---- */

uint16_t be16_get(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

uint32_t be32_get(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

uint64_t be64_get(const uint8_t *p)
{
    return ((uint64_t)be32_get(p) << 32) | (uint64_t)be32_get(p + 4);
}

void be16_put(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xff);
}

void be32_put(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xff);
    p[2] = (uint8_t)((v >> 8) & 0xff);
    p[3] = (uint8_t)(v & 0xff);
}

void be64_put(uint8_t *p, uint64_t v)
{
    be32_put(p, (uint32_t)(v >> 32));
    be32_put(p + 4, (uint32_t)(v & 0xffffffffu));
}

int frame_type_known(uint8_t type)
{
    return type == TYPE_HELLO || type == TYPE_MESSAGE || type == TYPE_BYE;
}

/* Decoder steps 2, 3, 4, 5. Step 5 runs before anyone reads or allocates
 * the payload, so a hostile length costs nothing. */
int frame_header_check(const uint8_t hdr[FRAME_HEADER_LEN], struct frame *out,
                       char *why, size_t why_len)
{
    /* Step 2: magic, the 4 ASCII bytes "RBSC". */
    if (memcmp(hdr, FRAME_MAGIC, 4) != 0) {
        if (why != NULL)
            snprintf(why, why_len, "REJECT reason=magic");
        return -1;
    }
    /* Step 3: version. */
    if (hdr[4] != FRAME_VERSION) {
        if (why != NULL)
            snprintf(why, why_len, "REJECT reason=version got=%u",
                     (unsigned)hdr[4]);
        return -1;
    }
    /* Step 4: assemble the fields with shifts. reserved is stored, not
     * checked: the receiver accepts any value. */
    out->type        = hdr[5];
    out->reserved    = be16_get(hdr + 6);
    out->payload_len = be32_get(hdr + 8);
    out->payload     = NULL;
    /* Step 5: the length limit, 65536 inclusive. */
    if (out->payload_len > FRAME_MAX_PAYLOAD) {
        if (why != NULL)
            snprintf(why, why_len,
                     "REJECT reason=payload_len got=%" PRIu32 " max=%d",
                     out->payload_len, FRAME_MAX_PAYLOAD);
        return -1;
    }
    return 0;
}

/* Writes header + payload into out. The reserved field is always sent as 0,
 * whatever f->reserved holds. Returns the number of bytes written, or -1 if
 * the payload is too long or out is too small. */
int frame_encode(const struct frame *f, uint8_t *out, size_t out_len)
{
    size_t total;

    if (f->payload_len > FRAME_MAX_PAYLOAD)
        return -1;
    total = FRAME_HEADER_LEN + (size_t)f->payload_len;
    if (out_len < total)
        return -1;

    memcpy(out, FRAME_MAGIC, 4);
    out[4] = FRAME_VERSION;
    out[5] = f->type;
    be16_put(out + 6, 0);
    be32_put(out + 8, f->payload_len);
    if (f->payload_len > 0)
        memcpy(out + FRAME_HEADER_LEN, f->payload, f->payload_len);
    return (int)total;
}

/* Decodes one frame from a memory buffer. On success out->payload points
 * INTO in (no copy, no allocation), so it is only valid while in is. */
int frame_decode(const uint8_t *in, size_t in_len, struct frame *out)
{
    if (in_len < FRAME_HEADER_LEN)
        return -1;
    if (frame_header_check(in, out, NULL, 0) != 0)
        return -1;
    if (in_len - FRAME_HEADER_LEN < (size_t)out->payload_len)
        return -1;
    /* struct frame has a non-const payload pointer; the bytes are only read. */
    out->payload = (uint8_t *)(in + FRAME_HEADER_LEN);
    return 0;
}
