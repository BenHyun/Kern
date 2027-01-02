/* The calculator cover as its owner and as a stranger see it: set the code,
 * start the device, open it, leave it alone. */
#include "pages/cover.h"
#include "core/nvs_secure.h"
#include "core/pin.h"
#include "core/settings.h"
#include "drive.h"
#include "pages/login/security_settings.h"
#include "pages/screensaver.h"
#include "pages/session_lock.h"
#include "sim_nvs.h"
#include "ui/session.h"
#include <stdio.h>

static bool shows(const char *text) {
  return find(lv_layer_top(), &lv_label_class, text) != NULL;
}

/* A real touch on a key of the calculator. */
static void touch_key(const char *text) {
  lv_obj_t *cover = lv_obj_get_child(lv_layer_top(), 0);
  assert(cover);
  for (uint32_t i = 0; i < lv_obj_get_child_count(cover); i++) {
    lv_obj_t *button = lv_obj_get_child(cover, i);
    if (!lv_obj_check_type(button, &lv_button_class) ||
        strcmp(lv_label_get_text(lv_obj_get_child(button, 0)), text))
      continue;
    lv_area_t area;
    lv_obj_get_coords(button, &area);
    assert(area.x1 >= 0 && area.x2 < theme_screen_width() && area.y1 >= 0 &&
           area.y2 < theme_screen_height());
    assert(lv_area_get_width(&area) >= 40 && lv_area_get_height(&area) >= 40);
    tap((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
    return;
  }
  assert(!"no such key");
}

static void type(const char *digits) {
  for (; *digits; digits++)
    touch_key((char[]){*digits, '\0'});
}

/* 1 to 9 come first on the keypad of the settings, then 0 between two keys. */
static void enter_code(const char *title, const char *digits) {
  wait_for(title);
  for (; *digits; digits++)
    press(*digits == '0' ? 10 : (uint32_t)(*digits - '1'));
  press(11);
  run_timers(100);
}

static void security_return(void) {}

static void set_code(const char *first, const char *second) {
  wait_for("Calculator Cover");
  click(label("Turn On") ? "Turn On" : "Change Code");
  SHOT("explain");
  click("Yes");
  enter_code("New Code", first);
  enter_code("Repeat Code", second);
}

static void idle(uint32_t ms) {
  lv_tick_inc(ms);
  run_timers(1100);
}

int main(int argc, char **argv) {
  assert(argc == 3);
  char dir[] = "/tmp/kern_cover_XXXXXX";
  assert(mkdtemp(dir));
  sim_nvs_set_data_dir(dir);
  drive_init(atoi(argv[1]), atoi(argv[2]));
  assert(nvs_secure_init() == ESP_OK && settings_init() == ESP_OK);
  assert(pin_init() == ESP_OK);

  /* Off until a code is set, and codes that can't be typed are refused. */
  assert(!cover_is_enabled());
  assert(settings_set_cover_code(COVER_CODE_MIN - 1) != ESP_OK);
  assert(settings_set_cover_code(COVER_CODE_MAX + 1) != ESP_OK);

  security_settings_page_create(lv_screen_active(), security_return);
  security_settings_page_show();
  click("Calculator Cover");
  SHOT("off");
  set_code("2580", "2581");
  assert(!cover_is_enabled());
  SHOT("mismatch");
  run_timers(2100);
  set_code("2580", "2580");
  assert(settings_get_cover_code() == 2580);
  SHOT("on");
  click("OK");
  SHOT("menu");
  security_settings_page_destroy();

  /* Start: a calculator, and nothing of the device under it. */
  session_lock_init();
  session_set_screensaver_timeout(0);
  session_set_timeout(0);
  assert(settings_set_session_timeout(60) == ESP_OK);
  session_lock_boot_gate(lv_screen_active());
  run_timers(50);
  assert(cover_is_active() && shows("0"));
  assert(lv_obj_get_child_count(lv_screen_active()) == 0);
  SHOT("start");

  type("12");
  touch_key("+");
  type("3");
  touch_key("\u00d7");
  type("4");
  SHOT("typing");
  touch_key("=");
  assert(shows("24"));
  type("1200");
  touch_key("\u00f7");
  type("7");
  touch_key("=");
  assert(shows("171.4285714"));
  SHOT("history");

  /* Neither a wrong code nor the right number inside a calculation opens it. */
  type("2581");
  touch_key("=");
  assert(cover_is_active() && shows("2,581"));
  type("2579");
  touch_key("+");
  type("1");
  touch_key("=");
  assert(cover_is_active() && shows("2,580"));
  touch_key("=");
  assert(cover_is_active());
  type("1");
  touch_key("+");
  type("2580");
  touch_key("=");
  assert(cover_is_active());

  /* The code does, on to the page that would have come first. */
  touch_key("C");
  type("2580");
  touch_key("=");
  assert(!cover_is_active() && lv_obj_get_child_count(lv_layer_top()) == 0);
  assert(lv_obj_get_child_count(lv_screen_active()) > 0);

  /* Left alone: it covers the page in use, which is still there after. */
  uint32_t pages = lv_obj_get_child_count(lv_screen_active());
  session_set_screensaver_timeout(30);
  idle(31000);
  assert(cover_is_active() && !screensaver_is_active());
  assert(lv_obj_get_child_count(lv_screen_active()) == pages);
  type("2580");
  touch_key("=");
  assert(!cover_is_active());
  assert(lv_obj_get_child_count(lv_screen_active()) == pages);
  /* and the session timer that came with the cover is gone. */
  session_set_screensaver_timeout(0);
  idle(61000);
  assert(!cover_is_active());

  /* Playing with the calculator does not hold the session open. */
  session_set_screensaver_timeout(30);
  idle(31000);
  assert(cover_is_active());
  for (int i = 0; i < 4; i++) {
    lv_tick_inc(20000);
    touch_key("7");
  }
  assert(cover_is_active());
  assert(lv_obj_get_child_count(lv_screen_active()) == 0);

  /* With a PIN the code leads to the PIN. */
  session_set_screensaver_timeout(0);
  assert(pin_setup("123456", 6, 3) == ESP_OK);
  touch_key("C");
  type("2580");
  touch_key("=");
  assert(!cover_is_active());
  assert(find(lv_screen_active(), &lv_textarea_class, NULL));
  SHOT("pin");
  session_lock_now();
  run_timers(50);
  assert(cover_is_active() && !screensaver_is_active());
  assert(lv_obj_get_child_count(lv_screen_active()) == 0);

  /* Off again: the lock face as before. */
  assert(settings_set_cover_code(0) == ESP_OK);
  session_lock_now();
  assert(!cover_is_active() && screensaver_is_active());

  static const char *const FILES[] = {"pin.nvs", "settings.nvs"};
  for (unsigned i = 0; i < sizeof(FILES) / sizeof(FILES[0]); i++) {
    char path[64];
    snprintf(path, sizeof(path), "%s/%s", dir, FILES[i]);
    unlink(path);
  }
  assert(rmdir(dir) == 0);
  printf("cover %sx%s: OK\n", argv[1], argv[2]);
  fflush(stdout);
  _Exit(0);
}
