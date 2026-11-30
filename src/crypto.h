/* crypto.h -- encryption of frame payloads with Monocypher (third_party/).
 *
 * Every TCP frame payload is sealed with XChaCha20-Poly1305:
 *   wire payload = nonce (24, random) | MAC (16) | ciphertext (same length
 *                  as the plaintext)
 * The 12-byte frame header is the "associated data": it is sent in the clear
 * (the receiver needs the length before it can read), but the MAC covers it,
 * so changing the type or the length on the way makes the frame fail.
 *
 * The key is BLAKE2b-256 of the passphrase given with --key, or of
 * CRYPTO_DEFAULT_PASSPHRASE. Everyone with the same passphrase can read the
 * chat; --plain turns encryption off. UDP beacons are never encrypted. */
#ifndef CRYPTO_H
#define CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#define CRYPTO_KEY_LEN    32
#define CRYPTO_NONCE_LEN  24
#define CRYPTO_MAC_LEN    16
#define CRYPTO_OVERHEAD   (CRYPTO_NONCE_LEN + CRYPTO_MAC_LEN)   /* 40 bytes */

/* Used when --key is not given. It is in the README, so it only keeps out
 * people who did not read it: give your own --key for real secrecy. */
#define CRYPTO_DEFAULT_PASSPHRASE "rbs-sysprog-chat"

/* n random bytes from the kernel (getrandom on Linux, getentropy on macOS).
 * n <= 256. Returns 0 or -1. */
int chat_random(void *buf, size_t n);

/* key = BLAKE2b-256(passphrase). */
void chat_key_from_passphrase(uint8_t key[CRYPTO_KEY_LEN], const char *passphrase);

/* Seals plain (n bytes) into out, which must have room for CRYPTO_OVERHEAD + n
 * bytes. ad is authenticated but not encrypted. Returns 0, or -1 if no random
 * nonce could be made (then nothing may be sent). */
int chat_seal(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *plain, size_t n, uint8_t *out);

/* Opens a sealed payload of in_len bytes (in_len >= CRYPTO_OVERHEAD) into
 * plain, which must have room for in_len - CRYPTO_OVERHEAD bytes. Returns 0,
 * or -1 if the MAC is wrong (wrong key, or the bytes or the header were
 * changed); then plain holds nothing usable. */
int chat_open(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *in, size_t in_len, uint8_t *plain);

/* Overwrites secret bytes (the compiler may not optimise it away). */
void chat_wipe(void *secret, size_t n);

#endif
