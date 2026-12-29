// Photo Guide - What to put in front of the camera, shown before it starts

#include "photo_guide.h"
#include "../../ui/input_helpers.h"
#include "../../ui/theme_widgets.h"
#include "deflate_codec.h"
#include "photo_capture.h"
#include "plate_template.h"
#include <esp_heap_caps.h>
#include <stdlib.h>
#include <string.h>

// Pictures made by tools/guide_photos: 256 RGB565 colors, then one byte a
// pixel, as a zlib stream.
#define PICTURE_SIZE 448
#define COLORS 256
#define PICTURE_BYTES (COLORS * 2 + PICTURE_SIZE * PICTURE_SIZE)
#define MAX_LINES 4

#define EMBEDDED(name)                                                         \
  extern const uint8_t name##_start[] __asm__("_binary_" #name "_z_start");    \
  extern const uint8_t name##_end[] __asm__("_binary_" #name "_z_end")
EMBEDDED(guide_dice);
EMBEDDED(guide_metal_plate);
EMBEDDED(guide_blank_plate);

static const struct {
  const char *title;
  const uint8_t *start, *end;
  const char *lines[MAX_LINES];
} guides[] = {
    [PHOTO_GUIDE_DICE] =
        {"Scan Dice",
         guide_dice_start,
         guide_dice_end,
         {"Roll 50 dice onto a plain surface. White with dark dots is best.",
          "Spread them out in one layer. They may touch, but not overlap.",
          "Hold Kern flat above them, with every die in view.",
          "24 words need two rolls: scan, roll all again, scan."}},
    [PHOTO_GUIDE_METAL_PLATE] =
        {"Metal Plate",
         guide_metal_plate_start,
         guide_metal_plate_end,
         {"For a plate with squares: one row a word, columns 2048 to 1 or 1 to "
          "2048.",
          "Marks must be clearly larger than dots the plate came with.",
          "Get every square in view, in even light.",
          "No squares, only dots? Go back and choose From Blank Plate."}},
    [PHOTO_GUIDE_BLANK_PLATE] =
        {"Blank Plate",
         guide_blank_plate_start,
         guide_blank_plate_end,
         {"For a plate without squares, marked as Back Up > Blank Plate shows.",
          "Get all 25 guide dots along two edges (orange) in view.",
          "24 words are on two plates, read one after the other.",
          "Squares on the plate? Go back and choose From Metal Plate."}},
};

typedef struct {
  photo_t photo;
  lv_image_dsc_t dsc;
} picture_t;

static struct {
  void (*next_cb)(void);
  void (*leave_cb)(void);
} s;

static bool load_picture(photo_guide_t guide, uint32_t size, photo_t *shown) {
  size_t length = 0;
  uint8_t *data = deflate_decompress_zlib_alloc(
      guides[guide].start, (size_t)(guides[guide].end - guides[guide].start),
      &length, PICTURE_BYTES);
  photo_t full = {.size = PICTURE_SIZE,
                  .bytes = (size_t)PICTURE_SIZE * PICTURE_SIZE * 2};
  bool ok = false;
  if (data && length == PICTURE_BYTES)
    full.pixels = heap_caps_malloc(full.bytes, MALLOC_CAP_SPIRAM);
  if (full.pixels) {
    uint16_t colors[COLORS];
    memcpy(colors, data, sizeof(colors));
    uint16_t *to = (uint16_t *)full.pixels;
    for (size_t i = 0; i < (size_t)PICTURE_SIZE * PICTURE_SIZE; i++)
      to[i] = colors[data[sizeof(colors) + i]];
    ok = photo_shrink(&full, size, shown);
  }
  heap_caps_free(full.pixels);
  free(data);
  return ok;
}

static void picture_deleted_cb(lv_event_t *e) {
  picture_t *picture = lv_event_get_user_data(e);
  lv_image_set_src(lv_event_get_target(e), NULL);
  photo_free(&picture->photo);
  free(picture);
}

// Without memory for the picture, the lines still say what is needed.
static void add_picture(lv_obj_t *parent, photo_guide_t guide, int32_t x,
                        int32_t y, int32_t size) {
  picture_t *picture = calloc(1, sizeof(*picture));
  if (!picture || !load_picture(guide, (uint32_t)size, &picture->photo)) {
    free(picture);
    return;
  }
  picture->dsc = photo_image(&picture->photo);
  lv_obj_t *image = lv_image_create(parent);
  lv_image_set_src(image, &picture->dsc);
  lv_obj_set_pos(image, x, y);
  lv_obj_add_event_cb(image, picture_deleted_cb, LV_EVENT_DELETE, picture);
}

static void next_cb(lv_event_t *e) {
  (void)e;
  s.next_cb();
}

static void template_cb(lv_event_t *e) {
  plate_template_show(lv_event_get_user_data(e));
}

static void leave_cb(lv_event_t *e) {
  (void)e;
  s.leave_cb();
}

void photo_guide_show(lv_obj_t *screen, photo_guide_t guide,
                      void (*on_next)(void), void (*on_leave)(void)) {
  s.next_cb = on_next;
  s.leave_cb = on_leave;
  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_default_padding();
  int32_t top = theme_corner_button_height() + 2 * theme_small_padding();

  lv_obj_t *page = lv_obj_create(screen);
  lv_obj_set_size(page, w, h);
  theme_apply_transparent_container(page);
  lv_obj_set_style_pad_all(page, 0, 0);
  lv_obj_clear_flag(page, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(page, next_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *hint = theme_create_label(page, "Tap to continue", false);
  lv_obj_set_style_text_color(hint, highlight_color(), 0);
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -pad);
  int32_t line = lv_font_get_line_height(theme_font_small());
  int32_t bottom = h - 2 * pad - line;

  // Beside the lines on a wide screen, above them on the others, where they get
  // the height they need and the picture takes the rest.
  bool wide = w > h;
  int32_t text_x = pad, text_w = w - 2 * pad;
  if (wide)
    text_w = w / 2 - 2 * pad;
  lv_obj_t *column = theme_create_flex_column(page);
  lv_obj_clear_flag(column, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(column, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_width(column, text_w);
  lv_obj_set_style_pad_row(column, wide ? line : line / 2, 0);
  for (size_t i = 0; i < MAX_LINES; i++) {
    lv_obj_t *label = theme_create_label(column, guides[guide].lines[i], false);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  }
  if (guide == PHOTO_GUIDE_BLANK_PLATE) {
    lv_obj_t *button = theme_create_button(column, PLATE_TEMPLATE_BUTTON, true);
    lv_obj_set_size(button, LV_PCT(100),
                    LV_MIN(theme_button_height(), theme_screen_height() / 10));
    lv_obj_set_style_text_font(lv_obj_get_child(button, 0), theme_font_small(),
                               0);
    lv_obj_add_event_cb(button, template_cb, LV_EVENT_CLICKED, screen);
  }
  lv_obj_update_layout(column);
  int32_t text_h = lv_obj_get_height(column);

  int32_t size = wide ? w / 2 - pad : w - 2 * pad;
  int32_t room = bottom - top - (wide ? 0 : text_h + pad);
  size = LV_MIN(LV_MIN(size, room), PICTURE_SIZE);
  if (wide) {
    int32_t x = (w / 2 - size) / 2;
    text_x = w / 2 + pad / 2;
    add_picture(page, guide, x, top + (bottom - top - size) / 2, size);
    lv_obj_set_pos(column, text_x, top + (bottom - top - text_h) / 2);
  } else {
    int32_t y = top + (room - size) / 2;
    if (size > 0)
      add_picture(page, guide, (w - size) / 2, y, size);
    lv_obj_set_pos(column, text_x, y + size + pad);
  }

  theme_create_page_title(page, guides[guide].title);
  ui_create_back_button(page, leave_cb);
}
