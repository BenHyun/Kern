/*
 * Mnemonic Plate Backup Page
 * Shows the mnemonic as the dots to mark on a metal seed plate
 */

#ifndef MNEMONIC_PLATE_H
#define MNEMONIC_PLATE_H

#include <lvgl.h>

void mnemonic_plate_page_create(lv_obj_t *parent, void (*return_cb)(void));
// The same page for a plate without squares or labels, with guide dots instead.
void mnemonic_blank_plate_page_create(lv_obj_t *parent,
                                      void (*return_cb)(void));
void mnemonic_plate_page_show(void);
void mnemonic_plate_page_hide(void);
void mnemonic_plate_page_destroy(void);

#endif // MNEMONIC_PLATE_H
