/* STAND-IN: replace with the official handed-out header */
#ifndef FRAME_H
#define FRAME_H

#include <stddef.h>
#include <stdint.h>

#define FRAME_MAGIC        "RBSC"
#define FRAME_VERSION      1
#define FRAME_HEADER_LEN   12
#define FRAME_MAX_PAYLOAD  65536

struct frame { uint8_t type; uint16_t reserved; uint32_t payload_len; uint8_t *payload; };

int frame_encode(const struct frame *f, uint8_t *out, size_t out_len); /* bytes written, or -1 */
int frame_decode(const uint8_t *in, size_t in_len, struct frame *out); /* 0 ok, -1 rejected */

#endif
