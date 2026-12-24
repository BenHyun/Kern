/* Drive the dice pages as a user does, with a rendered photo as the camera:
 * scan, fix a die, remove one, add one, go through them one by one, accept,
 * generate. Public test data. */
#include "pages/new_mnemonic/dice_scan.h"
#include "core/crypto_init.h"
#include "core/dice_mnemonic.h"
#include "esp_lvgl_port.h"
#include "pages/new_mnemonic/dice_rolls.h"
#include "sim_video.h"
#include "ui/theme.h"
#include "ui/theme_widgets.h"
#include "video/video.h"
#include <assert.h>
#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { KEY_TRASH = 6, KEY_EYE, KEY_OK, KEY_SCAN = 7, KEY_DONE = 8 };
enum { KEY_PREVIOUS = 6, KEY_DISCARD, KEY_NEXT };

static unsigned returns;
static lv_point_t touch_point;
static bool touching;

static void returned(void) { ++returns; }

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

/* The largest image on the page is the photo. */
static void largest_image(lv_obj_t *root, lv_obj_t **best) {
  if (lv_obj_check_type(root, &lv_image_class) &&
      !lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN) &&
      lv_obj_has_flag(root, LV_OBJ_FLAG_CLICKABLE) &&
      (!*best || lv_obj_get_width(root) > lv_obj_get_width(*best)))
    *best = root;
  for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++)
    largest_image(lv_obj_get_child(root, i), best);
}

static void tap_photo(float x, float y) {
  lv_obj_t *photo = NULL;
  largest_image(lv_screen_active(), &photo);
  assert(photo);
  uint32_t side = app_video_ppa_snap_crop(800, (uint32_t)theme_min_dim());
  float margin = (800.0f - (float)side) / 2.0f;
  float k = (float)lv_obj_get_width(photo) / (float)side;
  lv_area_t area;
  lv_obj_get_coords(photo, &area);
  tap(area.x1 + (int32_t)((x - margin) * k),
      area.y1 + (int32_t)((y - margin) * k));
}

static void find_rolls(lv_obj_t *root, char **text) {
  if (lv_obj_check_type(root, &lv_label_class)) {
    char *candidate = lv_label_get_text(root);
    size_t digits = strspn(candidate, "123456");
    if (digits && candidate[digits] == '_')
      *text = candidate;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++)
    find_rolls(lv_obj_get_child(root, i), text);
}

static void scan(void) {
  press(KEY_SCAN);
  wait_for("Scan Dice");
  run_timers(300);
  tap(theme_screen_width() / 2, theme_screen_height() / 2);
  wait_for("50 dice");
}

static bool filled(uint32_t key) {
  return lv_buttonmatrix_has_button_ctrl(keypad(), key,
                                         LV_BUTTONMATRIX_CTRL_CHECKED);
}

/* The value the page shows for the die being compared. */
static unsigned compared(unsigned number, unsigned count) {
  char text[32];
  snprintf(text, sizeof(text), "Die %u of %u", number, count);
  assert(label(text));
  for (unsigned v = 1; v <= 6; v++) {
    snprintf(text, sizeof(text), "Reads %u", v);
    if (label(text)) {
      for (unsigned k = 1; k <= 6; k++)
        assert(filled(k - 1) == (k == v));
      return v;
    }
  }
  assert(label("Pick its value"));
  return 0;
}

static void compare_button(void) {
  click(theme_is_landscape() ? "Check one by one" : "Check\none by\none");
}

int main(int argc, char *argv[]) {
  assert(argc == 5);
  const char *photo = argv[1], *truth = argv[2];
  int width = atoi(argv[3]), height = atoi(argv[4]);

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
  sim_video_set_qr_image(photo);
  assert(app_video_init_once(NULL) == ESP_OK);

  float x[50], y[50];
  unsigned value[50];
  FILE *file = fopen(truth, "r");
  assert(file);
  for (int i = 0; i < 50; i++)
    assert(fscanf(file, "%f %f %u", &x[i], &y[i], &value[i]) == 3);
  fclose(file);

  dice_rolls_page_create(lv_screen_active(), returned);
  dice_rolls_page_show();
  run_timers(50);
  lv_obj_t *menu = label("12 Words");
  assert(menu);
  lv_obj_send_event(lv_obj_get_parent(menu), LV_EVENT_CLICKED, NULL);
  run_timers(50);
  assert(!enabled(KEY_DONE));

  /* Leaving the camera adds nothing. */
  press(KEY_SCAN);
  wait_for("Scan Dice");
  click(LV_SYMBOL_LEFT);
  wait_for("12 Words - 0/50 rolls");

  scan();
  assert(!enabled(0) && !enabled(KEY_TRASH) && enabled(KEY_OK));
  /* Go through the dice one by one: every value turns up once, a correction
   * stays put until the next key, and leaving loses neither it nor the place. */
  compare_button();
  assert(!enabled(KEY_PREVIOUS));
  unsigned first = compared(1, 50);
  press(first % 6);
  assert(compared(1, 50) == first % 6 + 1);
  press(first - 1);
  int seen[7] = {0};
  for (unsigned i = 1; i <= 10; i++) {
    seen[compared(i, 50)]++;
    press(KEY_NEXT);
  }
  press(KEY_PREVIOUS);
  compared(10, 50);
  click(LV_SYMBOL_LEFT);
  wait_for("10 of 50 checked");
  compare_button();
  for (unsigned i = 11; i <= 50; i++) {
    seen[compared(i, 50)]++;
    press(KEY_NEXT);
  }
  for (int i = 0; i < 50; i++)
    seen[value[i]]--;
  for (int i = 0; i < 7; i++)
    assert(seen[i] == 0);
  /* The last one leads to the question that accepts them all. */
  click("No");
  assert(label("50 of 50 checked"));

  /* Give a die another value, then its own back. */
  char reads[16];
  tap_photo(x[7], y[7]);
  snprintf(reads, sizeof(reads), "Reads %u", value[7]);
  assert(label(reads));
  press(value[7] % 6);
  tap_photo(x[7], y[7]);
  snprintf(reads, sizeof(reads), "Reads %u", value[7] % 6 + 1);
  assert(label(reads));
  press(value[7] - 1);
  /* Remove a die: accepting stays possible. Add it back: it must be given a
   * value first. */
  tap_photo(x[20], y[20]);
  press(KEY_TRASH);
  assert(label("49 dice") && enabled(KEY_OK));
  tap_photo(x[20], y[20]);
  assert(label("50 dice") && label("Pick its value") && !enabled(KEY_OK));
  press(value[20] - 1);
  assert(enabled(KEY_OK));
  press(KEY_EYE);
  press(KEY_EYE);

  /* Remove the last die, which closes the page, and put it back. */
  compare_button();
  for (unsigned i = 1; i < 50; i++)
    press(KEY_NEXT);
  unsigned last = compared(50, 50);
  press(KEY_DISCARD);
  click("No");
  assert(compared(50, 50) == last);
  press(KEY_DISCARD);
  click("Yes");
  assert(label("49 dice"));
  for (int i = 0; i < 50 && label("49 dice"); i++) {
    if (value[i] != last)
      continue;
    tap_photo(x[i], y[i]);
    tap_photo(60.0f, 60.0f); /* No die there: lets go */
  }
  assert(label("50 dice"));
  /* A die without a value holds up the next key. */
  compare_button();
  assert(compared(50, 50) == 0 && !enabled(KEY_NEXT));
  press(last - 1);
  press(KEY_NEXT);
  click("Yes");
  wait_for("12 Words - 50/50 rolls");
  assert(enabled(KEY_DONE));

  /* The page shows the rolls it will hash, then a cursor. */
  char *shown = NULL;
  find_rolls(lv_screen_active(), &shown);
  assert(shown && strlen(shown) == 51);
  char rolls[51];
  memcpy(rolls, shown, 50);
  rolls[50] = '\0';
  int balance[7] = {0};
  for (int i = 0; i < 50; i++) {
    balance[value[i]]++;
    balance[rolls[i] - '0']--;
  }
  for (int i = 0; i < 7; i++)
    assert(balance[i] == 0);

  press(KEY_DONE);
  click("Yes");
  assert(returns == 1);
  char *mnemonic = dice_rolls_get_completed_mnemonic();
  char *expected = NULL;
  assert(dice_mnemonic_from_rolls(rolls, 50, 12, &expected));
  assert(mnemonic && !strcmp(mnemonic, expected));
  free(mnemonic);
  free(expected);
  dice_rolls_page_destroy();

  /* A second photo of the same throw is noticed. */
  dice_rolls_page_create(lv_screen_active(), returned);
  dice_rolls_page_show();
  run_timers(50);
  click("24 Words");
  for (int i = 0; i < 2; i++) {
    scan();
    press(KEY_OK);
    click("Yes");
    wait_for(i ? "24 Words - 100/99 rolls" : "24 Words - 50/99 rolls");
    assert(!!label("Same dice?") == (i == 1));
  }
  click("OK");

  /* Tearing down mid-scan, as a session lock does, is safe at any point. */
  for (uint32_t ms = 0; ms < 200; ms += 10) {
    press(KEY_SCAN);
    wait_for("Scan Dice");
    run_timers(60);
    touch_point = (lv_point_t){width / 2, height / 2};
    touching = true;
    run_timers(40);
    touching = false;
    run_timers(ms);
    dice_scan_page_destroy();
    lv_obj_clean(lv_layer_top());
    dice_rolls_page_show();
    run_timers(50);
  }
  dice_rolls_page_destroy();
  puts("dice scan: ok");
  return 0;
}
