#ifndef CLASSKEY_H
#define CLASSKEY_H

/* The repeating 16-byte XOR key applied to MESSAGE text (spec section 2.4).
 *
 * !!! PLACEHOLDER !!!  This is NOT the class key. Until the real key from
 * the class channel is pasted here, this program will NOT interoperate with
 * classmates' programs: their text will decode to garbage and vice versa.
 *
 * It is deliberately non-zero: an all-zero key would make XOR a no-op, so the
 * "secretword must not appear on the wire" check could not catch a missing
 * cipher.
 *
 * Exactly 16 bytes; the terminating zero of the string literal is NOT part of
 * the key. Code uses CLASS_KEY_LEN, never strlen(). */
#define CLASS_KEY      "PLACEHOLDER-KEY!"
#define CLASS_KEY_LEN  16

#endif
