/* test_frame.c -- unit tests for frame.c (run by "make test").
 * Each CHECK prints PASS/FAIL; the exit status is the number of failures. */
#include <stdio.h>
#include <string.h>

#include "frame.h"

static int failures = 0;

#define CHECK(cond, name)                                         \
    do {                                                          \
        if (cond) {                                               \
            printf("PASS %s\n", name);                            \
        } else {                                                  \
            printf("FAIL %s  (%s:%d)\n", name, __FILE__, __LINE__); \
            failures++;                                           \
        }                                                         \
    } while (0)

static void test_big_endian(void)
{
    uint8_t b[8];

    put_be32(b, 0x11223344u);
    CHECK(b[0] == 0x11 && b[1] == 0x22 && b[2] == 0x33 && b[3] == 0x44,
          "be32 writes the most significant byte first");
    CHECK(get_be32(b) == 0x11223344u, "be32 round trip");
    put_be16(b, 0xABCD);
    CHECK(b[0] == 0xAB && b[1] == 0xCD && get_be16(b) == 0xABCD, "be16 round trip");
    put_be64(b, 0x0102030405060708ull);
    CHECK(b[0] == 0x01 && b[7] == 0x08 && get_be64(b) == 0x0102030405060708ull,
          "be64 round trip");
    put_be32(b, 0xFFFFFFFFu);
    CHECK(get_be32(b) == 0xFFFFFFFFu, "be32 high bit set (no signed overflow)");
}

static void test_header(void)
{
    uint8_t h[FRAME_HEADER_LEN];
    uint8_t type = 0;
    uint32_t len = 0;

    frame_header_encode(h, FT_MSG, 1234);
    CHECK(memcmp(h, "CHAT", 4) == 0 && h[4] == FRAME_VERSION && h[5] == FT_MSG &&
          h[6] == 0 && h[7] == 0, "header layout: magic, version, type, reserved 0");
    CHECK(frame_header_decode(h, &type, &len) == FRAME_OK && type == FT_MSG &&
          len == 1234, "header round trip");

    frame_header_encode(h, FT_MSG, FRAME_MAX_PAYLOAD);
    CHECK(frame_header_decode(h, &type, &len) == FRAME_OK,
          "payload_len = 64 KiB is accepted");

    frame_header_encode(h, FT_MSG, FRAME_MAX_PAYLOAD + 1);
    CHECK(frame_header_decode(h, &type, &len) == FRAME_TOO_LONG,
          "payload_len = 64 KiB + 1 is refused");

    put_be32(h + 8, 0xFFFFFFFFu);
    CHECK(frame_header_decode(h, &type, &len) == FRAME_TOO_LONG,
          "payload_len = 0xFFFFFFFF is refused");

    frame_header_encode(h, FT_MSG, 5);
    h[0] = 'X';
    CHECK(frame_header_decode(h, &type, &len) == FRAME_BAD_MAGIC, "wrong magic is refused");

    frame_header_encode(h, FT_MSG, 5);
    h[4] = 2;
    CHECK(frame_header_decode(h, &type, &len) == FRAME_BAD_VERSION,
          "wrong version is refused");

    frame_header_encode(h, 0x77, 0);
    CHECK(frame_header_decode(h, &type, &len) == FRAME_OK && type == 0x77,
          "unknown type passes the header check (the caller ignores it)");
}

static void test_hello(void)
{
    uint8_t p[HELLO_MAX_LEN];
    char nick[NICK_MAX + 1];
    uint32_t id = 0;
    size_t n = hello_encode(p, 0xDEADBEEFu, "alice");

    CHECK(n == 4 + 1 + 5, "hello length = id + nick_len + nick");
    CHECK(hello_decode(p, (uint32_t)n, &id, nick) == FRAME_OK && id == 0xDEADBEEFu &&
          strcmp(nick, "alice") == 0, "hello round trip");
    CHECK(hello_decode(p, (uint32_t)n - 1, &id, nick) == FRAME_BAD_PAYLOAD,
          "hello shorter than nick_len says is refused");
    CHECK(hello_decode(p, (uint32_t)n + 1, &id, nick) == FRAME_BAD_PAYLOAD,
          "hello with extra bytes is refused");
    CHECK(hello_decode(p, 3, &id, nick) == FRAME_BAD_PAYLOAD, "hello of 3 bytes is refused");
    p[4] = 0;
    CHECK(hello_decode(p, 5, &id, nick) == FRAME_BAD_PAYLOAD, "empty nick is refused");
    n = hello_encode(p, 1, "a\033[2J");
    CHECK(hello_decode(p, (uint32_t)n, &id, nick) == FRAME_BAD_PAYLOAD,
          "nick with an escape character is refused");
}

static void test_msg(void)
{
    uint8_t p[64];
    uint64_t ts = 0;
    const char *text = NULL;
    size_t tl = 0;
    size_t n = msg_encode(p, 1764500000ull, "hello", 5);

    CHECK(n == 13, "msg length = 8 + text");
    CHECK(msg_decode(p, (uint32_t)n, &ts, &text, &tl) == FRAME_OK && ts == 1764500000ull &&
          tl == 5 && memcmp(text, "hello", 5) == 0, "msg round trip");
    CHECK(msg_decode(p, 8, &ts, &text, &tl) == FRAME_OK && tl == 0, "empty text is allowed");
    CHECK(msg_decode(p, 7, &ts, &text, &tl) == FRAME_BAD_PAYLOAD,
          "msg shorter than the timestamp is refused");
}

static void test_beacon(void)
{
    uint8_t b[BEACON_MAX_LEN];
    char nick[NICK_MAX + 1];
    uint16_t port = 0;
    uint32_t id = 0;
    size_t n = beacon_encode(b, 40123, 0x01020304u, "bob");

    CHECK(n == 13 + 3, "beacon length = 13 + nick");
    CHECK(memcmp(b, "CHAT", 4) == 0 && b[5] == FT_BEACON, "beacon magic and type");
    CHECK(beacon_decode(b, n, &port, &id, nick) == FRAME_OK && port == 40123 &&
          id == 0x01020304u && strcmp(nick, "bob") == 0, "beacon round trip");
    CHECK(beacon_decode(b, n - 1, &port, &id, nick) != FRAME_OK, "truncated beacon is dropped");
    CHECK(beacon_decode(b, 5, &port, &id, nick) != FRAME_OK, "5-byte datagram is dropped");
    b[5] = FT_MSG;
    CHECK(beacon_decode(b, n, &port, &id, nick) != FRAME_OK, "wrong type is dropped");
    n = beacon_encode(b, 0, 1, "bob");
    CHECK(beacon_decode(b, n, &port, &id, nick) != FRAME_OK, "tcp_port 0 is dropped");
    b[0] = 'X';
    CHECK(beacon_decode(b, n, &port, &id, nick) == FRAME_BAD_MAGIC, "wrong magic is dropped");
}

static void test_file_names(void)
{
    CHECK(file_name_valid("photo.png", 9), "plain name is allowed");
    CHECK(file_name_valid(".bashrc", 7), "a hidden name is allowed (it stays in downloads/)");
    CHECK(!file_name_valid("", 0), "empty name is refused");
    CHECK(!file_name_valid(".", 1), "\".\" is refused");
    CHECK(!file_name_valid("..", 2), "\"..\" is refused");
    CHECK(!file_name_valid("a..b", 4), "a name containing \"..\" is refused");
    CHECK(!file_name_valid("../etc/passwd", 13), "a path going up is refused");
    CHECK(!file_name_valid("/etc/passwd", 11), "an absolute path is refused");
    CHECK(!file_name_valid("dir/x", 5), "a name with '/' is refused");
    CHECK(!file_name_valid("a\\b", 3), "a name with a backslash is refused");
    CHECK(!file_name_valid("a\nb", 3), "a name with a newline is refused");
    CHECK(!file_name_valid("a\0b", 3), "a name with a 0 byte is refused");
}

static void test_file_frames(void)
{
    uint8_t buf[FILE_BEGIN_MAX_LEN + 8], hash[FILE_HASH_LEN], back[FILE_HASH_LEN];
    char name[FILE_NAME_MAX + 1];
    uint64_t size;
    uint32_t id;
    const uint8_t *data;
    size_t n, len;

    len = file_begin_encode(buf, 7, 5242880ull, "x.png");
    CHECK(len == 13 + 5, "FILE_BEGIN length is 13 + name");
    CHECK(file_begin_decode(buf, (uint32_t)len, &id, &size, name) == FRAME_OK &&
          id == 7 && size == 5242880ull && strcmp(name, "x.png") == 0, "FILE_BEGIN round trip");
    CHECK(file_begin_decode(buf, (uint32_t)len - 1, &id, &size, name) == FRAME_BAD_PAYLOAD,
          "FILE_BEGIN with a wrong name_len is refused");
    len = file_begin_encode(buf, 7, 1, "ok");
    memcpy(buf + 13, "..", 2);                 /* a hostile sender */
    CHECK(file_begin_decode(buf, (uint32_t)len, &id, &size, name) == FRAME_BAD_PAYLOAD,
          "FILE_BEGIN with name \"..\" is refused");

    CHECK(file_data_encode_head(buf, 9) == FILE_DATA_HEAD_LEN, "FILE_DATA head is 4 bytes");
    memcpy(buf + 4, "abc", 3);
    CHECK(file_data_decode(buf, 7, &id, &data, &n) == FRAME_OK && id == 9 && n == 3 &&
          memcmp(data, "abc", 3) == 0, "FILE_DATA round trip");
    CHECK(file_data_decode(buf, 4, &id, &data, &n) == FRAME_BAD_PAYLOAD, "empty FILE_DATA is refused");
    CHECK(file_data_decode(buf, 4 + FILE_CHUNK_MAX, &id, &data, &n) == FRAME_OK,
          "FILE_DATA of exactly 32 KiB is allowed");
    CHECK(file_data_decode(buf, 4 + FILE_CHUNK_MAX + 1, &id, &data, &n) == FRAME_BAD_PAYLOAD,
          "FILE_DATA over 32 KiB is refused");

    for (int i = 0; i < FILE_HASH_LEN; i++)
        hash[i] = (uint8_t)i;
    len = file_end_encode(buf, 11, hash);
    CHECK(len == FILE_END_LEN && file_end_decode(buf, (uint32_t)len, &id, back) == FRAME_OK &&
          id == 11 && memcmp(hash, back, sizeof hash) == 0, "FILE_END round trip");
    CHECK(file_end_decode(buf, (uint32_t)len - 1, &id, back) == FRAME_BAD_PAYLOAD,
          "FILE_END of the wrong length is refused");
}

int main(void)
{
    test_big_endian();
    test_header();
    test_hello();
    test_msg();
    test_beacon();
    test_file_names();
    test_file_frames();
    printf("unit tests: %d failure(s)\n", failures);
    return failures;
}
