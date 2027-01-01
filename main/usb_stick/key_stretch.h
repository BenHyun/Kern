/*
 * The slow step between a BitLocker password and its key: 2^20 rounds of
 * SHA-256 over what the last round gave, a start value, a salt and a counter.
 */
#ifndef KEY_STRETCH_H
#define KEY_STRETCH_H

#include "../utils/attributes.h"
#include <stdbool.h>
#include <stdint.h>

#define KEY_STRETCH_ROUNDS 0x100000u

/* tick, if given, hears of the progress now and then, and ends it with false.
 */
typedef bool (*key_stretch_tick_t)(uint8_t percent, void *arg);

/* start is the double SHA-256 of the password. False if tick ended it. */
KERN_WARN_UNUSED_RESULT bool
key_stretch(const uint8_t start[32], const uint8_t salt[16], uint32_t rounds,
            key_stretch_tick_t tick, void *arg, uint8_t key[32]);

#endif // KEY_STRETCH_H
