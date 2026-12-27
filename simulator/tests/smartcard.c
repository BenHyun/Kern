/* Saves, loads and erases mnemonics on a pretend smart card, by touch. */
#include "core/key.h"
#include "drive.h"
#include "pages/home/backup/backup_menu.h"
#include "pages/load_mnemonic/load_menu.h"
#include "pages/shared/smartcard_page.h"
#include "platform/ccid_sim/ccid_sim.h"
#include "platform/ccid_sim/fake_card.h"
#include "platform/ccid_sim/fake_manager.h"
#include "smartcard/seedkeeper_install.h"
#include "ui/nav.h"
#include "utils/session_cleanup.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* A published BIP39 test vector */
#define WORDS                                                                  \
  "legal winner thank year wave sausage worth useful legal winner thank "      \
  "yellow"

#define BLANK                                                                  \
  "This card has no SeedKeeper on it.\nInstall it from the SD card?\nOnly do " \
  "this with an EMPTY JavaCard. A bank or ID card could be damaged."

void sim_sdcard_set_data_dir(const char *dir);

static char selected[256];
static bool left;

static void returned(void) {
  smartcard_page_destroy();
  left = true;
}

static bool select_mnemonic(const char *mnemonic, void (*retry_cb)(void)) {
  (void)retry_cb;
  snprintf(selected, sizeof(selected), "%s", mnemonic);
  smartcard_page_destroy();
  return true;
}

static void pass_text_guide(void) {
  wait_for("Tap to continue");
  tap(theme_screen_width() / 2, theme_screen_height() / 2);
  assert(!label("Tap to continue"));
}

static void type_pin(const char *title, const char *pin) {
  wait_for(title);
  lv_obj_t *field = find(lv_screen_active(), &lv_textarea_class, NULL);
  lv_obj_t *keyboard = find(lv_screen_active(), &lv_keyboard_class, NULL);
  assert(field && keyboard);
  lv_textarea_set_text(field, pin);
  lv_obj_send_event(keyboard, LV_EVENT_READY, NULL);
  run_timers(50);
}

static void wait_ok(const char *text) {
  wait_for(text);
  click("OK");
}

static void back(void) {
  tap(theme_corner_button_width() / 2 + theme_small_padding(),
      theme_corner_button_height() / 2 + theme_small_padding());
}

static void trash(void) {
  lv_obj_t *icon = label(LV_SYMBOL_TRASH);
  assert(icon);
  lv_obj_send_event(lv_obj_get_parent(icon), LV_EVENT_CLICKED, NULL);
  run_timers(50);
}

/* The applet is not part of Kern. With its file in KERN_SEEDKEEPER_CAP, the
 * test installs it; without, only what comes before is looked at. */
static void install_applet(const char *cap) {
  char dir[] = "/tmp/kern_sd_XXXXXX", path[64];
  assert(mkdtemp(dir));
  sim_sdcard_set_data_dir(dir);
  wait_for(BLANK);
  SHOT("blank");
  click("Yes");
  wait_ok("Put the file " SEEDKEEPER_FILE
          " on the SD card, and the SD card into Kern.\nIt is "
          "at " SEEDKEEPER_FILE_URL ".");
  wait_for(BLANK);

  /* As long as the real one, but another */
  snprintf(path, sizeof(path), "%s/other.cap", dir);
  FILE *f = fopen(path, "wb");
  assert(f && !fseek(f, SEEDKEEPER_FILE_SIZE - 1, SEEK_SET));
  assert(fputc(0, f) == 0 && !fclose(f));
  click("Yes");
  wait_for("OK");
  SHOT("no_file");
  click("OK");
  wait_for(BLANK);

  if (cap) {
    static uint8_t data[SEEDKEEPER_FILE_SIZE];
    FILE *in = fopen(cap, "rb");
    assert(in && fread(data, 1, sizeof(data), in) == sizeof(data));
    fclose(in);
    snprintf(path, sizeof(path), "%s/SeedKeeper-v0.2-0.1 (1).CAP", dir);
    f = fopen(path, "wb");
    assert(f && fwrite(data, 1, sizeof(data), f) == sizeof(data));
    fclose(f);

    /* Its keys are not the usual ones: no second time */
    static const char message[] =
        "CDKenc : 00112233445566778899AABBCCDDEEFF\r\n"
        "CDKmac : 0F1E2D3C4B5A69788796A5B4C3D2E1F0\r\nSCP02\r\n";
    assert(card_keys_read((const uint8_t *)message, strlen(message),
                          &fake_manager.keys));
    fake_manager.scp = 2;
    click("Yes");
    wait_for("Install with the usual keys?\n40414243 44454647\n48494A4B "
             "4C4D4E4F");
    SHOT("usual_keys");
    click("Yes");
    wait_for("OK");
    SHOT("other_keys");
    left = false;
    click("OK");
    assert(left && !fake_manager.authenticated);

    /* With a file of keys, first a bad one */
    char keys[64];
    snprintf(keys, sizeof(keys), "%s/Card-Keys.txt", dir);
    f = fopen(keys, "wb");
    assert(f && fputs("enc 0011", f) >= 0 && !fclose(f));
    smartcard_page_create_for_backup(lv_screen_active(), returned);
    pass_text_guide();
    wait_for(BLANK);
    click("Yes");
    wait_for("OK");
    SHOT("bad_keys");
    assert(!fake_manager.authenticated);
    click("OK");
    f = fopen(keys, "wb");
    assert(f && fputs(message, f) >= 0 && !fclose(f));
    wait_for(BLANK);
    click("Yes");
    wait_for("Install with the keys from the SD card?\nENC:\n00112233 "
             "44556677\n8899AABB CCDDEEFF\nMAC:\n0F1E2D3C 4B5A6978\n8796A5B4 "
             "C3D2E1F0");
    SHOT("keys");
    click("Yes");
    run_timers(100);
    SHOT("installing");
    unlink(keys);
    unlink(path);
  } else {
    left = false;
    click("No");
    assert(left);
    fake_card_new(true);
    smartcard_page_create_for_backup(lv_screen_active(), returned);
    pass_text_guide();
  }
  snprintf(path, sizeof(path), "%s/other.cap", dir);
  unlink(path);
  static const char *const made[] = {"/kern/descriptors", "/kern/mnemonics",
                                     "/kern", ""};
  for (size_t i = 0; i < sizeof(made) / sizeof(made[0]); i++) {
    snprintf(path, sizeof(path), "%s%s", dir, made[i]);
    rmdir(path);
  }
  sim_sdcard_set_data_dir(NULL);
}

int main(int argc, char *argv[]) {
  assert(argc == 3);
  drive_init(atoi(argv[1]), atoi(argv[2]));
  assert(key_load_from_mnemonic(WORDS, NULL, false));
  char hex[9], name[32], save[40], text[96];
  assert(key_get_fingerprint_hex(hex));
  snprintf(name, sizeof(name), "Kern %s", hex);
  snprintf(save, sizeof(save), "Save %s", name);

  /* From nothing on the port to a new card, one thing at a time */
  ccid_sim.absent = true;
  smartcard_page_create_for_backup(lv_screen_active(), returned);
  run_timers(100);
  SHOT("guide");
  pass_text_guide();
  wait_for("Plug the card reader into the other USB port.");
  SHOT("no_reader");
  ccid_sim.absent = false;
  ccid_sim.other = true;
  wait_for("This USB device is not a smart card reader.");
  ccid_sim.other = false;
  ccid_sim.empty = true;
  wait_for("Reader found. Put the card in.");
  fake_card_new(false);
  ccid_sim.empty = false;
  install_applet(getenv("KERN_SEEDKEEPER_CAP"));

  wait_ok("This card is new. Choose a PIN for it.\nAfter 5 wrong PINs in a "
          "row, the card locks.");
  SHOT("new_pin");
  type_pin("New Card PIN", "123");
  wait_ok("A PIN has 4 to 16 characters.");
  type_pin("New Card PIN", "1234");
  type_pin("Repeat the PIN", "1235");
  wait_ok("The two PINs differ. Choose one again.");
  type_pin("New Card PIN", "1234");
  type_pin("Repeat the PIN", "1234");
  wait_for(save);
  SHOT("empty_card");
  click(save);
  wait_for("Saved");
  SHOT("saved");
  click("OK");
  assert(left);

  /* Saving again finds it there, a wrong PIN counts */
  left = false;
  smartcard_page_create_for_backup(lv_screen_active(), returned);
  pass_text_guide();
  type_pin("Card PIN", "9999");
  wait_for("Wrong PIN. 4 tries left.");
  SHOT("wrong_pin");
  click("OK");
  type_pin("Card PIN", "1234");
  wait_for(save);
  assert(label(name));
  click(save);
  snprintf(text, sizeof(text),
           "\"%s\" is already on the card.\nSave another copy?", name);
  wait_for(text);
  SHOT("again");
  click("No");
  back();
  assert(left);

  /* Another card, chosen for something else than loading a key */
  smartcard_page_create_for_selection(lv_screen_active(), returned,
                                      select_mnemonic);
  pass_text_guide();
  type_pin("Card PIN", "1234");
  wait_for(name);
  SHOT("load");
  click(name);
  for (int i = 0; i < 1000 && !selected[0]; i++)
    run_timers(10);
  assert(!strcmp(selected, WORDS));

  /* The reader is pulled out under way */
  smartcard_page_create_for_selection(lv_screen_active(), returned,
                                      select_mnemonic);
  pass_text_guide();
  wait_for("Card PIN");
  ccid_sim.absent = true;
  type_pin("Card PIN", "1234");
  wait_ok("Plug the card reader into the other USB port.");
  ccid_sim.absent = false;

  /* Erase it */
  type_pin("Card PIN", "1234");
  wait_for(name);
  trash();
  snprintf(text, sizeof(text), "Erase \"%s\" from the card?", name);
  wait_for(text);
  SHOT("erase");
  click("No");
  assert(label(name));
  trash();
  click("Yes");
  wait_for("No mnemonic on this card");

  /* Session lock at any moment */
  session_cleanup_run();
  run_timers(100);
  assert(!label("Smart Card"));

  /* PIN lost: use up every try */
  smartcard_page_create_for_backup(lv_screen_active(), returned);
  pass_text_guide();
  wait_for("Card PIN");
  click("Forgot?");
  wait_for("Without the PIN, the card can only be erased, with EVERYTHING on "
           "it.\nErase it?");
  SHOT("forgot");
  click("Yes");
  wait_ok("The card is empty. It can be set up again.");
  wait_ok("This card is new. Choose a PIN for it.\nAfter 5 wrong PINs in a "
          "row, the card locks.");
  type_pin("New Card PIN", "4321");
  type_pin("Repeat the PIN", "4321");
  wait_for(save);
  click(save);
  wait_ok("Saved");

  /* Locked by wrong PINs */
  smartcard_page_create_for_backup(lv_screen_active(), returned);
  pass_text_guide();
  for (int i = 4; i > 0; i--) {
    type_pin("Card PIN", "0000");
    snprintf(text, sizeof(text), "Wrong PIN. %d %s left.", i,
             i == 1 ? "try" : "tries");
    wait_ok(text);
  }
  type_pin("Card PIN", "0000");
  wait_for("This card is locked after too many wrong PINs.\nErase it, with "
           "EVERYTHING on it, to use it again?");
  left = false;
  click("No");
  assert(left);

  /* Leaving while it looks for a reader */
  ccid_sim.absent = true;
  smartcard_page_create_for_backup(lv_screen_active(), returned);
  pass_text_guide();
  run_timers(300);
  left = false;
  back();
  assert(left);

  /* From the menus */
  load_menu_page_create(lv_screen_active(), returned);
  load_menu_page_show();
  click("From Smart Card");
  pass_text_guide();
  back();
  wait_for("From Smart Card");
  load_menu_page_destroy();
  backup_menu_page_create(lv_screen_active(), returned);
  backup_menu_page_show();
  click("Save to Smart Card");
  wait_for("Tap to continue");
  back();
  ui_nav_clear();
  backup_menu_page_destroy();
  session_cleanup_run();
  key_unload();
  puts("smart card pages: OK");
  fflush(stdout);
  _Exit(0);
}
