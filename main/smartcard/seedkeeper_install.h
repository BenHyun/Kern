/*
 * Puts the SeedKeeper applet on a blank card, from the file its authors
 * publish. Kern does not carry the file, and takes no other than this one.
 */
#ifndef SEEDKEEPER_INSTALL_H
#define SEEDKEEPER_INSTALL_H

#include "../utils/attributes.h"
#include "card_keys.h"
#include "card_status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SEEDKEEPER_FILE "SeedKeeper-v0.2-0.1.cap"
#define SEEDKEEPER_FILE_SIZE 93554
#define SEEDKEEPER_FILE_URL "github.com/Toporin/Seedkeeper-Applet"

KERN_WARN_UNUSED_RESULT bool seedkeeper_is_file(const uint8_t *file,
                                                size_t len);

/* CARD_NO_FILE if it is another file. After CARD_OTHER_KEYS, do not try the
 * same card with the same keys again. */
KERN_WARN_UNUSED_RESULT card_status_t
seedkeeper_install(const uint8_t *file, size_t len, const card_keys_t *keys,
                   volatile uint8_t *percent);

#endif // SEEDKEEPER_INSTALL_H
