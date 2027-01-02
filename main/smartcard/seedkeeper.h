/*
 * Mnemonics on a smart card that runs the SeedKeeper applet, behind its PIN.
 * https://github.com/Toporin/Seedkeeper-Applet
 *
 * A mnemonic is stored the way other SeedKeeper programs store and read it.
 * All traffic but the status goes through the encrypted channel of the card.
 *
 * One card, one task at a time. Every call may take seconds.
 */
#ifndef SEEDKEEPER_H
#define SEEDKEEPER_H

#include "../utils/attributes.h"
#include "card_status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SEEDKEEPER_PIN_MIN 4
#define SEEDKEEPER_PIN_MAX 16
#define SEEDKEEPER_PIN_TRIES 5 // On a card Kern sets up
#define SEEDKEEPER_LABEL_MAX 127

typedef struct {
  uint8_t version_major, version_minor; // Of the protocol, 0.2 at present
  bool set_up;                          // Has a PIN
  uint8_t pin_tries;
} seedkeeper_info_t;

typedef struct {
  uint16_t id;
  char label[SEEDKEEPER_LABEL_MAX + 1]; // Printable ASCII, others as '?'
  uint8_t type, subtype;
  uint8_t fingerprint[4];
} seedkeeper_item_t;

/* Wakes the card and starts the encrypted channel. Call it again after any
 * failure other than a wrong PIN. */
KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_open(uint32_t timeout_ms,
                                                      seedkeeper_info_t *info);

/* Gives a new card its PIN, which must be entered right after. */
KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_set_up(const char *pin);

/* On CARD_WRONG_PIN, *tries_left says how many are left. */
KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_enter_pin(const char *pin,
                                                           int *tries_left);

/* Lists what Kern can read. The others are only counted. */
KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_list(seedkeeper_item_t *items,
                                                      size_t max, size_t *count,
                                                      size_t *others);

/* Stores a mnemonic without its passphrase, and reads it back to compare. */
KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_save(const char *mnemonic,
                                                      const char *label);

/* *mnemonic is for SECURE_FREE_STRING(). *has_passphrase tells that the card
 * has one with it, which Kern leaves there. */
KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_load(
    const seedkeeper_item_t *item, char **mnemonic, bool *has_passphrase);

KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_erase(uint16_t id);

/* Erases a card whose PIN is lost, with all that is on it, by using up every
 * try. It may then be set up anew. */
KERN_WARN_UNUSED_RESULT card_status_t seedkeeper_erase_card(void);

/* Turns the card and the USB port off and forgets the session. */
void seedkeeper_close(void);

#endif // SEEDKEEPER_H
