/*
 * The part of a pretend blank card that takes new programs, with SCP02 or
 * SCP03. It keeps what it is given to compare it, and does
 * not run it.
 */
#ifndef FAKE_MANAGER_H
#define FAKE_MANAGER_H

#include "smartcard/card_keys.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint8_t scp;       // 2 or 3
  card_keys_t keys;  // The usual ones at first
  bool left_over;    // Has the package, but no applet
  size_t room;       // For the load file
  int authenticated; // How many times keys were tried
  int refused;       // and were wrong
  uint8_t code[32768];
  size_t code_len;
  uint8_t applet[16];
  size_t applet_len;
} fake_manager_t;

extern fake_manager_t fake_manager;

void fake_manager_new(void);
void fake_manager_power_on(void);

size_t fake_manager_command(const uint8_t *command, size_t len,
                            uint8_t *response);

#endif // FAKE_MANAGER_H
