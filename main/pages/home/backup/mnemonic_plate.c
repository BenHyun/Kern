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
  int32_t hint_h = lv_font_get_line_height(theme_font_small()) + pad;
  s.grid = word_grid_create(s.screen, s.rows, count, w - 2 * pad,
                            h - top - hint_h - pad, row_tapped_cb);
  if (s.grid)
    lv_obj_set_pos(s.grid, pad, top);

  lv_obj_t *hint =
      theme_create_label(s.screen, "Tap a row to keep your place", true);
  lv_obj_set_style_text_font(hint, theme_font_small(), 0);
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -pad);
}

void mnemonic_plate_page_show(void) { ui_show(s.screen); }

void mnemonic_plate_page_hide(void) { ui_hide(s.screen); }

void mnemonic_plate_page_destroy(void) {
  session_cleanup_unregister(mnemonic_plate_page_destroy);
  ui_delete_obj(&s.screen);
  secure_memzero(&s, sizeof(s));
}
