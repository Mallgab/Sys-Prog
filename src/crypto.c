/* crypto.c -- XChaCha20-Poly1305 sealing of frame payloads (Monocypher). */
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

#include "crypto.h"
#include "monocypher.h"

/* Offsets inside a sealed payload. */
enum { SEAL_NONCE = 0, SEAL_MAC = CRYPTO_NONCE_LEN, SEAL_TEXT = CRYPTO_OVERHEAD };

/* getrandom on Linux; macOS has only getentropy. */
int chat_random(void *buf, size_t n)
{
#if defined(__linux__)
    return getrandom(buf, n, 0) == (ssize_t)n ? 0 : -1;
#else
    return getentropy(buf, n);
#endif
}

void chat_key_from_passphrase(uint8_t key[CRYPTO_KEY_LEN], const char *passphrase)
{
    crypto_blake2b(key, CRYPTO_KEY_LEN, (const uint8_t *)passphrase, strlen(passphrase));
}

/* A fresh random nonce for every frame: 24 bytes never repeat in practice. */
int chat_seal(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *plain, size_t n, uint8_t *out)
{
    if (chat_random(out + SEAL_NONCE, CRYPTO_NONCE_LEN) != 0)
        return -1;
    crypto_aead_lock(out + SEAL_TEXT, out + SEAL_MAC, key, out + SEAL_NONCE,
                     ad, ad_len, plain, n);
    return 0;
}

/* Too short for nonce + MAC is refused. Monocypher checks the MAC first
 * and decrypts only if it is right. */
int chat_open(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *in, size_t in_len, uint8_t *plain)
{
    if (in_len < CRYPTO_OVERHEAD)
        return -1;
    return crypto_aead_unlock(plain, in + SEAL_MAC, key, in + SEAL_NONCE,
                              ad, ad_len, in + SEAL_TEXT, in_len - CRYPTO_OVERHEAD);
}

void chat_wipe(void *secret, size_t n)
{
    crypto_wipe(secret, n);
}
