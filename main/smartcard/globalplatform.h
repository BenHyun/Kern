/*
 * Installing a program on a blank smart card (GlobalPlatform 2.3), through
 * SCP02 or SCP03, with the keys that its seller put on it.
 *
 * A card counts wrong keys and is lost for good after some. So the card has to
 * prove first that it has these keys: if it does not, it is left alone, and
 * the keys are never tried a second time by themselves.
 */
#ifndef GLOBALPLATFORM_H
#define GLOBALPLATFORM_H

#include "../utils/attributes.h"
#include "card_keys.h"
#include "card_status.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
  const uint8_t *package; // Its identifier
  size_t package_len;
  const uint8_t *applet; // In the package, and as installed
  size_t applet_len;
  const uint8_t *code; // Load file: the components in their order
  size_t code_len;
} gp_package_t;

/* Expects ccid_connect() to have been done. *percent may be read meanwhile. */
KERN_WARN_UNUSED_RESULT card_status_t gp_install(const gp_package_t *package,
                                                 const card_keys_t *keys,
                                                 volatile uint8_t *percent);

#endif // GLOBALPLATFORM_H
