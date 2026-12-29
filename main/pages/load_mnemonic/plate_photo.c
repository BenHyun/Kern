// Plate Photo - What was read off a blank plate, drawn on its photo

#include "plate_photo.h"
#include "../../ui/input_helpers.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/secure_mem.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define BITS SEED_PLATE_BITS
// Steps of the grid across the straightened plate: 12 squares, the guide dots
// before them, and half a step around
#define SPAN 14
#define FIRST (-2.0f) // The column at the left edge
#define DOUBT_COLOR lv_color_hex(0xFF9800)

enum { CORNERS = 4 };

static struct {
  plate_photo_t page;
  bool placing; // The grid is being placed
  lv_obj_t *screen;
  lv_obj_t *picture;
  lv_obj_t *hint;
  lv_obj_t *word;
  lv_obj_t *main_label;
  lv_obj_t *move_button;
  int32_t side; // Of the picture, on the screen
  uint8_t *pixels;
  size_t bytes;
  lv_image_dsc_t dsc;
  float corners[CORNERS][2]; // In pixels of the photo
  int held;                  // Corner under the finger, or -1
  lv_point_t last;
} s;

// --- Pictures ------------------------------------------------------------

static void draw_pixels(void) {
  const photo_t *photo = s.page.photo;
  const uint16_t *from = (const uint16_t *)photo->pixels;
  uint16_t *to = (uint16_t *)s.pixels;
  int32_t n = (int32_t)photo->size;
  float step = (float)SPAN / (float)s.side;
  for (int32_t y = 0; y < s.side; y++) {
    for (int32_t x = 0; x < s.side; x++) {
      int32_t ix = x * n / s.side, iy = y * n / s.side;
      if (!s.placing) {
        float px, py;
        seed_plate_position(s.page.plate, ((float)x + 0.5f) * step + FIRST,
                            ((float)y + 0.5f) * step + FIRST, &px, &py);
        bool in = px >= 0 && py >= 0 && px < (float)n && py < (float)n;
        ix = in ? (int32_t)px : -1;
        iy = in ? (int32_t)py : -1;
      }
      *to++ = ix < 0 ? 0 : from[iy * n + ix];
    }
  }
  lv_obj_invalidate(s.picture);
}

static void draw_ring(lv_layer_t *layer, int32_t x, int32_t y, int32_t size,
                      int32_t width, lv_color_t color) {
  lv_draw_rect_dsc_t ring;
  lv_draw_rect_dsc_init(&ring);
  ring.radius = LV_RADIUS_CIRCLE;
  ring.bg_opa = LV_OPA_TRANSP;
  ring.border_width = width;
  ring.border_color = color;
  lv_area_t area = {x - size / 2, y - size / 2, x - size / 2 + size - 1,
                    y - size / 2 + size - 1};
  lv_draw_rect(layer, &ring, &area);
}

static void draw_line(lv_layer_t *layer, const lv_area_t *area, int a, int b,
                      int32_t width, lv_color_t color) {
  float scale = (float)s.side / (float)s.page.photo->size;
  lv_draw_line_dsc_t line;
  lv_draw_line_dsc_init(&line);
  line.width = width;
  line.color = color;
  line.p1.x = (lv_value_precise_t)((float)area->x1 + s.corners[a][0] * scale);
  line.p1.y = (lv_value_precise_t)((float)area->y1 + s.corners[a][1] * scale);
  line.p2.x = (lv_value_precise_t)((float)area->x1 + s.corners[b][0] * scale);
  line.p2.y = (lv_value_precise_t)((float)area->y1 + s.corners[b][1] * scale);
  lv_draw_line(layer, &line);
}

static void draw_corners(lv_layer_t *layer, const lv_area_t *area) {
  float scale = (float)s.side / (float)s.page.photo->size;
  // Along the guide dots, and the two sides without
  draw_line(layer, area, 1, 2, 1, secondary_color());
  draw_line(layer, area, 2, 3, 1, secondary_color());
  draw_line(layer, area, 0, 1, 2, highlight_color());
  draw_line(layer, area, 0, 3, 2, highlight_color());
  for (int i = 0; i < CORNERS; i++)
    draw_ring(layer, area->x1 + (int32_t)(s.corners[i][0] * scale),
              area->y1 + (int32_t)(s.corners[i][1] * scale), s.side / 14, 3,
              i == s.held ? good_color() : highlight_color());
}

static void draw_marks(lv_layer_t *layer, const lv_area_t *area) {
  int32_t size = s.side * 7 / (10 * SPAN);
  for (int r = -1; r < BITS; r++) {
    for (int c = -1; c < BITS; c++) {
      int32_t x = area->x1 + (2 * (c + 2)) * s.side / (2 * SPAN);
      int32_t y = area->y1 + (2 * (r + 2)) * s.side / (2 * SPAN);
      if (r < 0 || c < 0) {
        if (seed_plate_guide_missing(s.page.plate, c, r))
          draw_ring(layer, x, y, size, 2, error_color());
        else
          draw_ring(layer, x, y, size, 1, highlight_color());
        continue;
      }
      uint16_t bit = (uint16_t)(1u << (BITS - 1 - c));
      bool on = s.page.rows[r].number & bit, doubt = s.page.rows[r].doubt & bit;
      if (on)
        draw_ring(layer, x, y, size, 3, doubt ? DOUBT_COLOR : good_color());
      else if (doubt)
        draw_ring(layer, x, y, size * 2 / 3, 2, DOUBT_COLOR);
    }
  }
}

static void draw_cb(lv_event_t *e) {
  lv_area_t area;
  lv_obj_get_coords(s.picture, &area);
  if (s.placing)
    draw_corners(lv_event_get_layer(e), &area);
  else
    draw_marks(lv_event_get_layer(e), &area);
}

// --- Touch ---------------------------------------------------------------

static bool touched(lv_point_t *point) {
  lv_indev_t *indev = lv_indev_active();
  lv_area_t area;
  if (!indev)
    return false;
  lv_indev_get_point(indev, point);
  lv_obj_get_coords(s.picture, &area);
  point->x -= area.x1;
  point->y -= area.y1;
  return true;
}

static void toggle(lv_point_t point) {
  float step = (float)SPAN / (float)s.side;
  int c = (int)lroundf((float)point.x * step + FIRST);
  int r = (int)lroundf((float)point.y * step + FIRST);
  if (c < 0 || r < 0 || c >= BITS || r >= BITS)
    return;
  word_grid_row_t *row = &s.page.rows[r];
  uint16_t bit = (uint16_t)(1u << (BITS - 1 - c));
  row->number ^= bit;
  row->doubt &= (uint16_t)~bit;
  const char *word = word_grid_word(row->number);
  char text[48];
  snprintf(text, sizeof(text), "%u: %s", (unsigned)(s.page.first + r + 1),
           word ? word : "not a word");
  lv_label_set_text(s.word, text);
  lv_obj_set_style_text_color(s.word, word ? primary_color() : error_color(),
                              0);
  secure_memzero(text, sizeof(text));
  lv_obj_invalidate(s.picture);
  if (s.page.changed_cb)
    s.page.changed_cb(s.page.first + (size_t)r);
}

static void touch_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  lv_point_t point;
  if (!s.placing) {
    if (code == LV_EVENT_CLICKED && touched(&point))
      toggle(point);
    return;
  }
  float scale = (float)s.page.photo->size / (float)s.side;
  if (code == LV_EVENT_PRESSED && touched(&point)) {
    float nearest = INFINITY;
    for (int i = 0; i < CORNERS; i++) {
      float away = hypotf(s.corners[i][0] - (float)point.x * scale,
                          s.corners[i][1] - (float)point.y * scale);
      if (away < nearest) {
        nearest = away;
        s.held = i;
      }
    }
    s.last = point;
  } else if (code == LV_EVENT_PRESSING && s.held >= 0 && touched(&point)) {
    // By as much as the finger moves, wherever it is: it would hide the dot.
    float *corner = s.corners[s.held], end = (float)s.page.photo->size - 1.0f;
    corner[0] += (float)(point.x - s.last.x) * scale;
    corner[1] += (float)(point.y - s.last.y) * scale;
    corner[0] = fminf(fmaxf(corner[0], 0), end);
    corner[1] = fminf(fmaxf(corner[1], 0), end);
    s.last = point;
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    s.held = -1;
  } else {
    return;
  }
  lv_obj_invalidate(s.picture);
}

// --- Page ----------------------------------------------------------------

static void show_view(bool placing) {
  s.placing = placing;
  s.held = -1;
  lv_label_set_text(s.word, "");
  lv_label_set_text(s.main_label, placing ? "Read" : LV_SYMBOL_OK);
  if (placing)
    lv_label_set_text(s.hint, s.page.unread
                                  ? "Not read. Drag the rings to the corners, "
                                    "so that the thick lines follow the guide "
                                    "dots."
                                  : "Drag the rings to the corners, so that "
                                    "the thick lines follow the guide dots.");
  else
    lv_label_set_text(s.hint, "Green: a dot. Orange: not sure. Red: guide dot "
                              "not seen. Tap a place to add or remove a dot.");
  if (placing)
    lv_obj_add_flag(s.move_button, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_clear_flag(s.move_button, LV_OBJ_FLAG_HIDDEN);
  draw_pixels();
}

static void main_cb(lv_event_t *e) {
  (void)e;
  if (s.placing) {
    float corners[CORNERS][2];
    memcpy(corners, s.corners, sizeof(corners));
    s.page.read_cb(corners);
  } else {
    s.page.done_cb();
  }
}

static void move_cb(lv_event_t *e) {
  (void)e;
  show_view(true);
}

static void back_cb(lv_event_t *e) {
  (void)e;
  if (s.placing && !s.page.unread)
    show_view(false);
  else
    s.page.leave_cb();
}

static lv_obj_t *add_label(const lv_font_t *font, int32_t x, int32_t y,
                           int32_t w) {
  lv_obj_t *label = theme_create_label(s.screen, "", false);
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_width(label, w);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(label, x, y);
  return label;
}

static lv_obj_t *add_button(const char *text, bool primary, int32_t x,
                            int32_t y, int32_t w, int32_t h, lv_event_cb_t cb) {
  lv_obj_t *button = lv_btn_create(s.screen);
  theme_apply_touch_button(button, primary);
  lv_obj_set_size(button, w, h);
  lv_obj_set_pos(button, x, y);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *label = lv_label_create(button);
  lv_label_set_text(label, text);
  theme_apply_button_label(label, false);
  lv_obj_set_style_text_font(label, theme_font_small(), 0);
  lv_obj_center(label);
  return button;
}

static void place_corners(void) {
  static const float at[CORNERS][2] = {
      {-1, -1}, {BITS - 1, -1}, {BITS - 1, BITS - 1}, {-1, BITS - 1}};
  float n = (float)s.page.photo->size;
  for (int i = 0; i < CORNERS; i++) {
    float *corner = s.corners[i];
    if (s.page.plate->blank) { // Read, or guessed
      seed_plate_position(s.page.plate, at[i][0], at[i][1], &corner[0],
                          &corner[1]);
      // Not a number, or far out, if the guess makes no sense
      if (corner[0] > -n && corner[0] < 2 * n && corner[1] > -n &&
          corner[1] < 2 * n) {
        corner[0] = fminf(fmaxf(corner[0], 0), n - 1);
        corner[1] = fminf(fmaxf(corner[1], 0), n - 1);
        continue;
      }
    }
    corner[0] = n * (at[i][0] < 0 ? 0.15f : 0.85f);
    corner[1] = n * (at[i][1] < 0 ? 0.15f : 0.85f);
  }
}

bool plate_photo_open(lv_obj_t *parent, const plate_photo_t *page) {
  plate_photo_close();
  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  int32_t small = lv_font_get_line_height(theme_font_small());
  int32_t medium = lv_font_get_line_height(theme_font_medium());
  int32_t button_h = LV_MIN(theme_button_height(), h / 8);
  bool wide = w > h;
  int32_t lines = 3 * small; // Of the hint, below the picture
  // Beside the texts if there is room, else above them. Rows of an even number
  // of pixels, for the alignment of the picture.
  s.side =
      wide ? h - 2 * pad
           : LV_MIN(w - 2 * pad, h - top - lines - medium - button_h - 4 * pad);
  s.side &= ~1;
  s.bytes = (size_t)s.side * (size_t)s.side * 2;
  s.pixels = heap_caps_malloc(s.bytes, MALLOC_CAP_SPIRAM);
  if (!s.pixels) {
    s.bytes = 0;
    return false;
  }
  s.page = *page;
  s.dsc = (lv_image_dsc_t){
      .header = {.magic = LV_IMAGE_HEADER_MAGIC,
                 .cf = LV_COLOR_FORMAT_RGB565,
                 .w = (uint32_t)s.side,
                 .h = (uint32_t)s.side,
                 .stride = (uint32_t)s.side * 2},
      .data_size = (uint32_t)s.bytes,
      .data = s.pixels,
  };
  place_corners();

  s.screen = theme_create_page_container(parent);
  lv_obj_clear_flag(s.screen, LV_OBJ_FLAG_SCROLLABLE);
  int32_t text_x = pad, text_w = wide ? w - s.side - 3 * pad : w - 2 * pad;
  int32_t text_y = wide ? top + pad : top + s.side + pad;
  s.picture = lv_image_create(s.screen);
  lv_image_set_src(s.picture, &s.dsc);
  lv_obj_set_pos(s.picture, wide ? w - s.side - pad : (w - s.side) / 2,
                 wide ? pad : top);
  lv_obj_add_flag(s.picture, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s.picture,
                    LV_OBJ_FLAG_SCROLL_CHAIN | LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_event_cb(s.picture, touch_cb, LV_EVENT_ALL, NULL);
  lv_obj_add_event_cb(s.picture, draw_cb, LV_EVENT_DRAW_POST, NULL);

  int32_t button_y = h - button_h - pad;
  s.hint = add_label(theme_font_small(), text_x, text_y, text_w);
  s.word =
      add_label(theme_font_medium(), text_x, button_y - medium - pad, text_w);
  int32_t half = (text_w - pad) / 2;
  s.move_button =
      add_button("Move grid", false, text_x, button_y, half, button_h, move_cb);
  s.main_label = lv_obj_get_child(add_button("", true, text_x + half + pad,
                                             button_y, half, button_h, main_cb),
                                  0);
  ui_create_back_button(s.screen, back_cb);
  show_view(page->unread);
  return true;
}

void plate_photo_close(void) {
  ui_delete_obj(&s.screen);
  SECURE_FREE_BUFFER(s.pixels, s.bytes);
  secure_memzero(&s, sizeof(s));
}
