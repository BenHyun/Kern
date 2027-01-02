/*
 * USB Stick Page
 *
 * Opens an Excel or text file, or an encrypted backup, on a memory stick and
 * loads the mnemonic in it. The stick may be locked with BitLocker; such a one
 * is never written to. Saves the loaded mnemonic, encrypted, on a plain stick.
 *
 * All that is read stays in RAM, and is wiped when the page closes, when the
 * session locks and when the stick is pulled out.
 */

#ifndef USB_STICK_PAGE_H
#define USB_STICK_PAGE_H

#include <lvgl.h>
#include <stdbool.h>

/* Takes the mnemonic, and removes the page if it returns true. Otherwise it
 * calls retry_cb once it is done with telling why. */
typedef bool (*usb_stick_select_cb_t)(const char *mnemonic,
                                      void (*retry_cb)(void));

/* Saves the loaded mnemonic. */
void usb_stick_page_create_for_backup(lv_obj_t *parent,
                                      void (*return_cb)(void));

/* success_cb is called once the key is loaded. */
void usb_stick_page_create_for_loading(lv_obj_t *parent,
                                       void (*return_cb)(void),
                                       void (*success_cb)(void));

/* Hands the mnemonic to select_cb instead of loading it. */
void usb_stick_page_create_for_selection(lv_obj_t *parent,
                                         void (*return_cb)(void),
                                         usb_stick_select_cb_t select_cb);

void usb_stick_page_show(void);
void usb_stick_page_hide(void);
void usb_stick_page_destroy(void);

#endif // USB_STICK_PAGE_H
