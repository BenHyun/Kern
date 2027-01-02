/* Erases a made-up SD card by touch, and what happens when that fails. */
#include "drive.h"
#include "pages/login/login_settings.h"
#include "pages/settings/erase_sd_page.h"
#include "sd_card.h"
#include "sim_sdcard.h"
#include "utils/session_cleanup.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef SHOT
#define SHOT(name) ((void)0)
#endif

#define WARNING_TEXT "EVERYTHING on this SD card will be erased!"

static bool left;
static char root[] = "/tmp/kern_erase_sd_XXXXXX";
static char outside[] = "/tmp/kern_outside_XXXXXX";

static void returned(void) {
  erase_sd_page_destroy();
  left = true;
}

static void settings_returned(void) {}

static bool in_card(const char *name) {
  char path[256];
  snprintf(path, sizeof(path), "%s/%s", root, name);
  return access(path, F_OK) == 0;
}

static void put(const char *name) {
  assert(sd_card_init() == ESP_OK);
  char path[256];
  snprintf(path, sizeof(path), "%s/%s", SD_CARD_MOUNT_POINT, name);
  assert(sd_card_write_file(path, (const uint8_t *)"made up", 7) == ESP_OK);
}

static void fill_card(void) {
  put("photo.jpg");
  put(".hidden");
  put("kern/mnemonics/wallet.kef");
}

static bool card_is_full(void) {
  return in_card("photo.jpg") && in_card(".hidden") &&
         in_card("kern/mnemonics/wallet.kef");
}

static void open_page(void) {
  left = false;
  erase_sd_page_create(lv_screen_active(), returned);
}

int main(int argc, char **argv) {
  assert(argc == 3);
  drive_init(atoi(argv[1]), atoi(argv[2]));
  assert(mkdtemp(root));
  int fd = mkstemp(outside);
  assert(fd >= 0);
  close(fd);
  sim_sdcard_set_data_dir(root);
  fill_card();
  char link[256];
  snprintf(link, sizeof(link), "%s/link", root);
  assert(symlink(outside, link) == 0);

  /* No card, then one. Cancel leaves it as it was. */
  sim_sdcard_set_erase(SIM_SDCARD_ABSENT);
  open_page();
  wait_for("No SD card");
  SHOT("no_card");
  sim_sdcard_set_erase(SIM_SDCARD_ERASES);
  click("Try again");
  wait_for(WARNING_TEXT);
  SHOT("warning");

  /* The warning blinks */
  lv_obj_t *box = lv_obj_get_parent(label(WARNING_TEXT));
  int changes = 0;
  lv_opa_t last = lv_obj_get_style_opa(box, LV_PART_MAIN);
  for (int i = 0; i < 300; i++) {
    run_timers(10);
    lv_opa_t now = lv_obj_get_style_opa(box, LV_PART_MAIN);
    if (now != last && ++changes == 1)
      SHOT("blink");
    last = now;
  }
  assert(changes >= 4 && changes <= 7);
  click("Cancel");
  run_timers(50);
  assert(left && card_is_full());

  /* Erased, with nothing outside the card touched */
  open_page();
  wait_for(WARNING_TEXT);
  click("Erase all");
  wait_for("Stop");
  run_timers(150);
  SHOT("erasing");
  wait_for("SD card erased");
  SHOT("erased");
  assert(!in_card("photo.jpg") && !in_card(".hidden") && !in_card("link") &&
         !in_card("kern/mnemonics/wallet.kef"));
  assert(access(outside, F_OK) == 0);
  click("OK");
  run_timers(50);
  assert(left);

  /* Overwritten instead, and stopped */
  fill_card();
  sim_sdcard_set_erase(SIM_SDCARD_OVERWRITES);
  open_page();
  wait_for(WARNING_TEXT);
  click("Erase all");
  wait_for("Stop");
  run_timers(1000);
  SHOT("overwriting");
  click("Stop");
  wait_for("Stopped");
  SHOT("stopped");
  assert(card_is_full());

  /* Tried again with a card that fails */
  sim_sdcard_set_erase(SIM_SDCARD_FAILS);
  click("Try again");
  wait_for(WARNING_TEXT);
  click("Erase all");
  wait_for("The card could not be erased");
  SHOT("failed");

  /* A lock in the middle stops it */
  sim_sdcard_set_erase(SIM_SDCARD_ERASES);
  click("Try again");
  wait_for(WARNING_TEXT);
  click("Erase all");
  wait_for("Stop");
  session_cleanup_run();
  assert(card_is_full());

  /* From the menu */
  login_settings_page_create(lv_screen_active(), settings_returned);
  login_settings_page_show();
  SHOT("menu");
  click("Erase SD Card");
  wait_for(WARNING_TEXT);
  click("Cancel");
  wait_for("Self Test");
  login_settings_page_destroy();
  session_cleanup_run();

  assert(sd_card_erase_all(&(sd_card_erase_progress_t){0}) == ESP_OK);
  char command[64];
  snprintf(command, sizeof(command), "%s/kern/mnemonics", root);
  rmdir(command);
  snprintf(command, sizeof(command), "%s/kern/descriptors", root);
  rmdir(command);
  snprintf(command, sizeof(command), "%s/kern", root);
  rmdir(command);
  rmdir(root);
  unlink(outside);
  puts("Erase SD card page: OK");
  fflush(stdout);
  _Exit(0);
}
