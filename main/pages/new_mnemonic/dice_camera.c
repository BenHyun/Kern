// Experimental 50-dice scan, with mandatory on-device human review.
#include "dice_camera.h"
#include "../../core/dice_mnemonic.h"
#include "../../ui/dialog.h"
#include "../../ui/input_helpers.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/dice_quality.h"
#include "../../utils/dice_scan.h"
#include "../../utils/secure_mem.h"
#include "../../utils/session_cleanup.h"
#include "../capture_entropy.h"
#include <stdio.h>

static struct {
  lv_obj_t *screen;
  lv_obj_t *grid;
  lv_obj_t *keypad;
  lv_obj_t *status;
  lv_obj_t *generate;
  void (*return_callback)(void);
  char *completed_mnemonic;
  char rolls[DICE_SCAN_COUNT + 1];
  char labels[DICE_SCAN_COUNT][2];
  const char *map[DICE_SCAN_COUNT + DICE_SCAN_ROWS];
  int selected;
} s;

static const char *key_map[] = {"1", "2", "3", "4", "5", "6", ""};

static void return_to_menu(void) {
  if (s.return_callback)
    s.return_callback();
}

static void back_cb(lv_event_t *e) {
  (void)e;
  return_to_menu();
}

static void refresh_review(void) {
  unsigned unknown = 0;
  for (unsigned i = 0; i < DICE_SCAN_COUNT; ++i) {
    s.labels[i][0] = s.rolls[i];
    if (s.rolls[i] < '1' || s.rolls[i] > '6')
      ++unknown;
    lv_btnmatrix_clear_btn_ctrl(s.grid, i, LV_BTNMATRIX_CTRL_CHECKED);
  }
  if (s.selected >= 0) {
    lv_btnmatrix_set_btn_ctrl(s.grid, (unsigned)s.selected,
                              LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_clear_state(s.keypad, LV_STATE_DISABLED);
  } else {
    lv_obj_add_state(s.keypad, LV_STATE_DISABLED);
  }
  lv_obj_invalidate(s.grid);

  char status[64];
  if (s.selected >= 0)
    snprintf(status, sizeof(status), "R%d C%d selected | %u unknown",
             s.selected / DICE_SCAN_COLS + 1,
             s.selected % DICE_SCAN_COLS + 1, unknown);
  else
    snprintf(status, sizeof(status), "%u unknown | Tap a die to edit", unknown);
  lv_label_set_text(s.status, status);
  if (unknown)
    lv_obj_add_state(s.generate, LV_STATE_DISABLED);
  else
    lv_obj_clear_state(s.generate, LV_STATE_DISABLED);
}

static void select_cb(lv_event_t *e) {
  (void)e;
  uint32_t id = lv_btnmatrix_get_selected_btn(s.grid);
  if (id < DICE_SCAN_COUNT) {
    s.selected = (int)id;
    refresh_review();
  }
}

static void correct_cb(lv_event_t *e) {
  (void)e;
  uint32_t id = lv_btnmatrix_get_selected_btn(s.keypad);
  if (s.selected < 0 || s.selected >= DICE_SCAN_COUNT || id >= 6)
    return;
  s.rolls[s.selected] = (char)('1' + id);
  s.selected = -1;
  refresh_review();
}

static void generate_confirmed(bool confirmed, void *user_data) {
  (void)user_data;
  if (!confirmed || !s.screen)
    return;
  char *mnemonic = NULL;
  if (!dice_mnemonic_from_rolls(s.rolls, DICE_SCAN_COUNT, 12, &mnemonic)) {
    SECURE_FREE_STRING(mnemonic);
    dialog_show_error_timeout("Failed to generate mnemonic", NULL, 0);
    return;
  }
  SECURE_FREE_STRING(s.completed_mnemonic);
  s.completed_mnemonic = mnemonic;
  return_to_menu();
}

static void generate_cb(lv_event_t *e) {
  (void)e;
  dice_quality_result_t quality;
  if (!dice_quality_analyze_d6(s.rolls, DICE_SCAN_COUNT, DICE_SCAN_COUNT,
                               128, &quality)) {
    dialog_show_error_timeout("Resolve every unknown die first", NULL, 0);
    return;
  }
  // Same quality checks as manual dice entry. They are heuristic only;
  // selecting a different sample solely to balance its histogram biases it.
  if (quality.low_estimated_entropy || quality.pattern_detected) {
    dialog_show_danger_confirm(
        "Dice quality warning (estimate only).\n"
        "Have you checked ALL 50 faces against real, fairly rolled dice?\n"
        "Generate 12 words?",
        generate_confirmed, NULL, DIALOG_STYLE_OVERLAY);
  } else {
    dialog_show_confirm(
        "Have you checked ALL 50 faces against real, fairly rolled dice?\n"
        "Generate 12 words?",
        generate_confirmed, NULL, DIALOG_STYLE_OVERLAY);
  }
  secure_memzero(&quality, sizeof(quality));
}

static void show_review(void) {
  s.selected = -1;
  size_t m = 0;
  for (unsigned i = 0; i < DICE_SCAN_COUNT; ++i) {
    s.labels[i][0] = s.rolls[i];
    s.labels[i][1] = '\0';
    s.map[m++] = s.labels[i];
    if ((i + 1) % DICE_SCAN_COLS == 0 && i + 1 < DICE_SCAN_COUNT)
      s.map[m++] = "\n";
  }
  s.map[m] = "";

  theme_create_page_title(s.screen, "Review 50 Dice");
  ui_create_back_button(s.screen, back_cb);
  int h = theme_screen_height();

  s.grid = lv_btnmatrix_create(s.screen);
  lv_btnmatrix_set_map(s.grid, s.map);
  lv_obj_set_size(s.grid, LV_PCT(99), h * 40 / 100);
  lv_obj_align(s.grid, LV_ALIGN_TOP_MID, 0, h * 16 / 100);
  theme_apply_btnmatrix(s.grid);
  lv_obj_set_style_text_font(s.grid, theme_font_small(), LV_PART_ITEMS);
  lv_obj_set_style_pad_all(s.grid, 2, LV_PART_MAIN);
  lv_obj_set_style_pad_row(s.grid, 2, LV_PART_MAIN);
  lv_obj_set_style_pad_column(s.grid, 2, LV_PART_MAIN);
  lv_obj_add_event_cb(s.grid, select_cb, LV_EVENT_VALUE_CHANGED, NULL);

  s.status = theme_create_label(s.screen, "", true);
  lv_obj_set_style_text_font(s.status, theme_font_small(), 0);
  lv_obj_set_width(s.status, LV_PCT(96));
  lv_label_set_long_mode(s.status, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s.status, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s.status, LV_ALIGN_TOP_MID, 0, h * 58 / 100);

  s.keypad = lv_btnmatrix_create(s.screen);
  lv_btnmatrix_set_map(s.keypad, key_map);
  lv_obj_set_size(s.keypad, LV_PCT(95), h * 15 / 100);
  lv_obj_align(s.keypad, LV_ALIGN_TOP_MID, 0, h * 67 / 100);
  theme_apply_btnmatrix(s.keypad);
  lv_obj_add_event_cb(s.keypad, correct_cb, LV_EVENT_VALUE_CHANGED, NULL);

  s.generate = theme_create_button(s.screen, "Generate 12 words", true);
  lv_obj_set_size(s.generate, LV_PCT(90), h * 12 / 100);
  lv_obj_align(s.generate, LV_ALIGN_BOTTOM_MID, 0, -h * 2 / 100);
  lv_obj_add_event_cb(s.generate, generate_cb, LV_EVENT_CLICKED, NULL);
  refresh_review();
  ui_show(s.screen);
}

static void return_from_capture(void) {
  bool captured = capture_dice_get_rolls(s.rolls);
  capture_entropy_page_destroy();
  if (captured) {
    show_review();
  } else {
    return_to_menu();
  }
}

void dice_camera_page_create(lv_obj_t *parent, void (*return_cb)(void)) {
  if (!parent)
    return;
  dice_camera_page_destroy();
  session_cleanup_register(dice_camera_page_destroy);
  s.return_callback = return_cb;
  s.screen = theme_create_page_container(parent);
  ui_hide(s.screen);
  capture_dice_page_create(lv_screen_active(), return_from_capture);
  capture_entropy_page_show();
}

void dice_camera_page_destroy(void) {
  session_cleanup_unregister(dice_camera_page_destroy);
  ui_delete_obj(&s.screen);
  SECURE_FREE_STRING(s.completed_mnemonic);
  secure_memzero(&s, sizeof(s));
}

char *dice_camera_get_completed_mnemonic(void) {
  char *result = s.completed_mnemonic;
  s.completed_mnemonic = NULL;
  return result;
}
