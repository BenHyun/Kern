/*
 * The keys that let a program be installed on a card, when its seller gave it
 * others than the publicly known ones. They come as text, such as the seller's
 * message:
 *
 *   ENC: 32 hex digits
 *   MAC: 32 hex digits
 *
 * What else is on these lines or in the text does not matter. A third key
 * (KEK or DEK) is for replacing keys, which Kern does not do.
 */
#ifndef CARD_KEYS_H
#define CARD_KEYS_H

#include "../utils/attributes.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CARD_KEY_SIZE 16
#define CARD_KEYS_FILE "card-keys" // and any ending
#define CARD_KEYS_MAX_FILE 4096

typedef struct {
  uint8_t enc[CARD_KEY_SIZE], mac[CARD_KEY_SIZE];
} card_keys_t;

extern const card_keys_t card_keys_usual;

/* False unless the text has exactly one of each */
KERN_WARN_UNUSED_RESULT bool card_keys_read(const uint8_t *text, size_t len,
                                            card_keys_t *keys);

#endif // CARD_KEYS_H
