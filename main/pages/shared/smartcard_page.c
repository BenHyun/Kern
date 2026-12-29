// Smart Card Page - Mnemonics on a SeedKeeper card in a USB reader

#include "smartcard_page.h"
#include "../../core/key.h"
#include "../../smartcard/ccid_link.h"
#include "../../smartcard/seedkeeper.h"
#include "../../smartcard/seedkeeper_install.h"
#include "../../ui/dialog.h"
#include "../../ui/input_helpers.h"
#include "../../ui/menu.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/secure_mem.h"
#include "../../utils/session_cleanup.h"
#include "../../utils/worker_task.h"
#include "key_confirmation.h"
#include <sd_card.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TITLE "Smart Card"
#define STACK_BYTES 16384
#define POLL_MS 50
#define LOOK_MS 1000      // For a reader, at a time
#define LOOK_AGAIN_MS 500 // After it, so that a card is not worn by trying
#define MAX_ITEMS 16
#define SHOWN_LABEL 48

typedef enum {
  JOB_NONE,
  JOB_OPEN,
  JOB_READ_FILES,
  JOB_INSTALL,
  JOB_SET_UP,
  JOB_ENTER_PIN,
  JOB_LIST,
  JOB_SAVE,
  JOB_LOAD,
  JOB_ERASE,
  JOB_ERASE_CARD,
} job_t;

typedef enum { PIN_ENTER, PIN_NEW, PIN_REPEAT } pin_step_t;

static struct {
  lv_obj_t *screen;
  void (*return_cb)(void);
  void (*success_cb)(void);
  smartcard_select_cb_t select_cb;
  bool backup;

  // The worker has these from start_job() until job_done
  job_t job;
  volatile bool job_done;
  card_status_t status;
  seedkeeper_info_t info;
  int tries_left;
  char pin[SEEDKEEPER_PIN_MAX + 1];
  char label[SHOWN_LABEL];
  char *mnemonic;
  bool has_passphrase;
  seedkeeper_item_t items[MAX_ITEMS];
  size_t count, others;
  size_t chosen;
  uint8_t *applet; // To install, with these keys
  size_t applet_len;
  card_keys_t keys;
  bool usual_keys;
  volatile uint8_t percent;

  lv_timer_t *timer;
  uint32_t wait_until;
  bool looking;
  lv_obj_t *message; // While looking for a card or installing
  lv_obj_t *progress;
  ui_menu_t *menu;
  ui_text_input_t input;
  bool input_shown;
  pin_step_t pin_step;
} s;

static void start_looking(void);
static void show_items(void);
static void show_pin(pin_step_t step, const char *note);

static const char *status_text(card_status_t status) {
  switch (status) {
  case CARD_NO_READER:
    return "Plug the card reader into the other USB port.";
  case CARD_NOT_A_READER:
    return "This USB device is not a smart card reader.";
  case CARD_READER_UNSUPPORTED:
    return "Kern cannot work with this reader.";
  case CARD_USB_FAILED:
    return "The USB port could not be started.";
  case CARD_NO_CARD:
    return "Reader found. Put the card in.";
  case CARD_MUTE:
    return "The card does not answer. Is it the right way round?";
  case CARD_NO_APPLET:
    return "This card has no SeedKeeper on it.";
  case CARD_OTHER_KEYS:
    return "This card has other keys than Kern used. Nothing on it was "
           "changed.\nPut the keys from its seller in " CARD_KEYS_FILE
           ".txt on the SD card. Do not try the same keys again.";
  case CARD_BAD_KEYS:
    return "Kern cannot read the keys in " CARD_KEYS_FILE
           ".txt on the SD card. It needs one such file, with a line for ENC "
           "and one for MAC, of 32 digits each.";
  case CARD_NO_FILE:
    return "Put the file " SEEDKEEPER_FILE
           " on the SD card, and the SD card into Kern.\nIt is "
           "at " SEEDKEEPER_FILE_URL ".";
  case CARD_LOCKED:
    return "The card is locked after too many wrong PINs.";
  case CARD_NOT_ALLOWED:
    return "The card does not give this entry out.";
  case CARD_FULL:
    return "The card is full.";
  case CARD_NOT_FOUND:
    return "This entry is no longer on the card.";
  case CARD_TOO_OLD:
    return "The SeedKeeper on this card is too old for this.";
  case CARD_BAD_DATA:
    return "What the card gave back is damaged.";
  case CARD_REFUSED:
    return "The card refused this.";
  default:
    return "The connection to the card broke off.";
  }
}

// --- Work ----------------------------------------------------------------

// The one file Kern takes, whatever a browser made of its name
static card_status_t read_applet(uint8_t **file, size_t *len) {
  char **names = NULL;
  int count = 0;
  *file = NULL;
  if (sd_card_init() != ESP_OK ||
      sd_card_list_files(SD_CARD_MOUNT_POINT, &names, &count) != ESP_OK)
    return CARD_NO_FILE;
  for (int i = 0; i < count && !*file; i++) {
    char path[300];
    const char *end = strrchr(names[i], '.');
    size_t size;
    int n = snprintf(path, sizeof(path), SD_CARD_MOUNT_POINT "/%s", names[i]);
    if (!end || strcasecmp(end, ".cap") != 0 || n < 0 ||
        (size_t)n >= sizeof(path) || sd_card_file_size(path, &size) != ESP_OK ||
        size != SEEDKEEPER_FILE_SIZE ||
        sd_card_read_file(path, file, len) != ESP_OK)
      continue;
    if (!seedkeeper_is_file(*file, *len)) {
      free(*file);
      *file = NULL;
    }
  }
  sd_card_free_file_list(names, count);
  return *file ? CARD_OK : CARD_NO_FILE;
}

// The usual keys, unless there is a file with others
static card_status_t read_keys(card_keys_t *keys, bool *usual) {
  char **names = NULL;
  int count = 0, found = 0;
  card_status_t status = CARD_OK;
  *keys = card_keys_usual;
  if (sd_card_list_files(SD_CARD_MOUNT_POINT, &names, &count) != ESP_OK)
    return CARD_NO_FILE;
  for (int i = 0; i < count; i++) {
    if (strncasecmp(names[i], CARD_KEYS_FILE, strlen(CARD_KEYS_FILE)) != 0)
      continue;
    char path[300];
    uint8_t *text = NULL;
    size_t len = 0;
    int n = snprintf(path, sizeof(path), SD_CARD_MOUNT_POINT "/%s", names[i]);
    // Which of two are the right ones cannot be told.
    if (found++ || n < 0 || (size_t)n >= sizeof(path) ||
        sd_card_file_size(path, &len) != ESP_OK || len > CARD_KEYS_MAX_FILE ||
        sd_card_read_file(path, &text, &len) != ESP_OK ||
        !card_keys_read(text, len, keys))
      status = CARD_BAD_KEYS;
    free(text);
  }
  sd_card_free_file_list(names, count);
  *usual = !found;
  return status;
}

static void forget_applet(void) {
  free(s.applet);
  s.applet = NULL;
  secure_memzero(&s.keys, sizeof(s.keys));
}

static void run_job(void) {
  switch (s.job) {
  case JOB_OPEN:
    s.status = seedkeeper_open(LOOK_MS, &s.info);
    break;
  case JOB_READ_FILES:
    s.status = read_applet(&s.applet, &s.applet_len);
    if (s.status == CARD_OK)
      s.status = read_keys(&s.keys, &s.usual_keys);
    break;
  case JOB_INSTALL:
    s.status = seedkeeper_install(s.applet, s.applet_len, &s.keys, &s.percent);
    break;
  case JOB_SET_UP:
    s.status = seedkeeper_set_up(s.pin);
    if (s.status == CARD_OK)
      s.status = seedkeeper_enter_pin(s.pin, &s.tries_left);
    break;
  case JOB_ENTER_PIN:
    s.status = seedkeeper_enter_pin(s.pin, &s.tries_left);
    break;
  case JOB_SAVE:
    s.status = seedkeeper_save(s.mnemonic, s.label);
    break;
  case JOB_LOAD:
    s.status =
        seedkeeper_load(&s.items[s.chosen], &s.mnemonic, &s.has_passphrase);
    break;
  case JOB_ERASE:
    s.status = seedkeeper_erase(s.items[s.chosen].id);
    break;
  case JOB_ERASE_CARD:
    s.status = seedkeeper_erase_card();
    break;
  case JOB_LIST:
    s.status = seedkeeper_list(s.items, MAX_ITEMS, &s.count, &s.others);
    break;
  case JOB_NONE:
    break;
  }
}

static void start_job(job_t job, const char *progress) {
  if (s.job != JOB_NONE)
    return;
  s.job = job;
  s.job_done = false;
  s.status = CARD_IO;
  if (progress)
    s.progress = dialog_show_progress(TITLE, progress, DIALOG_STYLE_OVERLAY);
  if (!worker_task_start_io("smartcard", STACK_BYTES, run_job, &s.job_done))
    s.job_done = true;
}

// --- Page ----------------------------------------------------------------

static void clear_screen(void) {
  s.looking = false;
  s.message = NULL;
  if (s.input_shown)
    ui_text_input_destroy(&s.input);
  s.input_shown = false;
  if (s.menu)
    ui_menu_destroy(s.menu);
  s.menu = NULL;
  lv_obj_clean(s.screen);
}

static void leave(void) {
  if (s.return_cb)
    s.return_cb();
}

static void leave_cb(lv_event_t *e) {
  (void)e;
  leave();
}

static void look_again_cb(void *user_data) {
  (void)user_data;
  start_looking();
}

static void leave_dialog_cb(void *user_data) {
  (void)user_data;
  leave();
}

// Starts over from the plug, whatever went wrong.
static void show_failure(card_status_t status) {
  clear_screen();
  dialog_show_info(TITLE, status_text(status), look_again_cb, NULL,
                   DIALOG_STYLE_OVERLAY);
}

static lv_obj_t *add_text(const char *text) {
  int32_t pad = theme_default_padding();
  lv_obj_t *label = theme_create_label(s.screen, text, false);
  lv_obj_set_width(label, theme_screen_width() - 4 * pad);
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  return label;
}

static void show_message(const char *text) {
  clear_screen();
  theme_create_page_title(s.screen, TITLE);
  s.message = add_text(text);
  lv_obj_set_style_text_align(s.message, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(s.message, theme_font_medium(), 0);
  lv_obj_center(s.message);
}

static void start_looking(void) {
  show_message("Looking for a card reader...");
  ui_create_back_button(s.screen, leave_cb);
  s.looking = true;
  s.wait_until = lv_tick_get();
}

// --- Blank card ----------------------------------------------------------

static void show_percent(void) {
  lv_label_set_text_fmt(s.message,
                        "Installing SeedKeeper... %u%%\n\nDo not take the card "
                        "out.",
                        (unsigned)s.percent);
}

static void keys_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (!confirmed) {
    leave();
    return;
  }
  s.percent = 0;
  show_message("");
  show_percent();
  start_job(JOB_INSTALL, NULL);
}

static void print_key(const uint8_t key[CARD_KEY_SIZE],
                      char out[2 * CARD_KEY_SIZE + 4]) {
  size_t at = 0;
  for (size_t i = 0; i < CARD_KEY_SIZE; i++) {
    if (i && i % 4 == 0)
      out[at++] = i == CARD_KEY_SIZE / 2 ? '\n' : ' ';
    at += (size_t)snprintf(out + at, 3, "%02X", key[i]);
  }
}

// Shows them, to be compared with what the seller wrote.
static void files_read(void) {
  if (s.status != CARD_OK) {
    forget_applet();
    show_failure(s.status);
    return;
  }
  char enc[2 * CARD_KEY_SIZE + 4], mac[sizeof(enc)], text[160];
  print_key(s.keys.enc, enc);
  print_key(s.keys.mac, mac);
  if (s.usual_keys)
    snprintf(text, sizeof(text), "Install with the usual keys?\n%s", enc);
  else
    snprintf(text, sizeof(text),
             "Install with the keys from the SD card?\nENC:\n%s\nMAC:\n%s", enc,
             mac);
  dialog_show_confirm(text, keys_confirm_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void install_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    start_job(JOB_READ_FILES, "Reading the SD card...");
  else
    leave();
}

static void ask_install(void) {
  dialog_show_danger_confirm(
      "This card has no SeedKeeper on it.\nInstall it from the SD card?\nOnly "
      "do this with an EMPTY JavaCard. A bank or ID card could be damaged.",
      install_confirm_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void installed(void) {
  forget_applet();
  if (s.status == CARD_OK) {
    start_looking();
  } else {
    // Not again by itself: a card counts wrong attempts.
    clear_screen();
    dialog_show_info(TITLE, status_text(s.status), leave_dialog_cb, NULL,
                     DIALOG_STYLE_OVERLAY);
  }
}

// --- Card without a usable PIN -------------------------------------------

static void erase_card_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    start_job(JOB_ERASE_CARD, "Erasing the card...");
  else if (!s.input_shown)
    leave();
}

static void ask_erase_card(bool locked) {
  dialog_show_danger_confirm(
      locked ? "This card is locked after too many wrong PINs.\nErase it, with "
               "EVERYTHING on it, to use it again?"
             : "Without the PIN, the card can only be erased, with EVERYTHING "
               "on it.\nErase it?",
      erase_card_confirm_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void forgot_cb(lv_event_t *e) {
  (void)e;
  if (s.job == JOB_NONE)
    ask_erase_card(false);
}

// --- PIN -----------------------------------------------------------------

static void note_cb(void *user_data) {
  (void)user_data;
  ui_text_input_show(&s.input);
}

static void tell(const char *text) {
  dialog_show_info(TITLE, text, note_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void pin_ready_cb(lv_event_t *e) {
  (void)e;
  if (s.job != JOB_NONE)
    return;
  const char *text = lv_textarea_get_text(s.input.textarea);
  size_t len = strlen(text);
  if (len < SEEDKEEPER_PIN_MIN || len > SEEDKEEPER_PIN_MAX) {
    tell("A PIN has 4 to 16 characters.");
    return;
  }
  if (s.pin_step == PIN_REPEAT) {
    bool same = !strcmp(text, s.pin);
    if (!same) {
      secure_memzero(s.pin, sizeof(s.pin));
      show_pin(PIN_NEW, "The two PINs differ. Choose one again.");
      return;
    }
    start_job(JOB_SET_UP, "Setting up the card...");
    return;
  }
  memcpy(s.pin, text, len + 1);
  if (s.pin_step == PIN_NEW)
    show_pin(PIN_REPEAT, NULL);
  else
    start_job(JOB_ENTER_PIN, "Checking the PIN...");
}

static void show_pin(pin_step_t step, const char *note) {
  static const char *const titles[] = {
      [PIN_ENTER] = "Card PIN",
      [PIN_NEW] = "New Card PIN",
      [PIN_REPEAT] = "Repeat the PIN",
  };
  clear_screen();
  s.pin_step = step;
  theme_create_page_title(s.screen, titles[step]);
  ui_create_back_button(s.screen, leave_cb);
  ui_text_input_create(&s.input, s.screen, "4 to 16 characters", true,
                       pin_ready_cb);
  lv_textarea_set_max_length(s.input.textarea, SEEDKEEPER_PIN_MAX);
  s.input_shown = true;
  if (step == PIN_ENTER) {
    lv_obj_t *forgot = lv_btn_create(s.screen);
    theme_apply_touch_button(forgot, false);
    lv_obj_set_height(forgot, theme_corner_button_height());
    lv_obj_align(forgot, LV_ALIGN_TOP_RIGHT, -theme_small_padding(),
                 theme_small_padding());
    lv_obj_add_event_cb(forgot, forgot_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(forgot);
    lv_label_set_text(label, "Forgot?");
    theme_apply_button_label(label, false);
    lv_obj_set_style_text_font(label, theme_font_small(), 0);
    lv_obj_center(label);
  }
  if (note)
    tell(note);
}

// --- What is on the card -------------------------------------------------

static void loaded_return_cb(void) {
  key_confirmation_page_destroy();
  leave();
}

static void loaded_success_cb(void) {
  key_confirmation_page_destroy();
  if (s.success_cb)
    s.success_cb();
}

static void hand_over(void *user_data) {
  (void)user_data;
  char *mnemonic = s.mnemonic;
  s.mnemonic = NULL;
  if (s.select_cb) {
    // Removes this page if it takes the mnemonic
    (void)s.select_cb(mnemonic, leave);
  } else {
    clear_screen();
    key_confirmation_page_create(lv_screen_active(), loaded_return_cb,
                                 loaded_success_cb, mnemonic, strlen(mnemonic));
    key_confirmation_page_show();
  }
  SECURE_FREE_STRING(mnemonic);
}

static void item_cb(void) {
  int index = ui_menu_get_selected(s.menu) - (s.backup ? 1 : 0);
  if (index < 0 || (size_t)index >= s.count || s.job != JOB_NONE)
    return;
  if (s.backup) {
    dialog_show_message(TITLE, "This one is already on the card.\nLoad it "
                               "with Load Mnemonic > From Smart Card.");
    return;
  }
  s.chosen = (size_t)index;
  start_job(JOB_LOAD, "Reading the card...");
}

static void erase_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    start_job(JOB_ERASE, "Erasing...");
}

static void erase_cb(int index) {
  index -= s.backup ? 1 : 0;
  if (index < 0 || (size_t)index >= s.count || s.job != JOB_NONE)
    return;
  s.chosen = (size_t)index;
  char text[SHOWN_LABEL + 64];
  snprintf(text, sizeof(text), "Erase \"%.*s\" from the card?", SHOWN_LABEL - 1,
           s.items[index].label);
  dialog_show_danger_confirm(text, erase_confirm_cb, NULL,
                             DIALOG_STYLE_OVERLAY);
}

static void save(void) {
  if (!key_get_mnemonic(&s.mnemonic)) {
    dialog_show_error_timeout("Could not read the mnemonic", NULL, 0);
    return;
  }
  start_job(JOB_SAVE, "Saving...");
}

static void save_again_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    save();
}

static void save_cb(void) {
  if (s.job != JOB_NONE)
    return;
  for (size_t i = 0; i < s.count; i++) {
    if (strcmp(s.items[i].label, s.label) != 0)
      continue;
    char text[SHOWN_LABEL + 64];
    snprintf(text, sizeof(text),
             "\"%s\" is already on the card.\nSave another "
             "copy?",
             s.label);
    dialog_show_confirm(text, save_again_cb, NULL, DIALOG_STYLE_OVERLAY);
    return;
  }
  save();
}

// The words alone are saved, so the label is their fingerprint.
static bool make_label(void) {
  char hex[BIP32_KEY_FINGERPRINT_LEN * 2 + 1];
  char *mnemonic = NULL;
  bool ok = key_get_mnemonic(&mnemonic) &&
            key_mnemonic_fingerprint_hex(mnemonic, hex);
  SECURE_FREE_STRING(mnemonic);
  if (ok)
    snprintf(s.label, sizeof(s.label), "Kern %s", hex);
  return ok;
}

static bool passphrase_in_use(void) {
  char hex[BIP32_KEY_FINGERPRINT_LEN * 2 + 1];
  return key_get_fingerprint_hex(hex) && strcmp(s.label + 5, hex) != 0;
}

static void show_items(void) {
  clear_screen();
  s.menu = ui_menu_create(s.screen, TITLE, leave);
  if (!s.menu) {
    dialog_show_error_timeout("Not enough memory", s.return_cb, 0);
    return;
  }
  if (s.backup) {
    char text[SHOWN_LABEL + 16];
    snprintf(text, sizeof(text), "Save %s", s.label);
    ui_menu_add_entry(s.menu, text, save_cb);
  }
  for (size_t i = 0; i < s.count; i++) {
    char text[SHOWN_LABEL];
    snprintf(text, sizeof(text), "%.*s", SHOWN_LABEL - 1,
             s.items[i].label[0] ? s.items[i].label : "No name");
    ui_menu_add_entry_with_action(s.menu, text, item_cb, LV_SYMBOL_TRASH,
                                  erase_cb);
  }
  if (!s.count && !s.backup) {
    ui_menu_add_entry(s.menu, "No mnemonic on this card", item_cb);
    ui_menu_set_entry_enabled(s.menu, 0, false);
  }
  if (s.others) {
    char text[48];
    snprintf(text, sizeof(text), "%u more that Kern cannot show",
             (unsigned)s.others);
    ui_menu_add_entry(s.menu, text, item_cb);
    ui_menu_set_entry_enabled(s.menu, ui_menu_get_entry_count(s.menu) - 1,
                              false);
  }
  ui_menu_show(s.menu);
}

// --- Results -------------------------------------------------------------

static void opened(void) {
  if (s.status == CARD_OK) {
    if (!s.info.set_up)
      show_pin(PIN_NEW, "This card is new. Choose a PIN for it.\nAfter 5 wrong "
                        "PINs in a row, the card locks.");
    else if (!s.info.pin_tries) {
      s.looking = false;
      ask_erase_card(true);
    } else
      show_pin(PIN_ENTER, NULL);
    return;
  }
  if (s.status == CARD_LOCKED) {
    s.looking = false;
    ask_erase_card(true);
    return;
  }
  if (s.status == CARD_NO_APPLET) {
    s.looking = false;
    ask_install();
    return;
  }
  lv_label_set_text(s.message, status_text(s.status));
  s.wait_until = lv_tick_get() + LOOK_AGAIN_MS;
}

static void pin_entered(void) {
  secure_memzero(s.pin, sizeof(s.pin));
  if (s.status == CARD_OK) {
    start_job(JOB_LIST, "Reading the card...");
  } else if (s.status == CARD_WRONG_PIN && s.tries_left > 0) {
    char text[48];
    snprintf(text, sizeof(text), "Wrong PIN. %d %s left.", s.tries_left,
             s.tries_left == 1 ? "try" : "tries");
    show_pin(PIN_ENTER, text);
  } else if (s.status == CARD_WRONG_PIN || s.status == CARD_LOCKED) {
    clear_screen();
    ask_erase_card(true);
  } else {
    show_failure(s.status);
  }
}

static void saved(void) {
  SECURE_FREE_STRING(s.mnemonic);
  if (s.status != CARD_OK) {
    show_failure(s.status);
    return;
  }
  dialog_show_info("Saved",
                   passphrase_in_use()
                       ? "The words are on the card, checked by reading them "
                         "back.\nYour passphrase is NOT on it."
                       : "The words are on the card, checked by reading them "
                         "back.\nYou can take the card out.",
                   leave_dialog_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void loaded(void) {
  if (s.status == CARD_NOT_ALLOWED || s.status == CARD_BAD_DATA ||
      s.status == CARD_NOT_FOUND) {
    dialog_show_error_timeout(status_text(s.status), NULL, 0);
    return;
  }
  if (s.status != CARD_OK) {
    show_failure(s.status);
    return;
  }
  // The card is not needed any more, and asks for the PIN next time.
  seedkeeper_close();
  if (s.has_passphrase)
    dialog_show_info(TITLE,
                     "The card also holds a passphrase for these words. Kern "
                     "loads the words only: enter it yourself.",
                     hand_over, NULL, DIALOG_STYLE_OVERLAY);
  else
    hand_over(NULL);
}

static void card_erased(void) {
  if (s.status != CARD_OK) {
    show_failure(s.status);
    return;
  }
  clear_screen();
  dialog_show_info(TITLE, "The card is empty. It can be set up again.",
                   look_again_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void finish_job(void) {
  worker_task_wait();
  job_t job = s.job;
  s.job = JOB_NONE;
  ui_delete_obj(&s.progress);
  switch (job) {
  case JOB_OPEN:
    opened();
    break;
  case JOB_READ_FILES:
    files_read();
    break;
  case JOB_INSTALL:
    installed();
    break;
  case JOB_SET_UP:
  case JOB_ENTER_PIN:
    pin_entered();
    break;
  case JOB_LIST:
  case JOB_ERASE:
    if (s.status != CARD_OK && s.status != CARD_TOO_OLD)
      show_failure(s.status);
    else if (s.status == CARD_TOO_OLD)
      dialog_show_error_timeout(status_text(s.status), NULL, 0);
    else if (job == JOB_ERASE)
      start_job(JOB_LIST, "Reading the card...");
    else
      show_items();
    break;
  case JOB_SAVE:
    saved();
    break;
  case JOB_LOAD:
    loaded();
    break;
  case JOB_ERASE_CARD:
    card_erased();
    break;
  case JOB_NONE:
    break;
  }
}

static void timer_cb(lv_timer_t *timer) {
  (void)timer;
  if (s.job != JOB_NONE) {
    if (s.job_done)
      finish_job();
    else if (s.job == JOB_INSTALL)
      show_percent();
  } else if (s.looking && (int32_t)(lv_tick_get() - s.wait_until) >= 0) {
    start_job(JOB_OPEN, NULL);
  }
}

// --- What is needed ------------------------------------------------------

static void guide_next_cb(lv_event_t *e) {
  (void)e;
  start_looking();
}

static void show_guide(void) {
  static const char *const lines[] = {
      LV_SYMBOL_USB "  A USB reader for cards with contacts (CCID, ISO 7816). "
                    "Plug it into the USB port that does not power Kern.",
      LV_SYMBOL_SD_CARD "  A card with SeedKeeper on it, or an empty JavaCard: "
                        "Kern installs it from the file " SEEDKEEPER_FILE
                        " on the SD card.",
      LV_SYMBOL_EYE_CLOSE "  A PIN of 4 to 16 characters protects the card. A "
                          "new card gets one here.",
      LV_SYMBOL_WARNING "  Cards can fail and PINs get lost. Keep another "
                        "backup of your words.",
  };
  int32_t pad = theme_default_padding();
  int32_t top = theme_corner_button_height() + 2 * theme_small_padding();
  int32_t line = lv_font_get_line_height(theme_font_small());
  lv_obj_add_flag(s.screen, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t *page = lv_obj_create(s.screen);
  lv_obj_set_size(page, theme_screen_width(), theme_screen_height());
  theme_apply_transparent_container(page);
  lv_obj_set_style_pad_all(page, 0, 0);
  lv_obj_clear_flag(page, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(page, guide_next_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *column = theme_create_flex_column(page);
  lv_obj_clear_flag(column, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(column, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_width(column, theme_screen_width() - 4 * pad);
  lv_obj_set_style_pad_row(column, line, 0);
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
    lv_obj_t *label = theme_create_label(column, lines[i], false);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  }
  lv_obj_align(column, LV_ALIGN_TOP_MID, 0, top + line);

  lv_obj_t *hint = theme_create_label(page, "Tap to continue", false);
  lv_obj_set_style_text_color(hint, highlight_color(), 0);
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -pad);
  theme_create_page_title(page, TITLE);
  ui_create_back_button(page, leave_cb);
}

// --- Lifecycle -----------------------------------------------------------

static void create(lv_obj_t *parent, void (*return_cb)(void)) {
  session_cleanup_register(smartcard_page_destroy);
  s.return_cb = return_cb;
  s.screen = theme_create_page_container(parent);
  s.timer = lv_timer_create(timer_cb, POLL_MS, NULL);
  if (s.backup && !make_label()) {
    dialog_show_error_timeout("Could not read the mnemonic", return_cb, 0);
    return;
  }
  show_guide();
}

void smartcard_page_create_for_backup(lv_obj_t *parent,
                                      void (*return_cb)(void)) {
  if (!parent)
    return;
  s.backup = true;
  create(parent, return_cb);
}

void smartcard_page_create_for_loading(lv_obj_t *parent,
                                       void (*return_cb)(void),
                                       void (*success_cb)(void)) {
  if (!parent)
    return;
  s.success_cb = success_cb;
  create(parent, return_cb);
}

void smartcard_page_create_for_selection(lv_obj_t *parent,
                                         void (*return_cb)(void),
                                         smartcard_select_cb_t select_cb) {
  if (!parent || !select_cb)
    return;
  s.select_cb = select_cb;
  create(parent, return_cb);
}

void smartcard_page_show(void) { ui_show(s.screen); }

void smartcard_page_hide(void) { ui_hide(s.screen); }

void smartcard_page_destroy(void) {
  session_cleanup_unregister(smartcard_page_destroy);
  if (!s.screen)
    return;
  if (s.timer)
    lv_timer_delete(s.timer);
  if (s.job != JOB_NONE) {
    ccid_link_cancel();
    worker_task_wait();
  }
  seedkeeper_close();
  forget_applet();
  ui_delete_obj(&s.progress);
  clear_screen();
  ui_delete_obj(&s.screen);
  SECURE_FREE_STRING(s.mnemonic);
  secure_memzero(&s, sizeof(s));
}
