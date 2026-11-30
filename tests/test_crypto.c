/* test_crypto.c -- unit tests for crypto.c (run by "make test").
 * Each CHECK prints PASS/FAIL; the exit status is the number of failures. */
#include <stdio.h>
#include <string.h>

#include "crypto.h"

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

static const uint8_t AD[12] = { 'C', 'H', 'A', 'T', 1, 2, 0, 0, 0, 0, 0, 45 };
static const char TEXT[] = "the secret word is pineapple";   /* 28 bytes */
#define N (sizeof TEXT - 1)

/* 1 if needle occurs in buf (memmem is not standard C). */
static int contains(const uint8_t *buf, size_t n, const char *needle)
{
    size_t k = strlen(needle);

    for (size_t i = 0; i + k <= n; i++)
        if (memcmp(buf + i, needle, k) == 0)
            return 1;
    return 0;
}

static void test_round_trip(void)
{
    uint8_t key[CRYPTO_KEY_LEN], out[CRYPTO_OVERHEAD + N], back[N];

    chat_key_from_passphrase(key, "s3cret");
    CHECK(chat_seal(key, AD, sizeof AD, (const uint8_t *)TEXT, N, out) == 0, "seal works");
    CHECK(!contains(out, sizeof out, "pineapple"), "sealed bytes do not contain the text");
    CHECK(chat_open(key, AD, sizeof AD, out, sizeof out, back) == 0, "open with the same key works");
    CHECK(memcmp(back, TEXT, N) == 0, "open gives back the text");
}

static void test_refusals(void)
{
    uint8_t key[CRYPTO_KEY_LEN], other[CRYPTO_KEY_LEN];
    uint8_t out[CRYPTO_OVERHEAD + N], bad[CRYPTO_OVERHEAD + N], back[N];
    uint8_t ad2[sizeof AD];

    chat_key_from_passphrase(key, "s3cret");
    chat_key_from_passphrase(other, "wrong");
    chat_seal(key, AD, sizeof AD, (const uint8_t *)TEXT, N, out);

    CHECK(chat_open(other, AD, sizeof AD, out, sizeof out, back) != 0, "wrong key is refused");
    memcpy(bad, out, sizeof bad);
    bad[CRYPTO_OVERHEAD + 3] ^= 0x01;
    CHECK(chat_open(key, AD, sizeof AD, bad, sizeof bad, back) != 0, "one changed ciphertext bit is refused");
    memcpy(bad, out, sizeof bad);
    bad[CRYPTO_NONCE_LEN] ^= 0x80;
    CHECK(chat_open(key, AD, sizeof AD, bad, sizeof bad, back) != 0, "a changed MAC is refused");
    memcpy(ad2, AD, sizeof ad2);
    ad2[5] = 0x06;                       /* the frame type, MSG -> BYE */
    CHECK(chat_open(key, ad2, sizeof ad2, out, sizeof out, back) != 0, "a changed header (type) is refused");
    CHECK(chat_open(key, AD, sizeof AD, out, CRYPTO_OVERHEAD - 1, back) != 0, "shorter than nonce + MAC is refused");
}

static void test_nonces_and_keys(void)
{
    uint8_t key[CRYPTO_KEY_LEN], k2[CRYPTO_KEY_LEN], o1[CRYPTO_OVERHEAD + N], o2[CRYPTO_OVERHEAD + N];
    uint8_t empty_out[CRYPTO_OVERHEAD], dummy[1];

    chat_key_from_passphrase(key, "s3cret");
    chat_key_from_passphrase(k2, "s3cret");
    CHECK(memcmp(key, k2, sizeof key) == 0, "same passphrase gives the same key");
    chat_key_from_passphrase(k2, "s3creT");
    CHECK(memcmp(key, k2, sizeof key) != 0, "a different passphrase gives a different key");

    chat_seal(key, AD, sizeof AD, (const uint8_t *)TEXT, N, o1);
    chat_seal(key, AD, sizeof AD, (const uint8_t *)TEXT, N, o2);
    CHECK(memcmp(o1, o2, CRYPTO_NONCE_LEN) != 0, "every seal uses a new nonce");
    CHECK(memcmp(o1 + CRYPTO_OVERHEAD, o2 + CRYPTO_OVERHEAD, N) != 0,
          "the same text seals to different bytes");

    CHECK(chat_seal(key, AD, sizeof AD, NULL, 0, empty_out) == 0 &&
          chat_open(key, AD, sizeof AD, empty_out, sizeof empty_out, dummy) == 0,
          "an empty payload (BYE) seals and opens");
}

int main(void)
{
    test_round_trip();
    test_refusals();
    test_nonces_and_keys();
    printf("crypto tests: %d failure(s)\n", failures);
    return failures;
}
