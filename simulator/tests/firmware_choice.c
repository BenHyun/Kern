/* A board shared with Goldfish: the choice comes after the calculator and the
 * PIN, not before, and not at all without Goldfish. */
#include "core/nvs_secure.h"
#include "core/pin.h"
#include "core/settings.h"
#include "drive.h"
#include "pages/cover.h"
#include "pages/session_lock.h"
#include "sim_dual_boot.h"
#include "sim_nvs.h"
#include <esp_app_desc.h>
#include <stdio.h>

static bool pin_page(void) {
  return find(lv_screen_active(), &lv_textarea_class, NULL) != NULL;
}

static void lock(void) {
  session_lock_now();
  run_timers(50);
  assert(!label("Choose") && !label("Goldfish"));
}

int main(int argc, char **argv) {
  assert(argc == 3);
  char dir[] = "/tmp/kern_choice_XXXXXX";
  assert(mkdtemp(dir));
  sim_nvs_set_data_dir(dir);
  drive_init(atoi(argv[1]), atoi(argv[2]));
  assert(nvs_secure_init() == ESP_OK && settings_init() == ESP_OK);
  assert(pin_init() == ESP_OK);
  settings_acknowledge_disclaimer(esp_app_get_description()->version);
  session_lock_init();

  /* On its own, Kern starts as ever. */
  session_lock_boot_gate(lv_screen_active());
  wait_for("Load Mnemonic");
  assert(!label("Choose") && !label("Switch to Goldfish"));

  sim_goldfish_installed = true;
  lock();
  session_lock_dismiss();
  wait_for("Choose");
  assert(!label("Load Mnemonic"));
  SHOT("choice");
  click("Kern");
  wait_for("Load Mnemonic");
  assert(!label("Choose") && !sim_goldfish_starts);

  /* A damaged Goldfish is not started, and Kern still can be. */
  lock();
  session_lock_dismiss();
  wait_for("Choose");
  sim_goldfish_check = ESP_FAIL;
  click("Goldfish");
  SHOT("starting");
  wait_for("OK");
  SHOT("failed");
  assert(!sim_goldfish_starts);
  click("OK");
  click("Kern");
  wait_for("Load Mnemonic");

  /* Locking during the check gives the start up. */
  lock();
  session_lock_dismiss();
  wait_for("Choose");
  sim_goldfish_check = ESP_OK;
  click("Goldfish");
  lock();
  run_timers(300);
  assert(!sim_goldfish_starts);

  /* Calculator, then PIN, then the choice. */
  assert(pin_setup("123456", 6, 3) == ESP_OK);
  assert(settings_set_cover_code(2580) == ESP_OK);
  lock();
  assert(cover_is_active());
  session_lock_dismiss();
  run_timers(50);
  assert(pin_page() && !label("Choose"));
  assert(pin_remove() == ESP_OK);
  lock();
  session_lock_dismiss();
  wait_for("Choose");
  click("Goldfish");
  for (int i = 0; i < 1000 && !sim_goldfish_starts; i++)
    run_timers(10);
  assert(sim_goldfish_starts == 1);

  /* From Kern's first menu, after asking. */
  lock();
  session_lock_dismiss();
  wait_for("Choose");
  click("Kern");
  wait_for("Switch to Goldfish");
  SHOT("menu");
  click("Switch to Goldfish");
  SHOT("ask");
  click("No");
  run_timers(300);
  assert(sim_goldfish_starts == 1);
  click("Switch to Goldfish");
  click("Yes");
  lock(); /* gives it up */
  run_timers(300);
  assert(sim_goldfish_starts == 1);
  session_lock_dismiss();
  wait_for("Choose");
  click("Kern");
  wait_for("Switch to Goldfish");
  click("Switch to Goldfish");
  click("Yes");
  for (int i = 0; i < 1000 && sim_goldfish_starts < 2; i++)
    run_timers(10);
  assert(sim_goldfish_starts == 2);
  puts("ok");
  return 0;
}
