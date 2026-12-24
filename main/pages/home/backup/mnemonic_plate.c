// Mnemonic Plate Backup Page

#include "mnemonic_plate.h"
#include "../../../core/key.h"
#include "../../../ui/dialog.h"
#include "../../../ui/input_helpers.h"
#include "../../../ui/theme_widgets.h"
#include "../../../ui/word_grid.h"
#include "../../../utils/secure_mem.h"
#include "../../../utils/session_cleanup.h"
#include <stdlib.h>
#include <string.h>

// Reveals the mnemonic, and is wiped on destroy.
static struct {
  lv_obj_t *screen;
  lv_obj_t *grid;
  void (*return_callback)(void);
  word_grid_row_t rows[WORD_GRID_MAX_WORDS];
  int selected;
  lv_obj_t *order;
  bool reversed;
} s;

static void back_cb(lv_event_t *e) {
  (void)e;
  if (s.return_callback)
    s.return_callback();
}

static uint16_t number_of(const char *word) {
  for (uint16_t number = 1; number <= 2048; number++) {
    const char *candidate = word_grid_word(number);
    if (candidate && strcmp(candidate, word) == 0)
      return number;
  }
  return 0;
}

// Keeps the place while marking the plate, row by row.
static void row_tapped_cb(size_t row) {
  s.selected = s.selected == (int)row ? -1 : (int)row;
  word_grid_select(s.grid, s.selected);
}

// Plates come with their columns either way round.
static void show_order(void) {
  lv_label_set_text(s.order,
                    s.reversed ? "Columns: 1 to 2048" : "Columns: 2048 to 1");
  word_grid_set_reversed(s.grid, s.reversed);
}

static void order_cb(lv_event_t *e) {
  (void)e;
  s.reversed = !s.reversed;
  show_order();
}

static bool read_mnemonic(size_t *count) {
  char **words = NULL;
  *count = 0;
  if (!key_get_mnemonic_words(&words, count))
    return false;
  bool ok = *count <= WORD_GRID_MAX_WORDS;
  for (size_t i = 0; i < *count; i++) {
    if (ok) {
      s.rows[i].number = number_of(words[i]);
      ok = s.rows[i].number != 0;
    }
    SECURE_FREE_STRING(words[i]);
  }
  free(words);
  return ok;
}

void mnemonic_plate_page_create(lv_obj_t *parent, void (*return_cb)(void)) {
  session_cleanup_register(mnemonic_plate_page_destroy);
  if (!parent || !key_is_loaded())
    return;
  s.return_callback = return_cb;
  s.selected = -1;
  size_t count;
  if (!read_mnemonic(&count)) {
    dialog_show_error_timeout("Not enough internal RAM for mnemonic", return_cb,
                              0);
    return;
  }

  s.screen = theme_create_page_container(parent);
  theme_create_page_title(s.screen, "Metal Plate");
  ui_create_back_button(s.screen, back_cb);

  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  int32_t line = lv_font_get_line_height(theme_font_small());
  int32_t button_h = LV_MIN(theme_button_height(), h / 8);
  int32_t button_y = h - button_h - pad, hint_y = button_y - line - pad;
  s.grid = word_grid_create(s.screen, s.rows, count, w - 2 * pad,
                            hint_y - top - pad, row_tapped_cb);
  if (!s.grid) {
    dialog_show_error_timeout("Not enough memory", return_cb, 0);
    return;
  }
  lv_obj_set_pos(s.grid, pad, top);

  lv_obj_t *hint =
      theme_create_label(s.screen, "Tap a row to keep your place", true);
  lv_obj_set_style_text_font(hint, theme_font_small(), 0);
  lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, hint_y);

  lv_obj_t *button = lv_btn_create(s.screen);
  theme_apply_touch_button(button, true);
  lv_obj_set_size(button, LV_MIN(w - 2 * pad, 480), button_h);
  lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -pad);
  lv_obj_add_event_cb(button, order_cb, LV_EVENT_CLICKED, NULL);
  s.order = lv_label_create(button);
  theme_apply_button_label(s.order, false);
  lv_obj_set_style_text_font(s.order, theme_font_small(), 0);
  lv_obj_center(s.order);
  show_order();
}

void mnemonic_plate_page_show(void) { ui_show(s.screen); }

void mnemonic_plate_page_hide(void) { ui_hide(s.screen); }

void mnemonic_plate_page_destroy(void) {
  session_cleanup_unregister(mnemonic_plate_page_destroy);
  ui_delete_obj(&s.screen);
  secure_memzero(&s, sizeof(s));
}
