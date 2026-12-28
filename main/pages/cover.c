// Cover page: a calculator that opens the device with a code

#include "cover.h"
#include "../core/settings.h"
#include "../ui/theme.h"
#include "../utils/calc.h"
#include "../utils/secure_mem.h"
#include <lvgl.h>
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(calc_font_26)
LV_FONT_DECLARE(calc_font_40)
LV_FONT_DECLARE(calc_font_64)

#define ROWS 5
#define COLUMNS 4
#define HISTORY_LINES 4

// Its own colours: nothing here should look like the rest of the device.
#define COLOR_BACK lv_color_hex(0x15171C)
#define COLOR_DIGIT lv_color_hex(0x2C3038)
#define COLOR_FUNCTION lv_color_hex(0x4B515E)
#define COLOR_OPERATOR lv_color_hex(0x2F7DF6)
#define COLOR_TEXT lv_color_hex(0xF4F6FA)
#define COLOR_FAINT lv_color_hex(0x8A92A3)

static const struct {
  char key;
  const char *text;
} KEYS[ROWS * COLUMNS] = {
    {'C', "C"},      {'B', LV_SYMBOL_BACKSPACE},
    {'%', "%"},      {'/', "\u00f7"},
    {'7', "7"},      {'8', "8"},
    {'9', "9"},      {'*', "\u00d7"},
    {'4', "4"},      {'5', "5"},
    {'6', "6"},      {'-', "\u2212"},
    {'1', "1"},      {'2', "2"},
    {'3', "3"},      {'+', "+"},
    {'n', "\u00b1"}, {'0', "0"},
    {'.', "."},      {'=', "="},
};

static struct {
  lv_obj_t *page;
  lv_obj_t *history_label;
  lv_obj_t *line_label;
  lv_obj_t *number_label;
  int32_t number_width;
  char history[HISTORY_LINES][CALC_LINE_SIZE + 2 * CALC_TEXT_SIZE];
  calc_t calc;
  void (*opened_cb)(void);
  bool opening;
} s;

bool cover_is_enabled(void) { return settings_get_cover_code() != 0; }

bool cover_is_active(void) { return s.page != NULL; }

static void open_device(void *user_data) {
  (void)user_data;
  void (*opened_cb)(void) = s.opened_cb;
  cover_destroy();
  if (opened_cb)
    opened_cb();
}

static void show_number(void) {
  static const lv_font_t *const FONTS[] = {&calc_font_64, &calc_font_40,
                                           &calc_font_26};
  char text[CALC_LINE_SIZE];
  calc_text(&s.calc, text, sizeof(text));

  // The largest font it fits in
  const lv_font_t *font = FONTS[0];
  for (unsigned i = 0; i < sizeof(FONTS) / sizeof(FONTS[0]); i++) {
    font = FONTS[i];
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x <= s.number_width)
      break;
  }
  lv_obj_set_style_text_font(s.number_label, font, 0);
  lv_label_set_text(s.number_label, text);

  calc_line(&s.calc, text, sizeof(text));
  lv_label_set_text(s.line_label, text);
  secure_memzero(text, sizeof(text));
}

static void show_history(void) {
  char text[sizeof(s.history) + HISTORY_LINES];
  size_t used = 0;
  text[0] = '\0';
  for (int i = 0; i < HISTORY_LINES; i++)
    if (s.history[i][0])
      used += (size_t)snprintf(text + used, sizeof(text) - used, "%s%s",
                               used ? "\n" : "", s.history[i]);
  lv_label_set_text(s.history_label, text);
}

/* Only calculations go in it, so that a mistyped code does not stay there. */
static void remember(const char *line, const char *last) {
  char result[CALC_TEXT_SIZE];
  calc_text(&s.calc, result, sizeof(result));
  memmove(s.history[0], s.history[1], sizeof(s.history) - sizeof(s.history[0]));
  snprintf(s.history[HISTORY_LINES - 1], sizeof(s.history[0]), "%s %s = %s",
           line, last, result);
  show_history();
}

static void press_key(char key) {
  if (key != '=') {
    calc_key(&s.calc, key);
    show_number();
    return;
  }

  uint32_t number = calc_plain_number(&s.calc);
  if (number != 0 && number == settings_get_cover_code()) {
    // Not from within the event of a button that goes away with the page
    s.opening = true;
    lv_async_call(open_device, NULL);
    return;
  }

  static char line[CALC_LINE_SIZE];
  char last[CALC_TEXT_SIZE];
  bool complete = s.calc.count > 0 && s.calc.typing;
  calc_line(&s.calc, line, sizeof(line));
  calc_text(&s.calc, last, sizeof(last));
  calc_key(&s.calc, key);
  if (complete)
    remember(line, last);
  show_number();
}

static void key_cb(lv_event_t *e) {
  if (s.page && !s.opening)
    press_key(KEYS[(uintptr_t)lv_event_get_user_data(e)].key);
}

static void create_key(unsigned index, int32_t x, int32_t y, int32_t width,
                       int32_t height) {
  char key = KEYS[index].key;
  lv_color_t color = strchr("/*-+=", key) ? COLOR_OPERATOR
                     : strchr("CB%", key) ? COLOR_FUNCTION
                                          : COLOR_DIGIT;
  int32_t side = LV_MIN(width, height);

  lv_obj_t *button = lv_button_create(s.page);
  lv_obj_remove_style_all(button);
  lv_obj_set_pos(button, x, y);
  lv_obj_set_size(button, width, height);
  lv_obj_set_style_radius(button, side / 3, 0);
  lv_obj_set_style_bg_color(button, color, 0);
  lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(button, lv_color_lighten(color, LV_OPA_30),
                            LV_STATE_PRESSED);
  lv_obj_add_event_cb(button, key_cb, LV_EVENT_CLICKED,
                      (void *)(uintptr_t)index);

  lv_obj_t *label = lv_label_create(button);
  lv_obj_set_style_text_font(label,
                             key == 'B'   ? theme_font_medium()
                             : side >= 72 ? &calc_font_40
                                          : &calc_font_26,
                             0);
  lv_obj_set_style_text_color(label, COLOR_TEXT, 0);
  lv_label_set_text_static(label, KEYS[index].text);
  lv_obj_center(label);
}

static lv_obj_t *create_line(lv_obj_t *parent, lv_color_t color,
                             lv_label_long_mode_t mode) {
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_width(label, LV_PCT(100));
  lv_label_set_long_mode(label, mode);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_font(label, &calc_font_26, 0);
  lv_obj_set_style_text_color(label, color, 0);
  lv_label_set_text(label, "");
  return label;
}

void cover_create(void (*opened_cb)(void)) {
  cover_destroy();
  s.opened_cb = opened_cb;
  calc_reset(&s.calc);

  int32_t width = theme_screen_width();
  int32_t height = theme_screen_height();
  int32_t pad = theme_default_padding();
  int32_t gap = theme_small_padding() + 2;
  // The keys go under the display, or beside it on a wide screen
  bool wide = width * 4 > height * 5;
  int32_t keys_x = wide ? width * 45 / 100 : pad;
  int32_t keys_y = wide ? pad : height * 34 / 100;
  int32_t key_w = (width - pad - keys_x - (COLUMNS - 1) * gap) / COLUMNS;
  int32_t key_h = (height - pad - keys_y - (ROWS - 1) * gap) / ROWS;

  // Above every page and dialog, whenever they are made
  s.page = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s.page);
  lv_obj_set_size(s.page, width, height);
  lv_obj_set_style_bg_color(s.page, COLOR_BACK, 0);
  lv_obj_set_style_bg_opa(s.page, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s.page, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s.page, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t *display = lv_obj_create(s.page);
  lv_obj_remove_style_all(display);
  lv_obj_set_pos(display, pad, pad);
  s.number_width = (wide ? keys_x : width) - 2 * pad;
  lv_obj_set_size(display, s.number_width,
                  wide ? height - 2 * pad : keys_y - 2 * pad);
  lv_obj_remove_flag(display, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(display, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_flex_flow(display, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(display, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END,
                        LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_row(display, pad / 2, 0);

  s.history_label = create_line(display, COLOR_FAINT, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_line_space(s.history_label, pad / 2, 0);
  s.line_label = create_line(display, COLOR_FAINT, LV_LABEL_LONG_MODE_WRAP);
  s.number_label = create_line(display, COLOR_TEXT, LV_LABEL_LONG_MODE_CLIP);
  if (!wide) // no room for it
    lv_obj_add_flag(s.history_label, LV_OBJ_FLAG_HIDDEN);

  for (unsigned i = 0; i < ROWS * COLUMNS; i++)
    create_key(i, keys_x + (int32_t)(i % COLUMNS) * (key_w + gap),
               keys_y + (int32_t)(i / COLUMNS) * (key_h + gap), key_w, key_h);
  show_number();
}

void cover_destroy(void) {
  lv_async_call_cancel(open_device, NULL);
  if (s.page)
    lv_obj_delete(s.page);
  secure_memzero(&s, sizeof(s));
}
