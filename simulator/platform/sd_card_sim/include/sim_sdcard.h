#pragma once

/**
 * Override the SD card root directory at runtime.
 * Must be called before sd_card_init().
 * dir should be the simulated card root (e.g. "<data-dir>/sdcard"); subdirs
 * kern/mnemonics and kern/descriptors are created under it.
 */
void sim_sdcard_set_data_dir(const char *dir);

/**
 * What the next sd_card_erase_all() runs into: the erase command works, or it
 * doesn't and the card is overwritten, or writing fails, or there is no card.
 */
typedef enum {
    SIM_SDCARD_ERASES,
    SIM_SDCARD_OVERWRITES,
    SIM_SDCARD_FAILS,
    SIM_SDCARD_ABSENT,
} sim_sdcard_erase_t;
void sim_sdcard_set_erase(sim_sdcard_erase_t how);
