/*
 * Smart Card Page
 *
 * Saves a mnemonic to, loads it from and erases it on a smart card with the
 * SeedKeeper applet, in a reader on the USB port.
 *
 * What is needed -> reader and card -> PIN -> what is on the card.
 */

#ifndef SMARTCARD_PAGE_H
#define SMARTCARD_PAGE_H

#include <lvgl.h>
#include <stdbool.h>

/* Takes the mnemonic, and removes the page if it returns true. Otherwise it
 * calls retry_cb once it is done with telling why. */
typedef bool (*smartcard_select_cb_t)(const char *mnemonic,
                                      void (*retry_cb)(void));

/* Saves the loaded mnemonic. */
void smartcard_page_create_for_backup(lv_obj_t *parent,
                                      void (*return_cb)(void));

/* success_cb is called once the key is loaded. */
void smartcard_page_create_for_loading(lv_obj_t *parent,
                                       void (*return_cb)(void),
                                       void (*success_cb)(void));

/* Hands the mnemonic to select_cb instead of loading it. */
void smartcard_page_create_for_selection(lv_obj_t *parent,
                                         void (*return_cb)(void),
                                         smartcard_select_cb_t select_cb);

void smartcard_page_show(void);
void smartcard_page_hide(void);
void smartcard_page_destroy(void);

#endif // SMARTCARD_PAGE_H
