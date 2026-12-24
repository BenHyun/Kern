// Plate Scan Page - Read a mnemonic off a metal seed plate with the camera

#include "plate_scan.h"
#include "../../ui/dialog.h"
#include "../../ui/input_helpers.h"
#include "../../ui/theme_widgets.h"
#include "../../ui/word_grid.h"
#include "../../utils/secure_mem.h"
#include "../../utils/seed_plate.h"
#include "../../utils/session_cleanup.h"
#include "../../utils/worker_task.h"
#include "../shared/mnemonic_editor.h"
#include "../shared/photo_capture.h"
#include <bsp/esp-bsp.h>
#include <esp_heap_caps.h>
#include <kern_wally.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wally_bip39.h>

#define UI_TIMER_MS 30
#define DETECT_STACK_BYTES 12288
#define MAX_MNEMONIC_LEN 256
#define BITS SEED_PLATE_BITS
// Rows of the plate shown around the one being compared
#define STRIP_ROWS 1.7f

enum { KEY_PREVIOUS, KEY_NEXT };
static const char *const move_map[] = {LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, ""};

// Everything here reveals the mnemonic, and is wiped on destroy.
static struct {
  lv_obj_t *screen;
  lv_obj_t *progress;
  lv_timer_t *timer;
  void (*return_callback)(void);
  void (*success_callback)(void);
  mnemonic_editor_select_cb_t select_callback;
  const char *action_label;

  photo_t photo;
  seed_plate_t plate;
  int reading_index;
  bool reading; // The worker is running
  volatile bool detect_done;
  volatile bool detect_ok;

  word_grid_row_t rows[WORD_GRID_MAX_WORDS];
  bool checked[WORD_GRID_MAX_WORDS];
  size_t count; // Words

  lv_obj_t *title;
  lv_obj_t *grid;
  lv_obj_t *hint;
  lv_obj_t *use_button;

  // Going through the rows one by one, on top of the review
  struct {
    lv_obj_t *screen;
    lv_obj_t *title;
    lv_obj_t *strip;
    lv_obj_t *keys;
    lv_obj_t *word;
    lv_obj_t *hint;
    lv_obj_t *move;
    uint8_t *pixels;
    size_t bytes;
    lv_image_dsc_t dsc;
    size_t index;
  } compare;
} s;

static void show_camera(void);

// --- Reading -------------------------------------------------------------

static size_t word_rows(void) { return s.plate.rows >= 24 ? 24 : 12; }

// Word counts go up in threes; the rows after the last word are empty.
static size_t count_words(void) {
  size_t last = 0;
  for (size_t i = 0; i < word_rows(); i++)
    if (s.rows[i].number)
      last = i + 1;
  return last <= 12 ? 12 : (last + 2) / 3 * 3;
}

static void take_rows(void) {
  secure_memzero(s.rows, sizeof(s.rows));
  secure_memzero(s.checked, sizeof(s.checked));
  for (size_t i = 0; i < word_rows(); i++) {
    s.rows[i].number = seed_plate_number(&s.plate, (int)i);
    s.rows[i].doubt = seed_plate_doubt(&s.plate, (int)i);
  }
  s.count = count_words();
}

static bool build_mnemonic(char *mnemonic, size_t size) {
  size_t used = 0;
  mnemonic[0] = '\0';
  for (size_t i = 0; i < s.count; i++) {
    const char *word = word_grid_word(s.rows[i].number);
    int written = word ? snprintf(mnemonic + used, size - used, "%s%s",
                                  i ? " " : "", word)
                       : -1;
    if (written < 0 || (size_t)written >= size - used) {
      secure_memzero(mnemonic, size);
      return false;
    }
    used += (size_t)written;
  }
  return true;
}

static bool checksum_ok(void) {
  char mnemonic[MAX_MNEMONIC_LEN];
  bool ok = build_mnemonic(mnemonic, sizeof(mnemonic)) &&
            kern_bip39_mnemonic_validate(NULL, mnemonic) == WALLY_OK;
  secure_memzero(mnemonic, sizeof(mnemonic));
  return ok;
}

static size_t valid_words(void) {
  size_t n = 0;
  for (size_t i = 0; i < s.count; i++)
    n += word_grid_word(s.rows[i].number) != NULL;
  return n;
}

static void read_plate(int reading) {
  s.reading_index = reading;
  seed_plate_read(&s.plate, reading);
  take_rows();
}

// The words make sense in only one of the readings. Returns false if they do in
// several: upside down with the columns the wrong way round, a plate has the
// same words in reverse order.
static bool find_reading(void) {
  int readings = seed_plate_readings(&s.plate), best = 0, right = 0;
  float best_score = -1.0f;
  for (int i = 0; i < readings; i++) {
    read_plate(i);
    float score = (float)valid_words() / (float)s.count;
    if (checksum_ok()) {
      score += 1.0f;
      right++;
    }
    // All else being equal, the likely one, which comes first.
    if (score > best_score + 0.001f) {
      best_score = score;
      best = i;
    }
  }
  read_plate(best);
  return right <= 1;
}

static void detect_worker(void) {
  uint8_t *gray = photo_to_gray(&s.photo);
  if (!gray)
    return;
  s.detect_ok = seed_plate_detect(gray, (int)s.photo.size, &s.plate);
  SECURE_FREE_BUFFER(gray, (size_t)s.photo.size * s.photo.size);
}

// --- Review --------------------------------------------------------------

static bool all_words(void) { return valid_words() == s.count; }

static void enable(lv_obj_t *button, bool enabled) {
  if (enabled)
    lv_obj_clear_state(button, LV_STATE_DISABLED);
  else
    lv_obj_add_state(button, LV_STATE_DISABLED);
}

static void refresh_review(void) {
  s.count = count_words();
  size_t checked = 0, doubtful = 0;
  for (size_t i = 0; i < s.count; i++) {
    checked += s.checked[i];
    doubtful += s.rows[i].doubt != 0 || !word_grid_word(s.rows[i].number);
  }
  char text[96];
  snprintf(text, sizeof(text), "%u words", (unsigned)s.count);
  lv_label_set_text(s.title, text);

  bool words = all_words();
  if (words && !checksum_ok())
    snprintf(text, sizeof(text), "Checksum wrong: check the rows");
  else if (checked == s.count)
    snprintf(text, sizeof(text), "All rows checked");
  else if (doubtful)
    snprintf(text, sizeof(text), "Rows to look at: %u", (unsigned)doubtful);
  else
    snprintf(text, sizeof(text), "%u of %u rows checked", (unsigned)checked,
             (unsigned)s.count);
  lv_label_set_text(s.hint, text);
  enable(s.use_button, words);
  word_grid_set_reversed(s.grid, s.plate.reversed);
  word_grid_refresh(s.grid, s.count);
}

static void open_editor(bool confirmed, void *user_data) {
  (void)user_data;
  char mnemonic[MAX_MNEMONIC_LEN];
  if (!confirmed || !s.grid)
    return;
  if (!build_mnemonic(mnemonic, sizeof(mnemonic))) {
    dialog_show_error_timeout("Failed to build mnemonic", NULL, 0);
    return;
  }
  plate_scan_page_hide();
  if (s.select_callback)
    mnemonic_editor_page_create_for_selection(
        lv_screen_active(), s.return_callback, s.select_callback, mnemonic,
        s.action_label);
  else
    mnemonic_editor_page_create(lv_screen_active(), s.return_callback,
                                s.success_callback, mnemonic, false);
  mnemonic_editor_page_show();
  secure_memzero(mnemonic, sizeof(mnemonic));
}

static void ask_use(void) {
  // The order of the words is not in the squares, only in the labels.
  char message[160];
  snprintf(message, sizeof(message),
           "Does every row match the plate?\nIts row 1 is \"%s\", and its "
           "columns go from %s.",
           word_grid_word(s.rows[0].number),
           s.plate.reversed ? "1 to 2048" : "2048 to 1");
  dialog_show_confirm(message, open_editor, NULL, DIALOG_STYLE_OVERLAY);
  secure_memzero(message, sizeof(message));
}

static void use_cb(lv_event_t *e) {
  (void)e;
  if (all_words())
    ask_use();
}

static void order_cb(lv_event_t *e) {
  (void)e;
  // Only to those in which most rows are words.
  int readings = seed_plate_readings(&s.plate), from = s.reading_index;
  for (int i = 1; i <= readings; i++) {
    read_plate((from + i) % readings);
    if (valid_words() * 4 >= s.count * 3)
      break;
  }
  refresh_review();
}

// --- Row by row ----------------------------------------------------------

// Straightens the row out of the photo, so that each square lies above its key.
static void draw_strip(void) {
  uint16_t *to = (uint16_t *)s.compare.pixels;
  const uint16_t *from = (const uint16_t *)s.photo.pixels;
  int32_t w = (int32_t)s.compare.dsc.header.w;
  int32_t h = (int32_t)s.compare.dsc.header.h, n = (int32_t)s.photo.size;
  for (int32_t y = 0; y < h; y++) {
    float row = (float)s.compare.index +
                (((float)y + 0.5f) / (float)h - 0.5f) * STRIP_ROWS;
    for (int32_t x = 0; x < w; x++) {
      float px, py;
      seed_plate_position(&s.plate, ((float)x + 0.5f) / (float)w * BITS - 0.5f,
                          row, &px, &py);
      int32_t ix = (int32_t)floorf(px + 0.5f), iy = (int32_t)floorf(py + 0.5f);
      *to++ = ix < 0 || iy < 0 || ix >= n || iy >= n ? 0 : from[iy * n + ix];
    }
  }
  lv_obj_invalidate(s.compare.strip);
}

// The bit of the square or key in this column.
static uint16_t bit_at(uint32_t column) {
  return (uint16_t)(1u << (s.plate.reversed ? column : BITS - 1 - column));
}

static void refresh_compare(void) {
  const word_grid_row_t *row = &s.rows[s.compare.index];
  const char *word = word_grid_word(row->number);
  char text[64];
  snprintf(text, sizeof(text), "Word %u of %u", (unsigned)s.compare.index + 1,
           (unsigned)s.count);
  lv_label_set_text(s.compare.title, text);
  if (word)
    snprintf(text, sizeof(text), "%s (%u)", word, (unsigned)row->number);
  else
    snprintf(text, sizeof(text), row->number ? "Over 2048" : "No marks");
  lv_label_set_text(s.compare.word, text);
  lv_obj_set_style_text_color(s.compare.word,
                              word ? primary_color() : error_color(), 0);

  size_t used = 0;
  text[0] = '\0';
  for (int bit = BITS - 1; bit >= 0; bit--)
    if (row->doubt >> bit & 1 && used + 8 < sizeof(text) - 12)
      used += (size_t)snprintf(text + used, sizeof(text) - used, "%s%d",
                               used ? ", " : "Unsure: ", 1 << bit);
  lv_label_set_text(s.compare.hint,
                    used ? text : "Tap the marked squares until both match");
  lv_obj_set_style_text_color(
      s.compare.hint, used ? lv_color_hex(0xFF9800) : secondary_color(), 0);
  secure_memzero(text, sizeof(text));

  for (uint32_t c = 0; c < BITS; c++) {
    if (row->number & bit_at(c))
      lv_btnmatrix_set_btn_ctrl(s.compare.keys, c, LV_BTNMATRIX_CTRL_CHECKED);
    else
      lv_btnmatrix_clear_btn_ctrl(s.compare.keys, c, LV_BTNMATRIX_CTRL_CHECKED);
  }
  if (s.compare.index > 0)
    lv_btnmatrix_clear_btn_ctrl(s.compare.move, KEY_PREVIOUS,
                                LV_BTNMATRIX_CTRL_DISABLED);
  else
    lv_btnmatrix_set_btn_ctrl(s.compare.move, KEY_PREVIOUS,
                              LV_BTNMATRIX_CTRL_DISABLED);
  if (word)
    lv_btnmatrix_clear_btn_ctrl(s.compare.move, KEY_NEXT,
                                LV_BTNMATRIX_CTRL_DISABLED);
  else
    lv_btnmatrix_set_btn_ctrl(s.compare.move, KEY_NEXT,
                              LV_BTNMATRIX_CTRL_DISABLED);
}

static void close_compare(void) {
  ui_delete_obj(&s.compare.screen);
  SECURE_FREE_BUFFER(s.compare.pixels, s.compare.bytes);
  secure_memzero(&s.compare, sizeof(s.compare));
  refresh_review();
}

static void compare_back_cb(lv_event_t *e) {
  (void)e;
  close_compare();
}

static void keys_cb(lv_event_t *e) {
  (void)e;
  uint32_t c = lv_btnmatrix_get_selected_btn(s.compare.keys);
  if (c >= BITS)
    return;
  word_grid_row_t *row = &s.rows[s.compare.index];
  row->number ^= bit_at(c);
  row->doubt &= (uint16_t)~bit_at(c);
  s.checked[s.compare.index] = false;
  refresh_compare();
}

static void move_cb(lv_event_t *e) {
  (void)e;
  uint32_t id = lv_btnmatrix_get_selected_btn(s.compare.move);
  if (id == KEY_PREVIOUS && s.compare.index > 0) {
    s.compare.index--;
  } else if (id == KEY_NEXT && word_grid_word(s.rows[s.compare.index].number)) {
    s.checked[s.compare.index] = true;
    s.rows[s.compare.index].doubt = 0;
    if (s.compare.index + 1 >= s.count) {
      close_compare();
      if (all_words() && checksum_ok())
        ask_use();
      return;
    }
    s.compare.index++;
  } else {
    return;
  }
  draw_strip();
  refresh_compare();
}

static lv_obj_t *centred_label(lv_obj_t *parent, const lv_font_t *font,
                               int32_t y) {
  lv_obj_t *label = theme_create_label(parent, "", false);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_width(label, LV_PCT(96));
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
  return label;
}

static void open_compare(size_t index) {
  static const char *key_map[BITS + 1];
  if (!s.grid || s.compare.screen || index >= s.count)
    return;
  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  int32_t medium = lv_font_get_line_height(theme_font_medium());
  int32_t small = lv_font_get_line_height(theme_font_small());
  int32_t move_h = LV_MIN(theme_button_height(), h / 6);
  int32_t cell = (w - 2 * pad) / BITS, width = cell * BITS;
  int32_t left = h - top - medium - small - move_h - 5 * pad;
  int32_t strip_h = LV_MIN((int32_t)((float)cell * STRIP_ROWS), left * 3 / 5);
  int32_t keys_h = LV_MIN(left - strip_h, 2 * cell);

  // Drawn with 4 byte aligned rows, whatever the width.
  int32_t stride = width & ~1;
  s.compare.bytes = (size_t)stride * (size_t)strip_h * 2;
  s.compare.pixels = heap_caps_malloc(s.compare.bytes, MALLOC_CAP_SPIRAM);
  if (!s.compare.pixels) {
    s.compare.bytes = 0;
    dialog_show_error_timeout("Not enough memory", NULL, 0);
    return;
  }
  s.compare.dsc = (lv_image_dsc_t){
      .header = {.magic = LV_IMAGE_HEADER_MAGIC,
                 .cf = LV_COLOR_FORMAT_RGB565,
                 .w = (uint32_t)stride,
                 .h = (uint32_t)strip_h,
                 .stride = (uint32_t)stride * 2},
      .data_size = (uint32_t)s.compare.bytes,
      .data = s.compare.pixels,
  };
  s.compare.index = index;

  s.compare.screen = theme_create_page_container(s.screen);
  s.compare.title = theme_create_page_title(s.compare.screen, "");
  ui_create_back_button(s.compare.screen, compare_back_cb);

  int32_t x = (w - width) / 2;
  s.compare.strip = lv_image_create(s.compare.screen);
  lv_image_set_src(s.compare.strip, &s.compare.dsc);
  lv_obj_set_pos(s.compare.strip, x, top);

  for (size_t c = 0; c < BITS; c++)
    key_map[c] = word_grid_weight(s.plate.reversed ? BITS - 1 - c : c);
  key_map[BITS] = "";
  s.compare.keys = lv_btnmatrix_create(s.compare.screen);
  lv_btnmatrix_set_map(s.compare.keys, key_map);
  theme_apply_btnmatrix(s.compare.keys);
  lv_obj_set_style_text_font(s.compare.keys, LV_FONT_DEFAULT, LV_PART_ITEMS);
  lv_obj_set_style_pad_all(s.compare.keys, 0, 0);
  lv_obj_set_style_pad_column(s.compare.keys, 2, 0);
  int32_t y = top + strip_h + pad;
  lv_obj_set_pos(s.compare.keys, x, y);
  lv_obj_set_size(s.compare.keys, width, keys_h);
  lv_obj_add_event_cb(s.compare.keys, keys_cb, LV_EVENT_VALUE_CHANGED, NULL);

  y += keys_h + pad;
  s.compare.word = centred_label(s.compare.screen, theme_font_medium(), y);
  y += medium + pad;
  s.compare.hint = centred_label(s.compare.screen, theme_font_small(), y);

  s.compare.move = lv_btnmatrix_create(s.compare.screen);
  lv_btnmatrix_set_map(s.compare.move, (const char **)move_map);
  theme_apply_btnmatrix(s.compare.move);
  lv_obj_set_size(s.compare.move, width, move_h);
  lv_obj_set_pos(s.compare.move, x, h - move_h - pad);
  lv_obj_add_event_cb(s.compare.move, move_cb, LV_EVENT_VALUE_CHANGED, NULL);

  draw_strip();
  refresh_compare();
}

static void compare_cb(lv_event_t *e) {
  (void)e;
  // Goes on where it was left.
  size_t first = 0;
  while (first < s.count && s.checked[first])
    first++;
  open_compare(first < s.count ? first : 0);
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
  s.title = s.grid = s.hint = s.use_button = NULL;
  lv_obj_clean(s.screen);
  SECURE_FREE_BUFFER(s.compare.pixels, s.compare.bytes);
  secure_memzero(&s.compare, sizeof(s.compare));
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

static void show_review(void) {
  clear_screen();
  s.title = theme_create_page_title(s.screen, "");
  ui_create_back_button(s.screen, review_back_cb);

  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  int32_t line = lv_font_get_line_height(theme_font_small());
  int32_t button_h = LV_MIN(theme_button_height(), h / 8);
  int32_t button_y = h - button_h - pad;
  int32_t hint_y = button_y - line - pad;

  s.grid = word_grid_create(s.screen, s.rows, s.count, w - 2 * pad,
                            hint_y - top - pad, open_compare);
  if (!s.grid) {
    dialog_show_error_timeout("Not enough memory", s.return_callback, 0);
    return;
  }
  lv_obj_set_pos(s.grid, pad, top);
  s.hint = centred_label(s.screen, theme_font_small(), hint_y);

  int32_t unit = (w - 4 * pad) / 4;
  add_button("Order", false, pad, button_y, unit, button_h, order_cb);
  add_button("Check rows", true, 2 * pad + unit, button_y, 2 * unit, button_h,
             compare_cb);
  s.use_button = add_button(LV_SYMBOL_OK, true, 3 * pad + 3 * unit, button_y,
                            unit, button_h, use_cb);
  refresh_review();
}

// --- Page ----------------------------------------------------------------

static void start_reading(photo_t photo) {
  s.photo = photo;
  s.reading = true;
  s.progress =
      dialog_show_progress("Metal Plate", "Reading...", DIALOG_STYLE_OVERLAY);
  s.detect_done = false;
  s.detect_ok = false;
  if (!worker_task_start("seed_plate", DETECT_STACK_BYTES, detect_worker,
                         &s.detect_done))
    s.detect_done = true;
}

static void finish_reading(void) {
  worker_task_wait();
  s.reading = false;
  ui_delete_obj(&s.progress);
  if (!s.detect_ok) {
    dialog_show_error_timeout("No plate found.\nGet all of its squares in "
                              "view, close and evenly lit.",
                              show_camera, 0);
    return;
  }
  bool sure = find_reading();
  bool marks = false;
  for (size_t i = 0; i < s.count; i++)
    marks |= s.rows[i].number != 0;
  if (!marks) {
    dialog_show_error_timeout("No marks found.\nThey must be clearly larger "
                              "than the plate's own dots.",
                              show_camera, 0);
    return;
  }
  show_review();
  if (!sure)
    dialog_show_message("Check the order",
                        "The words also make sense in another order. Compare "
                        "row 1 and the column numbers with the plate. Order "
                        "shows the other ways to read it.");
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
  secure_memzero(&s.plate, sizeof(s.plate));
  secure_memzero(s.rows, sizeof(s.rows));
  s.count = 0;
  if (!photo_capture_start(s.screen, "Metal Plate",
                           "Get all squares in view, tap to capture",
                           start_reading, s.return_callback))
    dialog_show_error_timeout("Failed to start camera", s.return_callback, 0);
}

static void create_page(lv_obj_t *parent, void (*reorder_cb)(void),
                        void (*success_cb)(void),
                        mnemonic_editor_select_cb_t select_cb,
                        const char *label) {
  session_cleanup_register(plate_scan_page_destroy);
  if (!parent)
    return;
  secure_memzero(&s, sizeof(s));
  s.return_callback = reorder_cb;
  s.success_callback = success_cb;
  s.select_callback = select_cb;
  s.action_label = label;
  s.screen = theme_create_page_container(parent);
  s.timer = lv_timer_create(timer_cb, UI_TIMER_MS, NULL);
  show_camera();
}

void plate_scan_page_create(lv_obj_t *parent, void (*reorder_cb)(void),
                            void (*success_cb)(void)) {
  create_page(parent, reorder_cb, success_cb, NULL, NULL);
}

void plate_scan_page_create_for_selection(lv_obj_t *parent,
                                          void (*reorder_cb)(void),
                                          mnemonic_editor_select_cb_t select_cb,
                                          const char *action_label) {
  if (select_cb)
    create_page(parent, reorder_cb, NULL, select_cb, action_label);
}

void plate_scan_page_show(void) { ui_show(s.screen); }

void plate_scan_page_hide(void) { ui_hide(s.screen); }

void plate_scan_page_destroy(void) {
  session_cleanup_unregister(plate_scan_page_destroy);
  if (s.timer) {
    lv_timer_delete(s.timer);
    s.timer = NULL;
  }
  // The worker reads the photo and writes the plate.
  worker_task_wait();
  bool locked = bsp_display_lock(1000);
  ui_delete_obj(&s.progress);
  ui_delete_obj(&s.screen);
  if (locked)
    bsp_display_unlock();
  photo_capture_stop();
  photo_free(&s.photo);
  SECURE_FREE_BUFFER(s.compare.pixels, s.compare.bytes);
  secure_memzero(&s, sizeof(s));
}
