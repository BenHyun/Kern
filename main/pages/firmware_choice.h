/*
 * Firmware Choice Page
 *
 * On a board shared with Goldfish: which of the two to use, asked once the
 * device is unlocked and before any key is loaded.
 */

#ifndef FIRMWARE_CHOICE_H
#define FIRMWARE_CHOICE_H

/* Calls kern_cb when Kern is chosen, or at once if there is nothing to choose.
 * Choosing Goldfish restarts the device. */
void firmware_choice_gate(void (*kern_cb)(void));

#endif // FIRMWARE_CHOICE_H
