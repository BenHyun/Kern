/*
 * DES, for the older of the two protocols in which blank smart cards take
 * programs. Not for secrets: slow, and open to timing attacks.
 */
#ifndef DES_H
#define DES_H

#include <stdbool.h>
#include <stdint.h>

#define DES_BLOCK 8
#define DES2_KEY 16

void des_block(const uint8_t key[DES_BLOCK], bool encrypt,
               const uint8_t in[DES_BLOCK], uint8_t out[DES_BLOCK]);

/* Triple DES with two keys, encryption only. */
void des2_encrypt(const uint8_t key[DES2_KEY], const uint8_t in[DES_BLOCK],
                  uint8_t out[DES_BLOCK]);

#endif // DES_H
