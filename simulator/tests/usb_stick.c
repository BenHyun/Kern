/* Opens made-up files on a pretend USB stick, and saves a backup, by touch. */
#include "core/kef.h"
#include "core/key.h"
#include "drive.h"
#include "pages/home/backup/backup_menu.h"
#include "pages/load_mnemonic/load_menu.h"
#include "pages/shared/usb_stick_page.h"
#include "platform/stick_sim/stick_sim.h"
#include "qr/seedqr.h"
#include "ui/nav.h"
#include "utils/session_cleanup.h"
#include <stdio.h>
#include <stdlib.h>

/* Published BIP39 test vectors */
#define WORDS                                                                  \
  "legal winner thank year wave sausage worth useful legal winner thank "      \
  "yellow"
#define OTHER_WORDS                                                            \
  "letter advice cage absurd amount doctor acoustic avoid letter advice cage " \
  "above"

#define PLUG "Plug the USB stick into the USB port that does not power Kern."
#define MB (1u << 20)

static char selected[256];
static bool left, loaded;
static size_t file_len;
static uint8_t *file;

static void returned(void) {
  usb_stick_page_destroy();
  left = true;
}

static void success(void) {
  usb_stick_page_destroy();
  loaded = true;
}

static bool select_mnemonic(const char *mnemonic, void (*retry_cb)(void)) {
  (void)retry_cb;
  snprintf(selected, sizeof(selected), "%s", mnemonic);
  usb_stick_page_destroy();
  return true;
}

static void pass_text_guide(void) {
  wait_for("Tap to continue");
  tap(theme_screen_width() / 2, theme_screen_height() / 2);
  run_timers(100);
  assert(!label("Tap to continue"));
}

static void type(const char *title, const char *text) {
  wait_for(title);
  lv_obj_t *field = find(lv_screen_active(), &lv_textarea_class, NULL);
  lv_obj_t *keyboard = find(lv_screen_active(), &lv_keyboard_class, NULL);
  assert(field && keyboard);
  lv_textarea_set_text(field, text);
  lv_obj_send_event(keyboard, LV_EVENT_READY, NULL);
  run_timers(50);
}

static void back(void) {
  tap(theme_corner_button_width() / 2 + theme_small_padding(),
      theme_corner_button_height() / 2 + theme_small_padding());
}

/* Text anywhere, as part of a label */
static bool shows(lv_obj_t *root, const char *part) {
  if (lv_obj_check_type(root, &lv_label_class) &&
      strstr(lv_label_get_text(root), part))
    return true;
  for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++)
    if (shows(lv_obj_get_child(root, (int32_t)i), part))
      return true;
  return false;
}

static void wait_part(const char *part) {
  for (int i = 0; i < 2000 && !shows(lv_screen_active(), part); i++)
    run_timers(10);
  assert(shows(lv_screen_active(), part));
  run_timers(50);
}

static void make_files(const char *fingerprint) {
  static char wallet[1024], many[12000];
  static const char numbers[] =
      "<row><c><v>1</v></c><c t=\"inlineStr\"><is><t>note</t></is></c></row>";
  snprintf(wallet, sizeof(wallet),
           "<row><c t=\"inlineStr\"><is><t>지갑 이름</t></is></c>"
           "<c t=\"inlineStr\"><is><t>시험용 (가짜)</t></is></c></row>"
           "<row><c t=\"inlineStr\"><is><t>MFP</t></is></c>"
           "<c t=\"inlineStr\"><is><t>%s</t></is></c></row>"
           "<row><c t=\"inlineStr\"><is><t>시드</t></is></c>"
           "<c t=\"inlineStr\"><is><t>" WORDS "</t></is></c></row>",
           fingerprint);
  static const char two[] =
      "<row><c t=\"inlineStr\"><is><t>MFP 11112222</t></is></c></row>"
      "<row><c t=\"inlineStr\"><is><t>" WORDS "</t></is></c></row>"
      "<row><c t=\"inlineStr\"><is><t>" OTHER_WORDS "</t></is></c></row>";
  stick_sim_sheet_t sheets[20] = {
      {"지갑 1", wallet}, {"Two wallets", two}, {"메모", numbers}};
  static char names[17][16];
  for (int i = 3; i < 20; i++) {
    snprintf(names[i - 3], sizeof(names[0]), "Sheet %d", i + 1);
    sheets[i] = (stick_sim_sheet_t){names[i - 3], numbers};
  }
  file = stick_sim_xlsx(sheets, 20, NULL, &file_len);
  stick_sim_add_file("/가짜 지갑 목록.xlsx", file, file_len);
  free(file);
  size_t at = 0;
  for (int i = 1; at + 40 < sizeof(many); i++)
    at += (size_t)snprintf(many + at, sizeof(many) - at,
                           "Line %d of a long text\n", i);
  stick_sim_add_file("/Documents/long.txt", many, at);
  stick_sim_add_file("/Documents/bad.xlsx", "no", 2);
  stick_sim_add_file("/Documents/photo.jpg", "no", 2);
  stick_sim_add_file("/seed.txt", OTHER_WORDS, strlen(OTHER_WORDS));
}

static void encrypt_backup(void) {
  type("File Name", "My wallet");
  type("Encryption Key", "made up key 1");
  type("Confirm Key", "made up key 1");
}

static void enter_key(const char *file) {
  wait_for(file);
  click(file);
  wait_part("Enter Key");
  lv_obj_t *field = NULL;
  for (int i = 0; i < 500 && !field; i++) {
    run_timers(10);
    field = find(lv_screen_active(), &lv_textarea_class, NULL);
  }
  assert(field);
  lv_textarea_set_text(field, "made up key 1");
  lv_obj_send_event(find(lv_screen_active(), &lv_keyboard_class, NULL),
                    LV_EVENT_READY, NULL);
}

static void open_backup(const char *file) {
  usb_stick_page_create_for_selection(lv_screen_active(), returned,
                                      select_mnemonic);
  pass_text_guide();
  selected[0] = '\0';
  enter_key(file);
}

int main(int argc, char *argv[]) {
  assert(argc == 3);
  drive_init(atoi(argv[1]), atoi(argv[2]));
  char hex[9], text[256];
  assert(key_load_from_mnemonic(WORDS, NULL, false));
  assert(key_get_fingerprint_hex(hex));
  key_unload();

  /* A BitLocker stick, from nothing on the port to a loaded key */
  stick_sim_format(40 * MB, true, 2048, false);
  make_files(hex);
  stick_sim_lock("Made up 12!", STICK_SIM_XTS_128, true);
  stick_sim.writes = 0;
  stick_sim.absent = true;
  usb_stick_page_create_for_loading(lv_screen_active(), returned, success);
  run_timers(100);
  SHOT("guide");
  pass_text_guide();
  wait_for(PLUG);
  SHOT("no_stick");
  stick_sim.other = true;
  stick_sim.absent = false;
  wait_for("This USB device is not a memory stick that Kern can read.");
  stick_sim.other = false;
  type("BitLocker Password", "wrong");
  wait_part("Unlocking the stick... ");
  SHOT("unlocking");
  wait_for("Wrong password.");
  click("OK");
  type("BitLocker Password", "Made up 12!");
  wait_for("Documents");
  SHOT("files");
  assert(!label("photo.jpg"));

  /* Into a folder, a text of many pages, and out */
  click("Documents");
  wait_for("long.txt");
  assert(!label("photo.jpg") && label("bad.xlsx"));
  click("bad.xlsx");
  wait_for("Kern cannot read this file.");
  click("OK");
  click("long.txt");
  wait_part("Line 1 of");
  SHOT("text");
  assert(!label("Load seed") && !label(LV_SYMBOL_LEFT " Before"));
  click("Next " LV_SYMBOL_RIGHT);
  wait_for(LV_SYMBOL_LEFT " Before");
  assert(!shows(lv_screen_active(), "Line 1 of"));
  SHOT("text_2");
  click("Next " LV_SYMBOL_RIGHT);
  wait_for(LV_SYMBOL_LEFT " Before");
  click(LV_SYMBOL_LEFT " Before");
  run_timers(100);
  click(LV_SYMBOL_LEFT " Before");
  wait_part("Line 1 of");
  back();
  wait_for("long.txt");
  back();
  wait_for("Documents");

  /* The sheets of an Excel file */
  click("가짜 지갑 목록.xlsx");
  wait_for("Sheets");
  SHOT("sheets");
  click("More...");
  wait_for("Sheet 20");
  assert(!label("지갑 1"));
  back();
  wait_for("지갑 1");
  click("Two wallets");
  wait_for("Load seed");
  SHOT("two");
  click("Load seed");
  wait_for("Which Seed?");
  SHOT("which");
  snprintf(text, sizeof(text), "12 words, %s", hex);
  click(text);
  wait_part("ANOTHER one");
  SHOT("another");
  click("No");
  back();
  wait_for("Load seed");
  back();
  wait_for("지갑 1");
  click("지갑 1");
  wait_for("Load seed");
  SHOT("sheet");
  click("Load seed");
  wait_part("It is the same as in the file.");
  SHOT("same");
  click("Yes");
  run_timers(300);
  assert(!shows(lv_screen_active(), "winner"));
  assert(!stick_sim.writes);
  SHOT("loaded");
  session_cleanup_run();
  run_timers(50);

  /* The stick is pulled out while a seed is on the screen */
  usb_stick_page_create_for_selection(lv_screen_active(), returned,
                                      select_mnemonic);
  pass_text_guide();
  type("BitLocker Password", "Made up 12!");
  wait_for("seed.txt");
  click("seed.txt");
  wait_for("Load seed");
  assert(shows(lv_screen_active(), OTHER_WORDS));
  stick_sim.absent = true;
  wait_part("What Kern had read from it is erased.");
  assert(!shows(lv_screen_active(), "letter"));
  SHOT("pulled");
  click("OK");
  wait_for(PLUG);

  /* The session locks while it unlocks */
  stick_sim.absent = false;
  type("BitLocker Password", "Made up 12!");
  run_timers(50);
  session_cleanup_run();
  run_timers(100);
  assert(!label("USB Stick"));

  /* No backup on a BitLocker stick */
  assert(key_load_from_mnemonic(WORDS, NULL, false));
  usb_stick_page_create_for_backup(lv_screen_active(), returned);
  run_timers(100);
  SHOT("backup_guide");
  pass_text_guide();
  encrypt_backup();
  wait_part("never writes to them");
  SHOT("no_bitlocker");
  assert(!stick_sim.writes);

  /* On a plain one it is fine, twice */
  stick_sim_format(40 * MB, false, 2048, false);
  click("OK");
  wait_for("Saved");
  SHOT("saved");
  left = false;
  click("OK");
  assert(left);
  usb_stick_page_create_for_backup(lv_screen_active(), returned);
  pass_text_guide();
  encrypt_backup();
  wait_for("A file with this name is already on the stick, maybe of another "
           "seed. Overwrite it?");
  SHOT("overwrite");
  click("Yes");
  wait_for("Saved");
  click("OK");

  /* A stick that cannot be written to */
  usb_stick_page_create_for_backup(lv_screen_active(), returned);
  pass_text_guide();
  encrypt_backup();
  stick_sim.protect = true;
  wait_part("already on the stick");
  click("Yes");
  wait_for("This stick cannot be written to.");
  session_cleanup_run();
  stick_sim.protect = false;
  run_timers(50);

  /* Back from there */
  usb_stick_page_create_for_selection(lv_screen_active(), returned,
                                      select_mnemonic);
  pass_text_guide();
  wait_for("kern");
  click("kern");
  wait_for("mnemonics");
  click("mnemonics");
  strcpy(text, "My_wallet.kef");
  wait_for(text);
  SHOT("backups");
  enter_key(text);
  wait_part("It is the same as in the file.");
  wait_part(hex);
  SHOT("backup_same");
  selected[0] = '\0';
  click("Yes");
  for (int i = 0; i < 2000 && !selected[0]; i++)
    run_timers(10);
  assert(!strcmp(selected, WORDS));

  /* One from before the fingerprint was inside */
  size_t len = 0, kef_len = 0;
  uint8_t *kef = NULL;
  unsigned char *entropy = mnemonic_to_compact_seedqr(WORDS, &len);
  assert(entropy);
  assert(kef_encrypt((const uint8_t *)"old", 3, KEF_V20_GCM_E4,
                     (const uint8_t *)"made up key 1", 13, 10000, entropy, len,
                     &kef, &kef_len) == KEF_OK);
  stick_sim_add_file("/old.kef", kef, kef_len);
  free(entropy);
  free(kef);
  open_backup("old.kef");
  for (int i = 0; i < 2000 && !selected[0]; i++)
    run_timers(10);
  assert(!strcmp(selected, WORDS));

  /* One of a wallet with a passphrase, which is not in the backup */
  key_unload();
  assert(key_load_from_mnemonic(WORDS, "made up", false));
  assert(key_get_fingerprint_hex(text));
  assert(strcmp(text, hex));
  usb_stick_page_create_for_backup(lv_screen_active(), returned);
  pass_text_guide();
  type("File Name", "phrase");
  type("Encryption Key", "made up key 1");
  type("Confirm Key", "made up key 1");
  wait_for("Saved");
  click("OK");
  usb_stick_page_create_for_selection(lv_screen_active(), returned,
                                      select_mnemonic);
  pass_text_guide();
  wait_for("kern");
  click("kern");
  wait_for("mnemonics");
  click("mnemonics");
  enter_key("phrase.kef");
  wait_part("which is ANOTHER one");
  wait_part(text);
  SHOT("backup_another");
  left = false;
  selected[0] = '\0';
  click("No");
  run_timers(50);
  assert(left && !selected[0]);

  /* NTFS, which Kern leaves alone */
  memcpy(stick_sim.image + 2048 * 512 + 3, "NTFS    ", 8);
  usb_stick_page_create_for_selection(lv_screen_active(), returned,
                                      select_mnemonic);
  pass_text_guide();
  wait_part("has the file system NTFS");
  left = false;
  back();
  assert(left);

  /* From the menus */
  load_menu_page_create(lv_screen_active(), returned);
  load_menu_page_show();
  SHOT("load_menu");
  click("From USB Stick");
  pass_text_guide();
  back();
  wait_for("From USB Stick");
  load_menu_page_destroy();
  backup_menu_page_create(lv_screen_active(), returned);
  backup_menu_page_show();
  SHOT("backup_menu");
  click("Save to USB Stick");
  wait_for("Tap to continue");
  back();
  ui_nav_clear();
  backup_menu_page_destroy();
  session_cleanup_run();
  key_unload();
  puts("USB stick pages: OK");
  fflush(stdout);
  _Exit(0);
}
