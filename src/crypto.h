/* crypto.h -- encrypts frame payloads with XChaCha20-Poly1305 (Monocypher).
 * Sealed payload: nonce (24, random) | MAC (16) | ciphertext. The frame header
 * is associated data: sent in the clear, but covered by the MAC.
 * Key = BLAKE2b-256(passphrase). */
#ifndef CRYPTO_H
#define CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#define CRYPTO_KEY_LEN    32
#define CRYPTO_NONCE_LEN  24
#define CRYPTO_MAC_LEN    16
#define CRYPTO_OVERHEAD   (CRYPTO_NONCE_LEN + CRYPTO_MAC_LEN)

/* Used without --key. It is public (in the README): give your own --key. */
#define CRYPTO_DEFAULT_PASSPHRASE "rbs-sysprog-chat"

/* n (<= 256) random bytes from the kernel. Returns 0 or -1. */
int chat_random(void *buf, size_t n);

void chat_key_from_passphrase(uint8_t key[CRYPTO_KEY_LEN], const char *passphrase);

/* Seals n bytes into out (room for CRYPTO_OVERHEAD + n).
 * Returns -1 if no random nonce could be made: then send nothing. */
int chat_seal(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *plain, size_t n, uint8_t *out);

/* Opens in_len sealed bytes into plain (room for in_len - CRYPTO_OVERHEAD).
 * Returns -1 if the MAC is wrong: wrong key, or changed bytes or header. */
int chat_open(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *in, size_t in_len, uint8_t *plain);

/* Overwrites secrets in a way the compiler cannot optimise away. */
void chat_wipe(void *secret, size_t n);

#endif
