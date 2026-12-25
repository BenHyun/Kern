/* Drives a page as a user does: touches, waits, and finds things by the text
 * they show. For one test program each. */
#ifndef DRIVE_H
#define DRIVE_H

#include "core/crypto_init.h"
#include "esp_lvgl_port.h"
#include "ui/theme.h"
#include "ui/theme_widgets.h"
#include <assert.h>
#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Define it to keep pictures of the pages. */
#ifndef SHOT
#define SHOT(name)
#endif

static lv_point_t touch_point;
static bool touching;

static void flush(lv_display_t *display, const lv_area_t *area,
                  uint8_t *pixels) {
  (void)area;
  (void)pixels;
  lv_display_flush_ready(display);
}

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data) {
  (void)indev;
  data->point = touch_point;
  data->state = touching ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/* The camera and the worker are real threads, so real time passes too. */
static void run_timers(uint32_t ms) {
  for (uint32_t elapsed = 0; elapsed < ms; elapsed += 5) {
    lv_tick_inc(5);
    lv_timer_handler();
    usleep(1000);
  }
}

static void tap(int32_t x, int32_t y) {
  touch_point = (lv_point_t){x, y};
  touching = true;
  run_timers(80);
  touching = false;
  run_timers(80);
}

static lv_obj_t *find(lv_obj_t *root, const lv_obj_class_t *class,
                      const char *text) {
  if (lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN))
    return NULL;
  if (lv_obj_check_type(root, class) &&
      (!text || !strcmp(lv_label_get_text(root), text)))
    return root;
  /* Last first: dialogs are on top. */
  for (int32_t i = (int32_t)lv_obj_get_child_count(root) - 1; i >= 0; i--) {
    lv_obj_t *found = find(lv_obj_get_child(root, i), class, text);
    if (found)
      return found;
  }
  return NULL;
}

static lv_obj_t *label(const char *text) {
  return find(lv_screen_active(), &lv_label_class, text);
}

static void wait_for(const char *text) {
  for (int i = 0; i < 1000 && !label(text); i++)
    run_timers(10);
  assert(label(text));
  run_timers(50);
}

static void click(const char *text) {
  lv_obj_t *target = label(text);
  assert(target);
  lv_obj_send_event(lv_obj_get_parent(target), LV_EVENT_CLICKED, NULL);
  run_timers(50);
}

/* What to put in front of the camera is shown first. A tap on its picture, or
   on nothing in particular, goes on to the camera. */
static void pass_guide(const char *title) {
  wait_for(title);
  assert(label("Tap to continue"));
  assert(find(lv_screen_active(), &lv_image_class, NULL));
  tap(theme_screen_width() / 2, theme_screen_height() / 2);
  assert(!label("Tap to continue"));
  assert(label(title));
}

static lv_obj_t *keypad(void) {
  return find(lv_screen_active(), &lv_buttonmatrix_class, NULL);
}

static void press(uint32_t key) {
  assert(!lv_buttonmatrix_has_button_ctrl(keypad(), key,
                                          LV_BUTTONMATRIX_CTRL_DISABLED));
  lv_buttonmatrix_set_selected_button(keypad(), key);
  lv_obj_send_event(keypad(), LV_EVENT_VALUE_CHANGED, NULL);
  run_timers(50);
}

static bool enabled(uint32_t key) {
  return !lv_buttonmatrix_has_button_ctrl(keypad(), key,
                                          LV_BUTTONMATRIX_CTRL_DISABLED);
}

static void drive_init(int width, int height) {
  assert(crypto_init());
  lv_init();
  lv_display_t *display = lv_display_create(width, height);
  assert(display);
  size_t frame_size = (size_t)width * (size_t)height * 2;
  void *frame = malloc(frame_size);
  assert(frame);
  lv_display_set_buffers(display, frame, NULL, frame_size,
                         LV_DISPLAY_RENDER_MODE_DIRECT);
  lv_display_set_flush_cb(display, flush);
  lv_indev_t *indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, read_touch);
  assert(lvgl_port_lock(0));
  theme_init();
  theme_apply_screen(lv_screen_active());
}

#endif /* DRIVE_H */
