/* payload.c -- HELLO and MESSAGE payloads, and the class-key XOR layer.
 * Nothing here allocates: every function works in a buffer its caller owns. */
#include <string.h>

#include "classkey.h"
#include "proto.h"

_Static_assert(sizeof CLASS_KEY - 1 == CLASS_KEY_LEN,
               "the class key must be exactly 16 bytes");

void xor_class_key(uint8_t *buf, size_t n)
{
    for (size_t i = 0; i < n; i++)
        buf[i] ^= (uint8_t)CLASS_KEY[i % CLASS_KEY_LEN];
}

/* HELLO layout: [0..31] public key (zeros) | [32..35] nick_len | nick */
size_t hello_build(uint8_t *out, size_t out_len, const char *nick)
{
    size_t nick_len = strlen(nick);
    size_t total = HELLO_HEAD_LEN + nick_len;

    if (nick_len < 1 || nick_len > NICK_MAX || out_len < total)
        return 0;
    memset(out, 0, HELLO_KEY_LEN);
    be32_put(out + HELLO_KEY_LEN, (uint32_t)nick_len);
    memcpy(out + HELLO_HEAD_LEN, nick, nick_len);
    return total;
}

int hello_parse(const struct frame *f, char nick[NICK_MAX + 1])
{
    uint32_t nick_len;

    if (f->payload_len < HELLO_HEAD_LEN)
        return -1;
    nick_len = be32_get(f->payload + HELLO_KEY_LEN);
    if (nick_len < 1 || nick_len > NICK_MAX)
        return -1;
    if (nick_len != f->payload_len - HELLO_HEAD_LEN)
        return -1;
    memcpy(nick, f->payload + HELLO_HEAD_LEN, nick_len);
    nick[nick_len] = '\0';
    return 0;
}

/* MESSAGE layout: [0..7] timestamp | [8..11] text_len | text XOR key */
size_t message_build(uint8_t *out, size_t out_len, time_t ts,
                     const char *text, size_t text_len)
{
    size_t total = MESSAGE_HEAD_LEN + text_len;

    if (total > FRAME_MAX_PAYLOAD || total > out_len)
        return 0;
    be64_put(out, (uint64_t)ts);
    be32_put(out + 8, (uint32_t)text_len);
    memcpy(out + MESSAGE_HEAD_LEN, text, text_len);
    xor_class_key(out + MESSAGE_HEAD_LEN, text_len);
    return total;
}

int message_parse(struct frame *f, time_t *ts, const uint8_t **text,
                  size_t *text_len)
{
    uint32_t len;

    if (f->payload_len < MESSAGE_HEAD_LEN)
        return -1;
    len = be32_get(f->payload + 8);
    if (len != f->payload_len - MESSAGE_HEAD_LEN)
        return -1;
    *ts = (time_t)be64_get(f->payload);
    xor_class_key(f->payload + MESSAGE_HEAD_LEN, len);
    *text = f->payload + MESSAGE_HEAD_LEN;
    *text_len = len;
    return 0;
}
