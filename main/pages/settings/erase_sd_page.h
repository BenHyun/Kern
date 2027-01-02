/*
 * Erase SD Card: a page of its own that warns, erases everything on the card
 * in the slot and formats it.
 */

#ifndef ERASE_SD_PAGE_H
#define ERASE_SD_PAGE_H

#include <lvgl.h>

void erase_sd_page_create(lv_obj_t *parent, void (*return_cb)(void));

/* Stops an erase that is under way. */
void erase_sd_page_destroy(void);

#endif // ERASE_SD_PAGE_H
