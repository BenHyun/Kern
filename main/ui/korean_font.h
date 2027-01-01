/*
 * Korean letters for names and texts that Kern did not write, such as the
 * files of a USB stick. Kern's own fonts have none.
 */
#ifndef KOREAN_FONT_H
#define KOREAN_FONT_H

#include <lvgl.h>

/* Gives the labels in obj and below it that hold Korean the letters for it, in
 * their own font otherwise. The letters stay in memory from the first time on.
 * Without memory for them, the labels keep showing boxes. */
void korean_font_apply(lv_obj_t *obj);

#endif // KOREAN_FONT_H
