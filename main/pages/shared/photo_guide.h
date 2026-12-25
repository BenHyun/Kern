// Photo Guide - What to put in front of the camera, shown before it starts

#ifndef PHOTO_GUIDE_H
#define PHOTO_GUIDE_H

#include <lvgl.h>

typedef enum {
  PHOTO_GUIDE_DICE,
  PHOTO_GUIDE_METAL_PLATE,
  PHOTO_GUIDE_BLANK_PLATE,
} photo_guide_t;

/**
 * @brief Fill `screen` with a picture, a few lines on what is needed and a back
 * button.
 *
 * @param next_cb Called when anything but the back button is tapped. It may
 * remove what is in `screen`, which also frees the picture.
 */
void photo_guide_show(lv_obj_t *screen, photo_guide_t guide,
                      void (*next_cb)(void), void (*leave_cb)(void));

#endif // PHOTO_GUIDE_H
