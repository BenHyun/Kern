/*
 * A pretend smart card reader on the USB port, with fake_card.c in it.
 */
#ifndef CCID_SIM_H
#define CCID_SIM_H

#include <stdbool.h>

typedef enum {
  CCID_SIM_COMMANDS, // Takes whole commands
  CCID_SIM_T1,       // Carries the blocks of a T=1 card
  CCID_SIM_T0,       // Carries the bytes of a T=0 card
} ccid_sim_kind_t;

typedef struct {
  bool absent; // No reader
  bool other;  // Another USB device instead
  bool empty;  // No card in it
  ccid_sim_kind_t kind;
  bool slow;        // The T=1 card does not agree to a higher speed
  int damage_every; // Garbles every n-th answer block of a T=1 card
  int unplug_after; // Commands until the reader is pulled out
} ccid_sim_t;

/* May be changed at any time. The first is there from the start. */
extern ccid_sim_t ccid_sim;

#endif // CCID_SIM_H
