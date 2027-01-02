// Calculator cover settings: set, change and remove its code

#ifndef COVER_SETTINGS_H
#define COVER_SETTINGS_H

#include <lvgl.h>

void cover_settings_page_create(lv_obj_t *parent, void (*return_cb)(void));
void cover_settings_page_destroy(void);

#endif // COVER_SETTINGS_H
