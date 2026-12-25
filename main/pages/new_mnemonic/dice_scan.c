// Dice Scan Page - Read loose dice from one camera shot, then review them

#include "dice_scan.h"
#include "../../ui/dialog.h"
#include "../../ui/input_helpers.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/dice_detect.h"
#include "../../utils/secure_mem.h"
#include "../../utils/session_cleanup.h"
#include "../../utils/worker_task.h"
#include "../shared/photo_capture.h"
#include "../shared/photo_guide.h"
#include "video.h"
#include <bsp/esp-bsp.h>
#include <stdio.h>
#include <string.h>

#define UI_TIMER_MS 30
#define DETECT_STACK_BYTES 8192
// Edge of a die the user adds before any was found, as a share of the photo
#define DEFAULT_DIE_DIVISOR 16
// Photo shown around the selected die, and around the one being compared
#define MAGNIFIED_EDGES 1.8f
#define COMPARED_EDGES 2.4f

// Buttons of the review keypad
enum {
  KEY_SIX = 5,
  KEY_REMOVE = 6,
  KEY_MARKS = 7,
  KEY_ACCEPT = 8,
};
static const char *const review_map[] = {"1",
                                         "2",
                                         "3",
                                         "\n",
                                         "4",
                                         "5",
                                         "6",
                                         "\n",
                                         LV_SYMBOL_TRASH,
                                         LV_SYMBOL_EYE_OPEN,
                                         LV_SYMBOL_OK,
                                         ""};

// Buttons of the keypad that goes through the dice one by one
enum { KEY_PREVIOUS = 6, KEY_DISCARD = 7, KEY_NEXT = 8 };
static const char *const compare_map[] = {"1",
                                          "2",
                                          "3",
                                          "\n",
                                          "4",
                                          "5",
                                          "6",
                                          "\n",
                                          LV_SYMBOL_LEFT,
                                          LV_SYMBOL_TRASH,
                                          LV_SYMBOL_RIGHT,
                                          ""};

// Everything here reveals the seed, and is wiped on destroy.
static struct {
  lv_obj_t *screen;
  lv_obj_t *progress;
  lv_timer_t *timer;
  void (*return_callback)(void);

  bool reading; // The worker is running
  bool reviewing;
  volatile bool detect_done;
  volatile bool detect_ok;

  photo_t photo;
  lv_image_dsc_t photo_dsc;
  photo_t shown; // The photo at the size it is reviewed at
  lv_image_dsc_t shown_dsc;

  dice_detect_result_t dice;
  int selected;
  bool marks_hidden;
  bool accepted;

  lv_obj_t *title;
  lv_obj_t *photo_img;
  lv_obj_t *magnifier;
  lv_obj_t *magnified_img;
  lv_obj_t *compare_button;
  lv_obj_t *hint;
  lv_obj_t *keypad;

  // Going through the dice one by one, on top of the review
  struct {
    lv_obj_t *screen;
    lv_obj_t *title;
    lv_obj_t *lens;
    lv_obj_t *img;
    lv_obj_t *value;
    lv_obj_t *keypad;
    size_t index;
  } compare;
} s;

static void show_camera(void);

// --- Detection -----------------------------------------------------------

static void detect_worker(void) {
  uint8_t *gray = photo_to_gray(&s.photo);
  if (!gray)
    return;
  s.detect_ok =
      dice_detect(gray, (int)s.photo.size, (int)s.photo.size, &s.dice);
  SECURE_FREE_BUFFER(gray, (size_t)s.photo.size * s.photo.size);
}

// --- Review --------------------------------------------------------------

static size_t open_questions(void) {
  size_t n = 0;
  for (size_t i = 0; i < s.dice.count; i++)
    if (s.dice.dice[i].value == 0)
      n++;
  return n;
}

static void set_key(lv_obj_t *keypad, uint32_t id, lv_btnmatrix_ctrl_t ctrl,
                    bool on) {
  if (on)
    lv_btnmatrix_set_btn_ctrl(keypad, id, ctrl);
  else
    lv_btnmatrix_clear_btn_ctrl(keypad, id, ctrl);
}

static void enable_key(lv_obj_t *keypad, uint32_t id, bool enabled) {
  set_key(keypad, id, LV_BTNMATRIX_CTRL_DISABLED, !enabled);
}

static lv_obj_t *create_lens(lv_obj_t *parent, int32_t x, int32_t y,
                             int32_t size, lv_obj_t **img) {
  lv_obj_t *lens = lv_obj_create(parent);
  theme_apply_transparent_container(lens);
  lv_obj_clear_flag(lens, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_pad_all(lens, 0, 0);
  lv_obj_set_size(lens, size, size);
  lv_obj_set_pos(lens, x, y);
  *img = lv_image_create(lens);
  lv_image_set_src(*img, &s.photo_dsc);
  lv_image_set_pivot(*img, 0, 0);
  lv_obj_clear_flag(*img, LV_OBJ_FLAG_CLICKABLE);
  return lens;
}

static float lens_zoom(lv_obj_t *lens, const dice_detect_die_t *die,
                       float edges) {
  float dx = die->corner[2][0] - die->corner[0][0];
  float dy = die->corner[2][1] - die->corner[0][1];
  float around = (LV_ABS(dx) + LV_ABS(dy)) * 0.7f * edges;
  return around > 1.0f ? (float)lv_obj_get_width(lens) / around : 1.0f;
}

// Shows a die at full camera resolution, with some of its surroundings.
static void aim_lens(lv_obj_t *lens, lv_obj_t *img,
                     const dice_detect_die_t *die, float edges) {
  float middle = (float)lv_obj_get_width(lens) / 2;
  float zoom = lens_zoom(lens, die, edges);
  lv_image_set_scale(img, (uint32_t)(zoom * (float)LV_SCALE_NONE));
  lv_obj_set_pos(img, (int32_t)(middle - die->x * zoom),
                 (int32_t)(middle - die->y * zoom));
}

static void refresh_review(void) {
  size_t doubtful = 0, checked = 0;
  for (size_t i = 0; i < s.dice.count; i++) {
    if (s.dice.dice[i].uncertain)
      doubtful++;
    if (s.dice.dice[i].checked)
      checked++;
  }

  char text[96];
  snprintf(text, sizeof(text), "%u dice", (unsigned)s.dice.count);
  lv_label_set_text(s.title, text);

  const dice_detect_die_t *die =
      s.selected >= 0 ? &s.dice.dice[s.selected] : NULL;
  if (die) {
    snprintf(text, sizeof(text), die->value ? "Reads %u" : "Pick its value",
             (unsigned)die->value);
  } else if (checked) {
    snprintf(text, sizeof(text), "%u of %u checked", (unsigned)checked,
             (unsigned)s.dice.count);
  } else if (doubtful) {
    snprintf(text, sizeof(text), "Check %u in orange", (unsigned)doubtful);
  } else {
    snprintf(text, sizeof(text), "Tap a die to fix it");
  }
  lv_label_set_text(s.hint, text);
  secure_memzero(text, sizeof(text));

  for (uint32_t id = 0; id <= KEY_REMOVE; id++)
    enable_key(s.keypad, id, die != NULL);
  enable_key(s.keypad, KEY_ACCEPT, s.dice.count > 0 && open_questions() == 0);

  if (die) {
    aim_lens(s.magnifier, s.magnified_img, die, MAGNIFIED_EDGES);
    ui_show(s.magnifier);
    ui_hide(s.compare_button);
  } else {
    ui_hide(s.magnifier);
    ui_show(s.compare_button);
    if (s.dice.count == 0)
      lv_obj_add_state(s.compare_button, LV_STATE_DISABLED);
    else
      lv_obj_clear_state(s.compare_button, LV_STATE_DISABLED);
  }
  lv_obj_invalidate(s.photo_img);
}

static void draw_marks(lv_event_t *e) {
  if (s.marks_hidden)
    return;
  lv_layer_t *layer = lv_event_get_layer(e);
  lv_area_t area;
  lv_obj_get_coords(s.photo_img, &area);
  float k = (float)s.shown.size / (float)s.photo.size;
  const lv_font_t *font =
      theme_is_compact_display() ? LV_FONT_DEFAULT : theme_font_small();

  for (size_t i = 0; i < s.dice.count; i++) {
    const dice_detect_die_t *die = &s.dice.dice[i];
    bool selected = (int)i == s.selected;
    lv_color_t color = selected         ? highlight_color()
                       : die->uncertain ? lv_color_hex(0xFF9800)
                                        : lv_color_hex(0x00C853);

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = color;
    line.width = selected ? 4 : 2;
    for (int c = 0; c < 4; c++) {
      const float *p = die->corner[c], *q = die->corner[(c + 1) % 4];
      line.p1.x = area.x1 + (int32_t)(p[0] * k);
      line.p1.y = area.y1 + (int32_t)(p[1] * k);
      line.p2.x = area.x1 + (int32_t)(q[0] * k);
      line.p2.y = area.y1 + (int32_t)(q[1] * k);
      lv_draw_line(layer, &line);
    }

    char digit[2] = {die->value ? (char)('0' + die->value) : '?', '\0'};
    int32_t half = lv_font_get_line_height(font) / 2;
    int32_t x = area.x1 + (int32_t)(die->x * k);
    int32_t y = area.y1 + (int32_t)(die->y * k);
    lv_area_t box = {x - half * 2 / 3, y - half, x + half * 2 / 3, y + half};
    lv_draw_rect_dsc_t back;
    lv_draw_rect_dsc_init(&back);
    back.bg_color = lv_color_black();
    back.bg_opa = LV_OPA_70;
    back.radius = 3;
    lv_draw_rect(layer, &back, &box);
    lv_draw_label_dsc_t label;
    lv_draw_label_dsc_init(&label);
    label.color = color;
    label.font = font;
    label.align = LV_TEXT_ALIGN_CENTER;
    label.text = digit;
    label.text_local = 1; // LVGL draws later: it must keep its own copy
    lv_draw_label(layer, &label, &box);
  }
}

static void photo_tapped_cb(lv_event_t *e) {
  (void)e;
  lv_indev_t *indev = lv_indev_active();
  if (!indev || !s.reviewing)
    return;
  lv_point_t point;
  lv_indev_get_point(indev, &point);
  lv_area_t area;
  lv_obj_get_coords(s.photo_img, &area);
  float k = (float)s.photo.size / (float)s.shown.size;
  float x = (float)(point.x - area.x1) * k, y = (float)(point.y - area.y1) * k;

  int hit = dice_detect_find(&s.dice, x, y);
  if (hit < 0 && s.selected >= 0) {
    // First tap away from a die only lets go of it, so a miss adds nothing.
    s.selected = -1;
  } else if (hit < 0) {
    s.selected = dice_detect_add(&s.dice, x, y,
                                 (float)s.photo.size / DEFAULT_DIE_DIVISOR);
  } else {
    s.selected = hit;
  }
  refresh_review();
}

static void accept_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (!confirmed || !s.reviewing)
    return;
  dice_detect_sort(&s.dice);
  s.accepted = true;
  if (s.return_callback)
    s.return_callback();
}

static void ask_accept(void) {
  char message[128];
  snprintf(message, sizeof(message),
           "Are there exactly %u dice, and does every number match its die?",
           (unsigned)s.dice.count);
  dialog_show_confirm(message, accept_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void keypad_cb(lv_event_t *e) {
  (void)e;
  uint32_t id = lv_btnmatrix_get_selected_btn(s.keypad);
  if (id == KEY_MARKS) {
    s.marks_hidden = !s.marks_hidden;
  } else if (id == KEY_ACCEPT) {
    ask_accept();
    return;
  } else if (s.selected < 0) {
    return;
  } else if (id == KEY_REMOVE) {
    dice_detect_remove(&s.dice, (size_t)s.selected);
    s.selected = -1;
  } else if (id <= KEY_SIX) {
    s.dice.dice[s.selected].value = (uint8_t)(id + 1);
    s.dice.dice[s.selected].uncertain = false;
    s.dice.dice[s.selected].checked = true;
    s.selected = -1;
  }
  refresh_review();
}

// --- One by one ----------------------------------------------------------

static void refresh_compare(void) {
  const dice_detect_die_t *die = &s.dice.dice[s.compare.index];
  char text[32];
  snprintf(text, sizeof(text), "Die %u of %u", (unsigned)s.compare.index + 1,
           (unsigned)s.dice.count);
  lv_label_set_text(s.compare.title, text);
  snprintf(text, sizeof(text), die->value ? "Reads %u" : "Pick its value",
           (unsigned)die->value);
  lv_label_set_text(s.compare.value, text);
  secure_memzero(text, sizeof(text));

  // The number read is the one key that is filled in.
  for (uint32_t id = 0; id <= KEY_SIX; id++)
    set_key(s.compare.keypad, id, LV_BTNMATRIX_CTRL_CHECKED,
            die->value == id + 1);
  enable_key(s.compare.keypad, KEY_PREVIOUS, s.compare.index > 0);
  enable_key(s.compare.keypad, KEY_NEXT, die->value != 0);

  aim_lens(s.compare.lens, s.compare.img, die, COMPARED_EDGES);
  lv_obj_invalidate(s.compare.lens);
}

// Says which die is meant where several touch.
static void outline_compared(lv_event_t *e) {
  const dice_detect_die_t *die = &s.dice.dice[s.compare.index];
  float zoom = lens_zoom(s.compare.lens, die, COMPARED_EDGES);
  lv_area_t area;
  lv_obj_get_coords(s.compare.lens, &area);
  float middle = (float)lv_obj_get_width(s.compare.lens) / 2;
  lv_draw_line_dsc_t line;
  lv_draw_line_dsc_init(&line);
  line.color = highlight_color();
  line.width = 3;
  for (int c = 0; c < 4; c++) {
    const float *p = die->corner[c], *q = die->corner[(c + 1) % 4];
    line.p1.x = area.x1 + (int32_t)(middle + (p[0] - die->x) * zoom);
    line.p1.y = area.y1 + (int32_t)(middle + (p[1] - die->y) * zoom);
    line.p2.x = area.x1 + (int32_t)(middle + (q[0] - die->x) * zoom);
    line.p2.y = area.y1 + (int32_t)(middle + (q[1] - die->y) * zoom);
    lv_draw_line(lv_event_get_layer(e), &line);
  }
}

static void close_compare(void) {
  ui_delete_obj(&s.compare.screen);
  secure_memzero(&s.compare, sizeof(s.compare));
  refresh_review();
}

static void compare_back_cb(lv_event_t *e) {
  (void)e;
  close_compare();
}

static void discard_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (!confirmed || !s.compare.screen)
    return;
  dice_detect_remove(&s.dice, s.compare.index);
  if (s.compare.index >= s.dice.count)
    close_compare();
  else
    refresh_compare();
}

static void compare_keypad_cb(lv_event_t *e) {
  (void)e;
  uint32_t id = lv_btnmatrix_get_selected_btn(s.compare.keypad);
  dice_detect_die_t *die = &s.dice.dice[s.compare.index];
  if (id <= KEY_SIX) {
    // Stays on the die, so that the correction is seen before moving on.
    die->value = (uint8_t)(id + 1);
    die->uncertain = false;
  } else if (id == KEY_PREVIOUS && s.compare.index > 0) {
    s.compare.index--;
  } else if (id == KEY_DISCARD) {
    dialog_show_confirm("Remove this one? Do so only if it is not a die.",
                        discard_cb, NULL, DIALOG_STYLE_OVERLAY);
    return;
  } else if (id == KEY_NEXT && die->value != 0) {
    die->checked = true;
    die->uncertain = false;
    if (s.compare.index + 1 == s.dice.count) {
      close_compare();
      if (open_questions() == 0)
        ask_accept();
      return;
    }
    s.compare.index++;
  } else {
    return;
  }
  refresh_compare();
}

static void compare_cb(lv_event_t *e) {
  (void)e;
  if (!s.reviewing || s.compare.screen || s.dice.count == 0)
    return;
  s.selected = -1;
  dice_detect_sort(&s.dice);
  // Goes on where it was left.
  size_t first = 0;
  while (first < s.dice.count && s.dice.dice[first].checked)
    first++;
  s.compare.index = first < s.dice.count ? first : 0;

  s.compare.screen = theme_create_page_container(s.screen);
  s.compare.title = theme_create_page_title(s.compare.screen, "");
  ui_create_back_button(s.compare.screen, compare_back_cb);

  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  int32_t line = lv_font_get_line_height(theme_font_medium());
  bool wide = theme_is_landscape();
  int32_t size = wide ? LV_MIN(h - top - pad, w / 2)
                      : LV_MIN(w - 2 * pad, (h - top) * 11 / 20);
  s.compare.lens = create_lens(s.compare.screen, wide ? pad : (w - size) / 2,
                               top, size, &s.compare.img);
  lv_obj_add_event_cb(s.compare.lens, outline_compared, LV_EVENT_DRAW_POST,
                      NULL);

  int32_t cx = wide ? size + 2 * pad : pad;
  int32_t cy = wide ? top : top + size + pad;
  int32_t cw = w - cx - pad;
  s.compare.value = theme_create_label(s.compare.screen, "", false);
  lv_obj_set_style_text_font(s.compare.value, theme_font_medium(), 0);
  lv_obj_set_width(s.compare.value, cw);
  lv_obj_set_style_text_align(s.compare.value, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(s.compare.value, cx, cy);

  s.compare.keypad = lv_btnmatrix_create(s.compare.screen);
  lv_btnmatrix_set_map(s.compare.keypad, (const char **)compare_map);
  theme_apply_btnmatrix(s.compare.keypad);
  int32_t ky = cy + line + pad;
  lv_obj_set_pos(s.compare.keypad, cx, ky);
  lv_obj_set_size(s.compare.keypad, cw, h - ky - pad);
  lv_obj_add_event_cb(s.compare.keypad, compare_keypad_cb,
                      LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_update_layout(s.compare.screen);
  refresh_compare();
}

static void retake_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    show_camera();
}

static void review_back_cb(lv_event_t *e) {
  (void)e;
  dialog_show_confirm("Discard this photo and take another?", retake_confirm_cb,
                      NULL, DIALOG_STYLE_OVERLAY);
}

static void clear_screen(void) {
  s.title = s.photo_img = s.magnifier = NULL;
  s.magnified_img = s.compare_button = s.hint = s.keypad = NULL;
  secure_memzero(&s.compare, sizeof(s.compare));
  lv_obj_clean(s.screen);
}

static void show_review(void) {
  clear_screen();
  s.selected = -1;
  s.marks_hidden = false;

  s.title = theme_create_page_title(s.screen, "");
  ui_create_back_button(s.screen, review_back_cb);

  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  bool wide = theme_is_landscape();
  int32_t photo =
      wide ? LV_MIN(h - top - pad, w * 3 / 5) : LV_MIN(w, (h - top) * 2 / 3);
  if (!photo_shrink(&s.photo, (uint32_t)photo, &s.shown)) {
    dialog_show_error_timeout("Not enough memory", show_camera, 0);
    return;
  }

  s.shown_dsc = photo_image(&s.shown);
  s.photo_img = lv_image_create(s.screen);
  lv_image_set_src(s.photo_img, &s.shown_dsc);
  lv_obj_set_size(s.photo_img, photo, photo);
  lv_obj_set_pos(s.photo_img, wide ? pad : (w - photo) / 2, top);
  lv_obj_add_flag(s.photo_img, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s.photo_img, draw_marks, LV_EVENT_DRAW_POST, NULL);
  lv_obj_add_event_cb(s.photo_img, photo_tapped_cb, LV_EVENT_CLICKED, NULL);

  // Controls below the photo, or beside it on a wide panel.
  int32_t cx = wide ? photo + 2 * pad : pad;
  int32_t cy = wide ? top : top + photo + pad;
  int32_t cw = w - cx - pad, ch = h - cy - pad;
  int32_t line = lv_font_get_line_height(theme_font_small());
  int32_t lens =
      wide ? LV_MIN(cw, ch * 2 / 5) : LV_MIN(cw / 3, ch - line - pad);

  s.photo_dsc = photo_image(&s.photo);
  s.magnifier = create_lens(s.screen, cx, cy, lens, &s.magnified_img);

  // In the lens's place while no die is selected.
  s.compare_button = lv_btn_create(s.screen);
  theme_apply_touch_button(s.compare_button, true);
  lv_obj_set_size(s.compare_button, wide ? cw : lens,
                  LV_MIN(lens, 2 * theme_button_height()));
  lv_obj_set_pos(s.compare_button, cx, cy);
  lv_obj_add_event_cb(s.compare_button, compare_cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *label = lv_label_create(s.compare_button);
  lv_label_set_text(label, wide ? "Check one by one" : "Check\none by\none");
  theme_apply_button_label(label, false);
  lv_obj_set_style_text_font(label, theme_font_small(), 0);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(label);

  s.hint = theme_create_label(s.screen, "", true);
  lv_obj_set_style_text_font(s.hint, theme_font_small(), 0);
  lv_obj_set_width(s.hint, cw);
  lv_label_set_long_mode(s.hint, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(s.hint, cx, wide ? cy + lens + pad : h - pad - line);

  s.keypad = lv_btnmatrix_create(s.screen);
  lv_btnmatrix_set_map(s.keypad, (const char **)review_map);
  theme_apply_btnmatrix(s.keypad);
  theme_set_btnmatrix_action(s.keypad, KEY_REMOVE);
  theme_set_btnmatrix_action(s.keypad, KEY_MARKS);
  theme_set_btnmatrix_action(s.keypad, KEY_ACCEPT);
  if (wide) {
    int32_t ky = cy + lens + line + 2 * pad;
    lv_obj_set_pos(s.keypad, cx, ky);
    lv_obj_set_size(s.keypad, cw, h - ky - pad);
  } else {
    lv_obj_set_pos(s.keypad, cx + lens + pad, cy);
    lv_obj_set_size(s.keypad, cw - lens - pad, ch - line - pad);
  }
  lv_obj_add_event_cb(s.keypad, keypad_cb, LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_update_layout(s.screen);

  s.reviewing = true;
  refresh_review();
  if (s.dice.too_oblique)
    dialog_show_message("Tilted photo",
                        "Side faces may have been read as dice. A photo from "
                        "straight above works best.");
}

// --- Page ----------------------------------------------------------------

static void start_reading(photo_t photo) {
  s.photo = photo;
  s.reading = true;
  s.progress =
      dialog_show_progress("Scan Dice", "Reading...", DIALOG_STYLE_OVERLAY);
  s.detect_done = false;
  s.detect_ok = false;
  if (!worker_task_start("dice_detect", DETECT_STACK_BYTES, detect_worker,
                         &s.detect_done))
    s.detect_done = true;
}

static void finish_reading(void) {
  worker_task_wait();
  s.reading = false;
  ui_delete_obj(&s.progress);
  if (!s.detect_ok) {
    dialog_show_error_timeout("Failed to read the photo", show_camera, 0);
    return;
  }
  if (s.dice.count == 0) {
    dialog_show_error_timeout(
        "No dice found.\nUse white dice with dark pips, evenly lit.",
        show_camera, 0);
    return;
  }
  show_review();
}

static void timer_cb(lv_timer_t *timer) {
  (void)timer;
  if (s.reading && s.detect_done)
    finish_reading();
}

static void show_camera(void) {
  if (!s.screen)
    return;
  clear_screen();
  photo_free(&s.photo);
  photo_free(&s.shown);
  secure_memzero(&s.dice, sizeof(s.dice));
  s.reviewing = false;
  if (!photo_capture_start(s.screen, "Scan Dice",
                           "Hold flat above the dice, tap to capture",
                           start_reading, s.return_callback))
    dialog_show_error_timeout("Failed to start camera", s.return_callback, 0);
}

void dice_scan_page_create(lv_obj_t *parent, void (*return_cb)(void)) {
  session_cleanup_register(dice_scan_page_destroy);
  if (!parent)
    return;
  secure_memzero(&s, sizeof(s));
  s.return_callback = return_cb;
  s.selected = -1;

  if (!app_video_is_ready()) {
    dialog_show_error_timeout("Camera not available", return_cb, 0);
    return;
  }
  s.screen = theme_create_page_container(parent);
  s.timer = lv_timer_create(timer_cb, UI_TIMER_MS, NULL);
  photo_guide_show(s.screen, PHOTO_GUIDE_DICE, show_camera, return_cb);
}

void dice_scan_page_show(void) { ui_show(s.screen); }

void dice_scan_page_hide(void) { ui_hide(s.screen); }

void dice_scan_page_destroy(void) {
  session_cleanup_unregister(dice_scan_page_destroy);
  if (s.timer) {
    lv_timer_delete(s.timer);
    s.timer = NULL;
  }
  // The worker reads the photo and writes the dice.
  worker_task_wait();
  bool locked = bsp_display_lock(1000);
  ui_delete_obj(&s.progress);
  ui_delete_obj(&s.screen);
  if (locked)
    bsp_display_unlock();
  photo_capture_stop();
  photo_free(&s.photo);
  photo_free(&s.shown);
  secure_memzero(&s, sizeof(s));
}

size_t dice_scan_get_rolls(char *out, size_t out_size) {
  if (!out || !s.accepted || s.dice.count == 0 || s.dice.count >= out_size)
    return 0;
  for (size_t i = 0; i < s.dice.count; i++)
    out[i] = (char)('0' + s.dice.dice[i].value);
  out[s.dice.count] = '\0';
  return s.dice.count;
}
