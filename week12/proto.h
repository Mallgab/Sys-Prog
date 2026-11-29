/* proto.h -- my own declarations on top of the handed-out headers.
 *
 * The skeleton headers (frame.h, netio.h, peers.h) are the class contract
 * and are never edited. Everything extra that framedump and chat share is
 * declared here: frame types, big-endian byte helpers, the reporting
 * decoder, and the HELLO / MESSAGE payload codecs. */
#ifndef PROTO_H
#define PROTO_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "frame.h"

/* Frame types (spec 2.1). 0x40 and up are classmates' twists. */
#define TYPE_BEACON   0x01   /* UDP only; never valid inside a TCP frame */
#define TYPE_HELLO    0x10
#define TYPE_MESSAGE  0x11
#define TYPE_BYE      0x12

#define NICK_MAX          31  /* nick is 1..31 bytes, no terminating zero on the wire */
#define HELLO_KEY_LEN     32  /* public key: 32 zero bytes, no encryption */
/* VERIFY against spec 2.4: width of nick_len inside HELLO. The beacon uses
 * 4 bytes; I use 4 here too. If the spec says otherwise, change
 * HELLO_NICK_LEN_BYTES and the be32_get/be32_put calls in payload.c. */
#define HELLO_NICK_LEN_BYTES 4
#define HELLO_HEAD_LEN    (HELLO_KEY_LEN + HELLO_NICK_LEN_BYTES)
#define MESSAGE_HEAD_LEN  12  /* 8-byte timestamp + 4-byte text_len */

/* Longest line frame_read_report can produce, e.g.
 * "REJECT reason=payload_len got=4294967295 max=65536" (50 chars). */
#define REPORT_LINE_MAX   96

/* ---- big-endian helpers (frame.c). Byte by byte with shifts: never cast a
 * buffer to an integer, never depend on the host's byte order. ---- */
uint16_t be16_get(const uint8_t *p);
uint32_t be32_get(const uint8_t *p);
uint64_t be64_get(const uint8_t *p);
void     be16_put(uint8_t *p, uint16_t v);
void     be32_put(uint8_t *p, uint32_t v);
void     be64_put(uint8_t *p, uint64_t v);

/* 1 if type is one this program understands (HELLO, MESSAGE, BYE). */
int frame_type_known(uint8_t type);

/* Decoder steps 2-5 on a 12-byte header that has already been read.
 * Fills out->type, out->reserved, out->payload_len; sets out->payload = NULL.
 * Returns 0 if the header is acceptable, -1 if not; on -1 the REJECT line is
 * written to why (if why != NULL). Allocates nothing. */
int frame_header_check(const uint8_t hdr[FRAME_HEADER_LEN], struct frame *out,
                       char *why, size_t why_len);

/* The seven-step decoder (netio.c), shared by framedump and chat.
 * Reads one frame from fd. The payload goes into buf, which the CALLER owns
 * (buf_len should be FRAME_MAX_PAYLOAD); out->payload then points into buf.
 * Writes the line to print (without newline) into line:
 *   FRAME_OK  -> "OK type=.. payload_len=.." or "IGNORE type=.. payload_len=.."
 *   FRAME_BAD -> "REJECT reason=..."          (caller must close fd)
 *   FRAME_EOF -> ""  clean end before the first header byte
 *   FRAME_ERR -> ""  a system call failed, errno is set */
int frame_read_report(int fd, struct frame *out, uint8_t *buf, size_t buf_len,
                      char *line, size_t line_len);

/* ---- payload codecs (payload.c) ---- */

/* Builds a HELLO payload into out. Returns its length, or 0 if the nick is
 * not 1..31 bytes or out is too small. */
size_t hello_build(uint8_t *out, size_t out_len, const char *nick);

/* Checks a HELLO payload and copies the nick into nick (zero terminated).
 * Returns 0 if valid, -1 for "REJECT reason=hello". */
int hello_parse(const struct frame *f, char nick[NICK_MAX + 1]);

/* Builds a MESSAGE payload: timestamp, text_len, XOR-ciphered text.
 * Returns its length, or 0 if it does not fit in out / in one frame. */
size_t message_build(uint8_t *out, size_t out_len, time_t ts,
                     const char *text, size_t text_len);

/* Checks a MESSAGE payload and deciphers its text IN PLACE inside
 * f->payload. On success *text points at f->payload + 12 (not zero
 * terminated: print exactly *text_len bytes). Returns 0, or -1 for
 * "REJECT reason=message". */
int message_parse(struct frame *f, time_t *ts, const uint8_t **text,
                  size_t *text_len);

/* XORs buf with the repeating 16-byte class key, starting at key byte 0.
 * Applying it twice gives the original bytes back. */
void xor_class_key(uint8_t *buf, size_t n);

#endif
