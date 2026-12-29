/*
 * Kern and Goldfish on one board (CONFIG_KERN_DUAL_BOOT, sdkconfig.dual).
 *
 * Goldfish has the third app slot to itself. Kern always starts first and hands
 * over by naming that slot for the next start. Goldfish never confirms that it
 * started, so the bootloader's rollback goes back to Kern at the start after:
 * when the power was off, and also when Goldfish crashed.
 */

#ifndef DUAL_BOOT_H
#define DUAL_BOOT_H

#include <esp_err.h>
#include <stdbool.h>

/* Whether this build shares the board and there is an app in Goldfish's slot.
 */
bool dual_boot_available(void);

/* Check Goldfish's image, signature included. Reads all of it, which takes
 * about a second: call it from a worker task. */
esp_err_t dual_boot_check_goldfish(void);

/* Restart into Goldfish. Leaves the calculator cover's code to it, in registers
 * that keep it until the power goes. Only returns if that failed. */
esp_err_t dual_boot_start_goldfish(void);

#endif // DUAL_BOOT_H
