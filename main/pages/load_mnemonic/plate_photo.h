// Plate Photo - What was read off a blank plate, drawn on its photo
//
// Two views. The plate straightened out of the photo, with a ring around every
// dot that was read: a tap on a place adds or removes one. And the photo as it
// was taken, on which the user shows where the plate is.

#ifndef PLATE_PHOTO_H
#define PLATE_PHOTO_H

#include "../../ui/word_grid.h"
#include "../../utils/seed_plate.h"
#include "../shared/photo_capture.h"
#include <lvgl.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
  const photo_t *photo;
  const seed_plate_t *plate;
  word_grid_row_t *rows; // The plate's 12, changed as the user taps
  size_t first;          // Words before the plate's first one
  bool unread;           // No dots yet: the user has to place the grid
  // A row was changed. May be NULL.
  void (*changed_cb)(size_t row);
  // The user is done, or goes back. The caller closes the page.
  void (*done_cb)(void);
  void (*leave_cb)(void);
  // The user has placed the corners, as seed_plate_read_blank_at() takes them.
  void (*read_cb)(const float corners[4][2]);
} plate_photo_t;

// On top of `parent`. What `page` points to must outlive the page. Returns
// false without memory.
bool plate_photo_open(lv_obj_t *parent, const plate_photo_t *page);
// Wipes the picture. Safe at any time.
void plate_photo_close(void);

#endif // PLATE_PHOTO_H
