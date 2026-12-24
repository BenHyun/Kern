#ifndef DICE_CAMERA_H
#define DICE_CAMERA_H

#include <lvgl.h>

void dice_camera_page_create(lv_obj_t *parent, void (*return_cb)(void));
void dice_camera_page_destroy(void);
char *dice_camera_get_completed_mnemonic(void);

#endif
