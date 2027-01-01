/*
 * Mnemonics and master fingerprints in a text or a sheet, however they are laid
 * out: in one cell, a word a cell, in rows or columns, numbered or not.
 */
#ifndef SEED_FIND_H
#define SEED_FIND_H

#include "sheet.h"

#define SEED_FIND_MAX 8

typedef struct {
  char *mnemonics[SEED_FIND_MAX]; // With the right checksum
  size_t count;
  char fingerprints[SEED_FIND_MAX][9]; // Lower case
  size_t fingerprint_count;
} seed_find_t;

/* False if there is not enough memory. Wipe with seed_find_wipe(). */
KERN_WARN_UNUSED_RESULT bool seed_find(const sheet_t *sheet,
                                       seed_find_t *found);

/* Whether the sheet names this fingerprint, of 8 hex digits */
KERN_WARN_UNUSED_RESULT bool seed_find_has_fingerprint(const seed_find_t *found,
                                                       const char *fingerprint);

void seed_find_wipe(seed_find_t *found);

#endif // SEED_FIND_H
