/* crypto.c -- XChaCha20-Poly1305 sealing of frame payloads (Monocypher). */
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

#include "crypto.h"
#include "monocypher.h"

/* Offsets inside a sealed payload. */
enum { SEAL_NONCE = 0, SEAL_MAC = CRYPTO_NONCE_LEN, SEAL_TEXT = CRYPTO_OVERHEAD };

int chat_random(void *buf, size_t n)
{
#if defined(__linux__)
    return getrandom(buf, n, 0) == (ssize_t)n ? 0 : -1;
#else
    return getentropy(buf, n);           /* macOS has no getrandom() */
#endif
}

void chat_key_from_passphrase(uint8_t key[CRYPTO_KEY_LEN], const char *passphrase)
{
    crypto_blake2b(key, CRYPTO_KEY_LEN, (const uint8_t *)passphrase, strlen(passphrase));
}

int chat_seal(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *plain, size_t n, uint8_t *out)
{
    /* A fresh random 24-byte nonce for every frame. 24 bytes are enough that
     * two random nonces never repeat in practice (a repeat would leak). */
    if (chat_random(out + SEAL_NONCE, CRYPTO_NONCE_LEN) != 0)
        return -1;
    crypto_aead_lock(out + SEAL_TEXT, out + SEAL_MAC, key, out + SEAL_NONCE,
                     ad, ad_len, plain, n);
    return 0;
}

int chat_open(const uint8_t key[CRYPTO_KEY_LEN], const uint8_t *ad, size_t ad_len,
              const uint8_t *in, size_t in_len, uint8_t *plain)
{
    if (in_len < CRYPTO_OVERHEAD)
        return -1;                       /* too short to hold nonce + MAC */
    /* Checks the MAC first; decrypts only if it is right. */
    return crypto_aead_unlock(plain, in + SEAL_MAC, key, in + SEAL_NONCE,
                              ad, ad_len, in + SEAL_TEXT, in_len - CRYPTO_OVERHEAD);
}

void chat_wipe(void *secret, size_t n)
{
    crypto_wipe(secret, n);
}
