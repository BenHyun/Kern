// Plate Scan Page - Read a mnemonic off a metal seed plate with the camera

#ifndef PLATE_SCAN_H
#define PLATE_SCAN_H

#include "../shared/mnemonic_editor.h"
#include <lvgl.h>
#include <stdbool.h>

// Camera, then a review of every row against the photo, then the mnemonic
// editor, which is given return_cb and success_cb. A blank plate has no squares
// but guide dots, and room for 12 words: 24 are read off two.
void plate_scan_page_create(lv_obj_t *parent, bool blank,
                            void (*return_cb)(void), void (*success_cb)(void));
void plate_scan_page_create_for_selection(lv_obj_t *parent, bool blank,
                                          void (*return_cb)(void),
                                          mnemonic_editor_select_cb_t select_cb,
                                          const char *action_label);
void plate_scan_page_show(void);
void plate_scan_page_hide(void);
void plate_scan_page_destroy(void);

#endif // PLATE_SCAN_H
