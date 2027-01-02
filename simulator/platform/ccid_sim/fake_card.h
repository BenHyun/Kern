/*
 * A pretend smart card with the SeedKeeper applet, as far as Kern uses it.
 * Written from the description of its protocol. It keeps what it is given in
 * the memory of the program, in the clear.
 */
#ifndef FAKE_CARD_H
#define FAKE_CARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FAKE_CARD_MAX_RESPONSE 258

/* A new card, with or without the applet on it. */
void fake_card_new(bool applet);

/* Power on: the PIN has to be entered again. */
void fake_card_power_on(void);

/* Returns the length of the answer, status word included. */
size_t fake_card_command(const uint8_t *command, size_t len,
                         uint8_t response[FAKE_CARD_MAX_RESPONSE]);

/* Flips a byte of the first secret on the card. */
void fake_card_damage(void);

/* Adds an item of another program. */
void fake_card_add(uint8_t type, uint8_t subtype, uint8_t rights,
                   const char *label, const void *secret, size_t len);

#endif // FAKE_CARD_H
