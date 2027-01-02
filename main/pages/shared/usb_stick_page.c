// USB Stick Page - Mnemonics in the files of a memory stick

#include "usb_stick_page.h"
#include "../../core/kef.h"
#include "../../core/key.h"
#include "../../core/storage.h"
#include "../../qr/seedqr.h"
#include "../../ui/dialog.h"
#include "../../ui/input_helpers.h"
#include "../../ui/korean_font.h"
#include "../../ui/menu.h"
#include "../../ui/theme_widgets.h"
#include "../../usb_stick/seed_find.h"
#include "../../usb_stick/stick_link.h"
#include "../../usb_stick/usb_stick.h"
#include "../../usb_stick/xlsx.h"
#include "../../utils/secure_mem.h"
#include "../../utils/session_cleanup.h"
#include "../../utils/worker_task.h"
#include "kef_decrypt_page.h"
#include "kef_encrypt_page.h"
#include "key_confirmation.h"
#include <mbedtls/base64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TITLE "USB Stick"
#define STACK_BYTES 16384
#define POLL_MS 50
#define LOOK_MS 1000 // For a stick, at a time
#define LOOK_AGAIN_MS 300
#define CHECK_MS 1000      // Whether it is still there
#define SAME_FAULT_MS 2000 // Before looking at a stick again that is no good
#define MAX_PASSWORD 128
#define MAX_FILE (8u << 20)
#define MAX_LISTED 500
#define PER_PAGE 16     // Of a menu, which takes UI_MENU_MAX_ENTRIES
#define PAGE_BYTES 3000 // Of a text
#define MAX_PATH 512
#define HEX_LEN (BIP32_KEY_FINGERPRINT_LEN * 2 + 1)
#define BACKUP_DIR "/kern/mnemonics/"

typedef enum {
  JOB_NONE,
  JOB_OPEN,
  JOB_UNLOCK,
  JOB_CHECK,
  JOB_LIST,
  JOB_READ,
  JOB_SHEET,
  JOB_LOOK_FOR_BACKUP,
  JOB_SAVE,
} job_t;

typedef enum { FILE_OTHER, FILE_XLSX, FILE_TEXT, FILE_KEF } file_kind_t;

static struct {
  lv_obj_t *screen;
  void (*return_cb)(void);
  void (*success_cb)(void);
  usb_stick_select_cb_t select_cb;
  bool backup;

  // The worker has these from start_job() until job_done
  job_t job;
  volatile bool job_done;
  volatile bool stop;
  volatile uint8_t percent;
  stick_status_t status;
  bool locked;
  char password[MAX_PASSWORD + 1];
  char path[MAX_PATH]; // Of the folder, ending with "/"
  char file_path[MAX_PATH];
  file_kind_t kind;
  stick_fat_entry_t *entries;
  size_t count;
  bool more;
  uint8_t *file;
  size_t file_len;
  xlsx_t book;
  bool book_open;
  size_t sheet;
  char *text;
  seed_find_t found;
  char fingerprints[SEED_FIND_MAX][HEX_LEN];
  uint8_t *envelope; // To save, or read
  size_t envelope_len;
  char backup_name[STORAGE_MAX_SANITIZED_ID_LEN + 1];
  char backup_mfp[HEX_LEN];

  bool open; // The stick
  lv_timer_t *timer;
  uint32_t wait_until;
  bool looking;
  void (*next)(void); // To run outside of the event of an object
  size_t *shown;      // The entries in the menu, sorted
  size_t shown_count;
  size_t first; // On this page of the menu
  size_t text_at;
  size_t chosen;
  lv_obj_t *message;
  lv_obj_t *text_label;
  lv_obj_t *progress;
  ui_menu_t *menu;
  ui_text_input_t input;
  bool input_shown;
  bool encrypting;
} s;

static void start_looking(void);
static void show_folder(void);
static void show_sheets(void);
static void show_text(void);
static void hand_over(void);

static const char *status_text(stick_status_t status) {
  switch (status) {
  case STICK_NO_DEVICE:
    return "Plug the USB stick into the USB port that does not power Kern.";
  case STICK_NOT_A_STICK:
    return "This USB device is not a memory stick that Kern can read.";
  case STICK_USB_FAILED:
    return "The USB port could not be started.";
  case STICK_PROTECTED:
    return "This stick cannot be written to.";
  case STICK_NO_FILESYSTEM:
    return "Kern reads sticks with FAT32 or exFAT. This one has neither.";
  case STICK_NTFS:
    return "This stick has the file system NTFS. Kern reads FAT32 and exFAT.";
  case STICK_BL_UNSUPPORTED:
    return "BitLocker has not finished with this stick, or is too old. Let "
           "Windows finish encrypting it first.";
  case STICK_BL_NO_PASSWORD:
    return "This BitLocker stick has no password. Kern cannot open it with a "
           "recovery key or a smart card.";
  case STICK_BL_DAMAGED:
    return "The BitLocker data on this stick is damaged.";
  case STICK_NO_MEMORY:
    return "Not enough memory.";
  case STICK_NOT_FOUND:
    return "This file is no longer on the stick.";
  case STICK_TOO_BIG:
    return "This file is too big for Kern.";
  case STICK_FULL:
    return "The stick is full.";
  case STICK_BAD_FILE:
    return "Kern cannot read this file.";
  case STICK_FILE_ENCRYPTED:
    return "This Excel file has a password of its own, or is an old .xls "
           "file. Kern cannot open it.";
  default:
    return "The stick does not answer as it should. Try it again.";
  }
}

// --- Work ----------------------------------------------------------------

static bool unlock_tick(uint8_t percent, void *arg) {
  (void)arg;
  s.percent = percent;
  return !s.stop;
}

static void forget_sheet(void) {
  sheet_free_text(s.text);
  s.text = NULL;
  seed_find_wipe(&s.found);
  secure_memzero(s.fingerprints, sizeof(s.fingerprints));
}

static void forget_file(void) {
  forget_sheet();
  if (s.book_open)
    xlsx_close(&s.book);
  s.book_open = false;
  SECURE_FREE_BUFFER(s.file, s.file_len);
  s.file = NULL;
  s.file_len = 0;
}

static stick_status_t read_sheet(void) {
  sheet_t sheet;
  forget_sheet();
  stick_status_t status = s.kind == FILE_XLSX
                              ? xlsx_sheet(&s.book, s.sheet, &sheet)
                              : sheet_from_text(&sheet, s.file, s.file_len);
  if (status != STICK_OK)
    return status;
  s.text = sheet_print(&sheet);
  bool ok = s.text && seed_find(&sheet, &s.found);
  sheet_wipe(&sheet);
  for (size_t i = 0; ok && i < s.found.count; i++)
    ok = key_mnemonic_fingerprint_hex(s.found.mnemonics[i], s.fingerprints[i]);
  return ok ? STICK_OK : STICK_NO_MEMORY;
}

static stick_status_t read_file(void) {
  stick_status_t status =
      usb_stick_read(s.file_path, MAX_FILE, &s.file, &s.file_len);
  if (status != STICK_OK || s.kind == FILE_KEF)
    return status;
  if (s.kind == FILE_XLSX) {
    status = xlsx_open(&s.book, s.file, s.file_len);
    s.book_open = status == STICK_OK;
    if (status != STICK_OK || s.book.sheet_count > 1)
      return status;
  }
  s.sheet = 0;
  return read_sheet();
}

static stick_status_t save(void) {
  size_t room = 0, len = 0;
  (void)mbedtls_base64_encode(NULL, 0, &room, s.envelope, s.envelope_len);
  uint8_t *text = malloc(room);
  if (!text)
    return STICK_NO_MEMORY;
  stick_status_t status = STICK_NO_MEMORY;
  if (!mbedtls_base64_encode(text, room, &len, s.envelope, s.envelope_len))
    status = usb_stick_write(s.file_path, text, len);
  free(text);
  return status;
}

static void run_job(void) {
  switch (s.job) {
  case JOB_OPEN:
    s.status = usb_stick_open(LOOK_MS, &s.locked);
    break;
  case JOB_UNLOCK:
    s.status = usb_stick_unlock(s.password, unlock_tick, NULL);
    break;
  case JOB_CHECK:
    s.status = usb_stick_check();
    break;
  case JOB_LIST:
    s.status =
        usb_stick_list(s.path, MAX_LISTED, &s.entries, &s.count, &s.more);
    break;
  case JOB_READ:
    s.status = read_file();
    break;
  case JOB_SHEET:
    s.status = read_sheet();
    break;
  case JOB_LOOK_FOR_BACKUP:
    s.status = usb_stick_exists(s.file_path);
    break;
  case JOB_SAVE:
    s.status = save();
    break;
  case JOB_NONE:
    break;
  }
}

/* Whether nothing else is under way. The check of the stick does not count: it
 * is over at once. */
static bool is_free(void) {
  if (s.job == JOB_CHECK) {
    worker_task_wait();
    s.job = JOB_NONE;
  }
  return s.job == JOB_NONE && !s.next;
}

static void start_job(job_t job, const char *progress) {
  if (!is_free())
    return;
  s.job = job;
  s.job_done = false;
  s.status = STICK_NO_MEMORY;
  if (progress)
    s.progress = dialog_show_progress(TITLE, progress, DIALOG_STYLE_OVERLAY);
  // Unlocking computes all the time, the others mostly wait for the stick.
  bool started =
      job == JOB_UNLOCK
          ? worker_task_start("usb_stick", STACK_BYTES, run_job, &s.job_done)
          : worker_task_start_io("usb_stick", STACK_BYTES, run_job,
                                 &s.job_done);
  if (!started)
    s.job_done = true;
}

static void later(void (*next)(void)) {
  if (is_free())
    s.next = next;
}

// --- Page ----------------------------------------------------------------

static void forget_entries(void) {
  stick_fat_free_list(s.entries, s.count);
  s.entries = NULL;
  s.count = 0;
  free(s.shown);
  s.shown = NULL;
  s.shown_count = 0;
}

// LVGL gives the memory of a label back as it is.
static void wipe_label(lv_obj_t *label) {
  if (label) {
    char *text = lv_label_get_text(label);
    secure_memzero(text, strlen(text));
  }
}

static void clear_screen(void) {
  s.looking = false;
  s.message = NULL;
  wipe_label(s.text_label);
  s.text_label = NULL;
  if (s.input_shown)
    ui_text_input_destroy(&s.input);
  s.input_shown = false;
  if (s.menu)
    ui_menu_destroy(s.menu);
  s.menu = NULL;
  lv_obj_clean(s.screen);
}

static void close_stick(void) {
  usb_stick_close();
  s.open = false;
}

// Everything that came from the stick
static void forget_all(void) {
  clear_screen();
  forget_file();
  forget_entries();
  secure_memzero(s.password, sizeof(s.password));
  secure_memzero(s.path, sizeof(s.path));
  if (!s.backup)
    secure_memzero(s.file_path, sizeof(s.file_path));
  close_stick();
}

static void leave(void) {
  if (s.return_cb)
    s.return_cb();
}

static void leave_cb(lv_event_t *e) {
  (void)e;
  leave();
}

static void leave_dialog_cb(void *user_data) {
  (void)user_data;
  leave();
}

static void look_again_cb(void *user_data) {
  (void)user_data;
  start_looking();
}

// Starts over from the plug.
static void show_failure(stick_status_t status) {
  bool had_file = s.file != NULL;
  forget_all();
  dialog_show_info(TITLE,
                   status != STICK_NO_DEVICE ? status_text(status)
                   : had_file ? "The stick is no longer there. What Kern had "
                                "read from it is erased."
                              : "The stick is no longer there.",
                   look_again_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static bool is_lost(stick_status_t status) {
  return status == STICK_NO_DEVICE || status == STICK_IO ||
         status == STICK_USB_FAILED;
}

static void show_message(const char *text) {
  int32_t pad = theme_default_padding();
  clear_screen();
  theme_create_page_title(s.screen, TITLE);
  s.message = theme_create_label(s.screen, text, false);
  lv_obj_set_width(s.message, theme_screen_width() - 4 * pad);
  lv_label_set_long_mode(s.message, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s.message, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(s.message, theme_font_medium(), 0);
  lv_obj_center(s.message);
  ui_create_back_button(s.screen, leave_cb);
}

static void start_looking(void) {
  show_message("Looking for a USB stick...");
  s.looking = true;
  s.wait_until = lv_tick_get();
}

// --- BitLocker -----------------------------------------------------------

static void show_percent(void) {
  lv_label_set_text_fmt(s.message, "Unlocking the stick... %u%%",
                        (unsigned)s.percent);
}

static void unlock(void) {
  s.percent = 0;
  show_message("");
  show_percent();
  start_job(JOB_UNLOCK, NULL);
}

static void note_cb(void *user_data) {
  (void)user_data;
  ui_text_input_show(&s.input);
}

static void password_ready_cb(lv_event_t *e) {
  (void)e;
  if (!is_free())
    return;
  const char *text = lv_textarea_get_text(s.input.textarea);
  size_t len = strlen(text);
  if (!len || len > MAX_PASSWORD)
    return;
  memcpy(s.password, text, len + 1);
  later(unlock);
}

static void show_password(const char *note) {
  clear_screen();
  theme_create_page_title(s.screen, "BitLocker Password");
  ui_create_back_button(s.screen, leave_cb);
  ui_text_input_create(&s.input, s.screen, "Password of the stick", true,
                       password_ready_cb);
  lv_textarea_set_max_length(s.input.textarea, MAX_PASSWORD);
  s.input_shown = true;
  if (note)
    dialog_show_info(TITLE, note, note_cb, NULL, DIALOG_STYLE_OVERLAY);
}

// --- Folders -------------------------------------------------------------

static file_kind_t kind_of(const char *name) {
  static const struct {
    const char *end;
    file_kind_t kind;
  } kinds[] = {{".xlsx", FILE_XLSX}, {".xlsm", FILE_XLSX}, {".xls", FILE_XLSX},
               {".txt", FILE_TEXT},  {".csv", FILE_TEXT},  {".kef", FILE_KEF}};
  const char *end = strrchr(name, '.');
  for (size_t i = 0; end && i < sizeof(kinds) / sizeof(kinds[0]); i++)
    if (!strcasecmp(end, kinds[i].end))
      return kinds[i].kind;
  return FILE_OTHER;
}

static int by_name(const void *a, const void *b) {
  const stick_fat_entry_t *x = &s.entries[*(const size_t *)a];
  const stick_fat_entry_t *y = &s.entries[*(const size_t *)b];
  if (x->is_dir != y->is_dir)
    return x->is_dir ? -1 : 1;
  return strcasecmp(x->name, y->name);
}

static void listed(void) {
  s.shown = malloc((s.count + 1) * sizeof(*s.shown));
  if (!s.shown) {
    show_failure(STICK_NO_MEMORY);
    return;
  }
  s.shown_count = 0;
  for (size_t i = 0; i < s.count; i++)
    if (s.entries[i].is_dir || kind_of(s.entries[i].name) != FILE_OTHER)
      s.shown[s.shown_count++] = i;
  qsort(s.shown, s.shown_count, sizeof(*s.shown), by_name);
  s.first = 0;
  show_folder();
}

static void open_folder(void) {
  clear_screen();
  forget_file();
  forget_entries();
  start_job(JOB_LIST, "Reading the stick...");
}

// The folder above, or off the page
static void folder_back(void) {
  if (s.first) {
    s.first -= PER_PAGE;
    later(show_folder);
    return;
  }
  size_t len = strlen(s.path);
  if (len <= 1) {
    leave();
    return;
  }
  if (!is_free())
    return;
  do
    len--;
  while (s.path[len - 1] != '/');
  s.path[len] = '\0';
  later(open_folder);
}

static void more_cb(void) {
  if (is_free()) {
    s.first += PER_PAGE;
    later(s.book_open ? show_sheets : show_folder);
  }
}

static void entry_cb(void) {
  int index = ui_menu_get_selected(s.menu);
  if (index < 0 || s.first + (size_t)index >= s.shown_count || !is_free())
    return;
  const stick_fat_entry_t *entry = &s.entries[s.shown[s.first + (size_t)index]];
  int len = snprintf(s.file_path, sizeof(s.file_path), "%s%s%s", s.path,
                     entry->name, entry->is_dir ? "/" : "");
  if (len < 0 || (size_t)len >= sizeof(s.file_path)) {
    dialog_show_message(TITLE, "This folder is too deep for Kern.");
    return;
  }
  if (entry->is_dir) {
    memcpy(s.path, s.file_path, (size_t)len + 1);
    later(open_folder);
    return;
  }
  s.kind = kind_of(entry->name);
  start_job(JOB_READ, "Reading the file...");
}

static bool create_menu(const char *title, void (*back)(void)) {
  clear_screen();
  s.menu = ui_menu_create(s.screen, title, back);
  if (!s.menu)
    dialog_show_error_timeout("Not enough memory", s.return_cb, 0);
  return s.menu != NULL;
}

static void add_note(const char *text) {
  ui_menu_add_entry(s.menu, text, entry_cb);
  ui_menu_set_entry_enabled(s.menu, ui_menu_get_entry_count(s.menu) - 1, false);
}

// The last name in a path, which may end with "/"
static void last_name(const char *path, char *out, size_t size) {
  size_t end = strlen(path);
  if (end && path[end - 1] == '/')
    end--;
  size_t start = end;
  while (start && path[start - 1] != '/')
    start--;
  snprintf(out, size, "%.*s", (int)(end - start), path + start);
}

static void show_folder(void) {
  char name[MAX_PATH];
  last_name(s.path, name, sizeof(name));
  if (!create_menu(name[0] ? name : TITLE, folder_back))
    return;
  for (size_t i = s.first; i < s.shown_count && i < s.first + PER_PAGE; i++) {
    const stick_fat_entry_t *entry = &s.entries[s.shown[i]];
    ui_menu_add_entry_with_icon(
        s.menu, entry->is_dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE,
        entry->name, entry_cb);
  }
  if (s.first + PER_PAGE < s.shown_count)
    ui_menu_add_entry(s.menu, "More...", more_cb);
  else if (!s.shown_count)
    add_note("No .xlsx, .txt or .kef file here");
  else if (s.more)
    add_note("Too many files to show them all");
  korean_font_apply(s.screen);
  ui_menu_show(s.menu);
}

// --- Sheets --------------------------------------------------------------

static void sheets_back(void) {
  if (!is_free())
    return;
  if (s.first) {
    s.first -= PER_PAGE;
    later(show_sheets);
    return;
  }
  later(open_folder);
}

static void sheet_cb(void) {
  int index = ui_menu_get_selected(s.menu);
  if (index < 0 || s.first + (size_t)index >= s.book.sheet_count || !is_free())
    return;
  s.sheet = s.first + (size_t)index;
  start_job(JOB_SHEET, "Reading the sheet...");
}

static void show_sheets(void) {
  if (!create_menu("Sheets", sheets_back))
    return;
  for (size_t i = s.first; i < s.book.sheet_count && i < s.first + PER_PAGE;
       i++)
    ui_menu_add_entry(s.menu, s.book.sheets[i].name, sheet_cb);
  if (s.first + PER_PAGE < s.book.sheet_count)
    ui_menu_add_entry(s.menu, "More...", more_cb);
  korean_font_apply(s.screen);
  ui_menu_show(s.menu);
}

// --- Text ----------------------------------------------------------------

// Where the page that starts at this place ends: behind a line, if it can
static size_t page_end(size_t start) {
  size_t len = strlen(s.text + start);
  if (len <= PAGE_BYTES)
    return start + len;
  size_t end = start + PAGE_BYTES;
  while (end > start && s.text[end - 1] != '\n')
    end--;
  if (end > start)
    return end;
  end = start + PAGE_BYTES;
  while (((unsigned char)s.text[end] & 0xC0) == 0x80)
    end--; // Not inside of a letter
  return end;
}

static void text_back_cb(lv_event_t *e) {
  (void)e;
  if (!is_free())
    return;
  if (s.book_open && s.book.sheet_count > 1) {
    forget_sheet();
    later(show_sheets);
  } else {
    later(open_folder);
  }
}

static void previous_cb(lv_event_t *e) {
  (void)e;
  size_t at = 0;
  if (!is_free() || !s.text_at)
    return;
  while (page_end(at) < s.text_at)
    at = page_end(at);
  s.text_at = at;
  later(show_text);
}

static void next_cb(lv_event_t *e) {
  (void)e;
  size_t end = page_end(s.text_at);
  if (!is_free() || !s.text[end])
    return;
  s.text_at = end;
  later(show_text);
}

static lv_obj_t *add_button(const char *text, bool primary, lv_align_t align,
                            lv_event_cb_t cb) {
  lv_obj_t *button = lv_btn_create(s.screen);
  theme_apply_touch_button(button, primary);
  lv_obj_set_height(button, theme_corner_button_height());
  int32_t pad = theme_small_padding();
  bool left = align == LV_ALIGN_BOTTOM_LEFT;
  lv_obj_align(button, align, left ? pad : -pad,
               align == LV_ALIGN_TOP_RIGHT ? pad : -pad);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *label = lv_label_create(button);
  lv_label_set_text(label, text);
  theme_apply_button_label(label, false);
  lv_obj_set_style_text_font(label, theme_font_small(), 0);
  lv_obj_center(label);
  return button;
}

static void load_seed_cb(lv_event_t *e);

static void show_text(void) {
  char name[MAX_PATH];
  clear_screen();
  if (s.kind == FILE_XLSX)
    snprintf(name, sizeof(name), "%s", s.book.sheets[s.sheet].name);
  else
    last_name(s.file_path, name, sizeof(name));
  size_t end = page_end(s.text_at);
  bool paged = s.text_at || s.text[end];

  int32_t pad = theme_default_padding();
  int32_t bar = theme_corner_button_height() + 2 * theme_small_padding();
  lv_obj_t *box = lv_obj_create(s.screen);
  theme_apply_transparent_container(box);
  lv_obj_set_pos(box, 0, bar);
  lv_obj_set_size(box, theme_screen_width(),
                  theme_screen_height() - bar - (paged ? bar : 0));
  lv_obj_set_style_pad_hor(box, 2 * pad, 0);
  lv_obj_set_style_pad_ver(box, pad, 0);
  lv_obj_set_scroll_dir(box, LV_DIR_VER);

  char keep = s.text[end];
  s.text[end] = '\0';
  s.text_label = theme_create_label(
      box, s.text[s.text_at] ? s.text + s.text_at : "Nothing in here", false);
  s.text[end] = keep;
  lv_obj_set_width(s.text_label, LV_PCT(100));
  lv_label_set_long_mode(s.text_label, LV_LABEL_LONG_WRAP);

  lv_obj_t *title = theme_create_page_title(s.screen, name);
  ui_create_back_button(s.screen, text_back_cb);
  int32_t side = theme_corner_button_width();
  if (s.found.count) {
    lv_obj_t *load =
        add_button("Load seed", true, LV_ALIGN_TOP_RIGHT, load_seed_cb);
    lv_obj_update_layout(load);
    side = lv_obj_get_width(load);
  }
  // Between the buttons, on one line
  lv_obj_set_width(title, theme_screen_width() - 2 * side - 4 * pad);
  lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_height(title, lv_font_get_line_height(theme_font_medium()));
  if (s.text_at)
    add_button(LV_SYMBOL_LEFT " Before", false, LV_ALIGN_BOTTOM_LEFT,
               previous_cb);
  if (s.text[end])
    add_button("Next " LV_SYMBOL_RIGHT, false, LV_ALIGN_BOTTOM_RIGHT, next_cb);
  korean_font_apply(s.screen);
}

// --- Seeds ---------------------------------------------------------------

static size_t word_count(const char *mnemonic) {
  size_t count = 1;
  for (; *mnemonic; mnemonic++)
    count += *mnemonic == ' ';
  return count;
}

static bool is_named(size_t i) {
  return seed_find_has_fingerprint(&s.found, s.fingerprints[i]);
}

static void load_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    later(hand_over);
  else if (!s.text) // An encrypted backup, with no page behind the question
    leave();
}

static void ask_to_load(size_t i) {
  char text[320];
  s.chosen = i;
  int len =
      snprintf(text, sizeof(text), "%u words found.\nTheir fingerprint: %s\n\n",
               (unsigned)word_count(s.found.mnemonics[i]), s.fingerprints[i]);
  size_t left = sizeof(text) - (size_t)len;
  if (is_named(i))
    snprintf(text + len, left,
             "It is the same as in the file.\n\nLoad this seed?");
  else if (s.found.fingerprint_count)
    snprintf(text + len, left,
             "The file says %s, which is ANOTHER one. A passphrase can be the "
             "reason, or a wrong word.\n\nLoad this seed all the same?",
             s.found.fingerprints[0]);
  else
    snprintf(text + len, left,
             "The file names no fingerprint to compare it with.\n\nLoad this "
             "seed?");
  if (is_named(i) || !s.found.fingerprint_count)
    dialog_show_confirm(text, load_confirm_cb, NULL, DIALOG_STYLE_OVERLAY);
  else
    dialog_show_danger_confirm(text, load_confirm_cb, NULL,
                               DIALOG_STYLE_OVERLAY);
}

static void seed_cb(void) {
  int index = ui_menu_get_selected(s.menu);
  if (index >= 0 && (size_t)index < s.found.count && is_free())
    ask_to_load((size_t)index);
}

static void seeds_back(void) { later(show_text); }

static void show_seeds(void) {
  if (!create_menu("Which Seed?", seeds_back))
    return;
  for (size_t i = 0; i < s.found.count; i++) {
    char text[64];
    snprintf(text, sizeof(text), "%u words, %s%s",
             (unsigned)word_count(s.found.mnemonics[i]), s.fingerprints[i],
             is_named(i) ? " " LV_SYMBOL_OK : "");
    ui_menu_add_entry(s.menu, text, seed_cb);
  }
  ui_menu_show(s.menu);
}

static void load_seed_cb(lv_event_t *e) {
  (void)e;
  if (!is_free())
    return;
  if (s.found.count == 1)
    ask_to_load(0);
  else
    later(show_seeds);
}

static void loaded_return_cb(void) {
  key_confirmation_page_destroy();
  leave();
}

static void loaded_success_cb(void) {
  key_confirmation_page_destroy();
  if (s.success_cb)
    s.success_cb();
}

// The mnemonic goes on, and all else is forgotten.
static void hand_over(void) {
  char *mnemonic = s.found.mnemonics[s.chosen];
  s.found.mnemonics[s.chosen] = s.found.mnemonics[s.found.count - 1];
  s.found.mnemonics[--s.found.count] = NULL;
  forget_all();
  if (s.select_cb) {
    // Removes this page if it takes the mnemonic
    (void)s.select_cb(mnemonic, leave);
  } else {
    key_confirmation_page_create(lv_screen_active(), loaded_return_cb,
                                 loaded_success_cb, mnemonic, strlen(mnemonic));
    key_confirmation_page_show();
  }
  SECURE_FREE_STRING(mnemonic);
}

// --- Encrypted backups ---------------------------------------------------

static void decrypt_return_cb(void) {
  kef_decrypt_page_destroy();
  leave();
}

static void decrypted_cb(const uint8_t *data, size_t len) {
  char mfp[MNEMONIC_MFP_SIZE];
  (void)mnemonic_mfp_split((const char *)data, len, mfp);
  char *mnemonic = mnemonic_qr_to_mnemonic((const char *)data, len, NULL);
  kef_decrypt_page_destroy();
  if (!mnemonic) {
    dialog_show_error_timeout("Could not read the mnemonic", leave, 0);
    return;
  }
  forget_sheet();
  s.found.mnemonics[0] = mnemonic;
  s.found.count = 1;
  s.chosen = 0;
  if (!mfp[0]) { // Saved without one
    hand_over();
    return;
  }
  memcpy(s.found.fingerprints[0], mfp, sizeof(mfp));
  s.found.fingerprint_count = 1;
  if (key_mnemonic_fingerprint_hex(mnemonic, s.fingerprints[0])) {
    ask_to_load(0);
  } else {
    forget_sheet();
    dialog_show_error_timeout("Could not read the mnemonic", leave, 0);
  }
}

// The stick is not needed any more.
static void open_backup(void) {
  size_t len = 0;
  uint8_t *envelope = kef_envelope_from_bytes(s.file, s.file_len, &len);
  if (!envelope) {
    forget_file();
    dialog_show_error_timeout("This is not an encrypted backup", NULL, 0);
    return;
  }
  forget_all();
  kef_decrypt_page_create(lv_screen_active(), decrypt_return_cb, decrypted_cb,
                          envelope, len);
  kef_decrypt_page_show();
  free(envelope);
}

static void encrypt_return_cb(void) {
  kef_encrypt_page_destroy();
  s.encrypting = false;
  leave();
}

static void encrypted(void) {
  kef_encrypt_page_destroy();
  s.encrypting = false;
  start_looking();
}

static void encrypt_success_cb(const char *id, const uint8_t *envelope,
                               size_t len) {
  free(s.envelope);
  s.envelope = malloc(len);
  if (!s.envelope) {
    dialog_show_error_timeout("Not enough memory", s.return_cb, 0);
    return;
  }
  memcpy(s.envelope, envelope, len);
  s.envelope_len = len;
  storage_sanitize_id(id, s.backup_name, sizeof(s.backup_name));
  snprintf(s.file_path, sizeof(s.file_path), BACKUP_DIR "%s.kef",
           s.backup_name);
  s.next = encrypted;
}

static void encrypt(void) {
  char *mnemonic = NULL;
  size_t len = 0;
  char *data = NULL;
  if (key_get_mnemonic(&mnemonic) && key_get_fingerprint_hex(s.backup_mfp))
    data = mnemonic_with_mfp(mnemonic, s.backup_mfp, &len);
  SECURE_FREE_STRING(mnemonic);
  if (!data) {
    dialog_show_error_timeout("Could not read the mnemonic", s.return_cb, 0);
    return;
  }
  clear_screen();
  s.encrypting = true;
  kef_encrypt_page_create_named(lv_screen_active(), encrypt_return_cb,
                                encrypt_success_cb, (const uint8_t *)data, len,
                                STORAGE_MAX_SANITIZED_ID_LEN, true);
  SECURE_FREE_BUFFER(data, len);
}

static void save_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    start_job(JOB_SAVE, "Saving...\nLeave the stick in.");
  else
    leave();
}

// --- Results -------------------------------------------------------------

static void opened(void) {
  if (s.status != STICK_OK) {
    lv_label_set_text(s.message, status_text(s.status));
    s.wait_until =
        lv_tick_get() +
        (s.status == STICK_NO_DEVICE ? LOOK_AGAIN_MS : SAME_FAULT_MS);
    return;
  }
  s.looking = false;
  s.open = true;
  if (s.backup && s.locked) {
    forget_all();
    dialog_show_info(TITLE,
                     "This stick is locked with BitLocker. Kern reads such "
                     "sticks but never writes to them.\nUse another stick, "
                     "with FAT32 or exFAT.",
                     look_again_cb, NULL, DIALOG_STYLE_OVERLAY);
  } else if (s.backup) {
    start_job(JOB_LOOK_FOR_BACKUP, NULL);
  } else if (s.locked) {
    show_password(NULL);
  } else {
    strcpy(s.path, "/");
    open_folder();
  }
}

static void unlocked(void) {
  secure_memzero(s.password, sizeof(s.password));
  if (s.status == STICK_OK) {
    strcpy(s.path, "/");
    open_folder();
  } else if (s.status == STICK_WRONG_PASSWORD) {
    show_password("Wrong password.");
  } else {
    show_failure(s.status);
  }
}

static void file_read(void) {
  if (is_lost(s.status)) {
    show_failure(s.status);
    return;
  }
  if (s.status != STICK_OK) {
    forget_file();
    dialog_show_message(TITLE, status_text(s.status));
    return;
  }
  s.text_at = 0;
  if (s.kind == FILE_KEF) {
    open_backup();
  } else if (s.text) {
    show_text();
  } else {
    s.first = 0;
    show_sheets();
  }
}

static void sheet_read(void) {
  s.text_at = 0;
  if (s.status == STICK_OK)
    show_text();
  else
    dialog_show_message(TITLE, status_text(s.status));
}

static void looked_for_backup(void) {
  if (s.status == STICK_NOT_FOUND)
    save_confirm_cb(true, NULL);
  else if (s.status == STICK_OK)
    dialog_show_danger_confirm(
        "A file with this name is already on the stick, maybe of another seed. "
        "Overwrite it?",
        save_confirm_cb, NULL, DIALOG_STYLE_OVERLAY);
  else
    show_failure(s.status);
}

static void saved(void) {
  if (s.status != STICK_OK) {
    show_failure(s.status);
    return;
  }
  forget_all();
  char text[256];
  snprintf(text, sizeof(text),
           "Encrypted backup saved to the USB stick as:\n%s.kef\nThe "
           "fingerprint %s is inside, encrypted too.\nChecked by reading it "
           "back. You can take the stick out.",
           s.backup_name, s.backup_mfp);
  dialog_show_info("Saved", text, leave_dialog_cb, NULL, DIALOG_STYLE_OVERLAY);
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
  case JOB_UNLOCK:
    unlocked();
    break;
  case JOB_LIST:
    if (s.status == STICK_OK)
      listed();
    else
      show_failure(s.status);
    break;
  case JOB_READ:
    file_read();
    break;
  case JOB_SHEET:
    sheet_read();
    break;
  case JOB_LOOK_FOR_BACKUP:
    looked_for_backup();
    break;
  case JOB_SAVE:
    saved();
    break;
  case JOB_CHECK:
    s.wait_until = lv_tick_get() + CHECK_MS;
    if (s.status == STICK_NO_DEVICE)
      show_failure(s.status);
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
    else if (s.job == JOB_UNLOCK)
      show_percent();
  } else if (s.next) {
    void (*next)(void) = s.next;
    s.next = NULL;
    next();
  } else if ((s.looking || s.open) &&
             (int32_t)(lv_tick_get() - s.wait_until) >= 0) {
    start_job(s.looking ? JOB_OPEN : JOB_CHECK, NULL);
  }
}

// --- What is needed ------------------------------------------------------

static void guide_next_cb(lv_event_t *e) {
  (void)e;
  later(s.backup ? encrypt : start_looking);
}

static void show_guide(void) {
  static const char *const load_lines[] = {
      LV_SYMBOL_USB "  A USB stick with FAT32 or exFAT. Plug it into the USB "
                    "port that does not power Kern.",
      LV_SYMBOL_KEYBOARD "  If it is locked with BitLocker, have its password "
                         "ready. Kern only reads such a stick.",
      LV_SYMBOL_FILE
      "  Kern opens Excel (.xlsx), text (.txt, .csv) and its own "
      "encrypted backups (.kef).",
      LV_SYMBOL_EYE_CLOSE "  What it reads stays in RAM and is erased when you "
                          "leave, or pull the stick out.",
      NULL,
  };
  static const char *const backup_lines[] = {
      LV_SYMBOL_USB "  A plain USB stick with FAT32 or exFAT, not one that is "
                    "locked with BitLocker.",
      LV_SYMBOL_EYE_CLOSE "  First choose a file name and a password. Kern "
                          "encrypts the words and the fingerprint with it.",
      LV_SYMBOL_WARNING "  Then plug the stick into the USB port that does not "
                        "power Kern.",
      LV_SYMBOL_COPY "  Sticks can fail and passwords get lost. Keep another "
                     "backup of your words.",
      NULL,
  };
  int32_t pad = theme_default_padding();
  int32_t top = theme_corner_button_height() + 2 * theme_small_padding();
  int32_t line = lv_font_get_line_height(theme_font_small());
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
  for (const char *const *text = s.backup ? backup_lines : load_lines; *text;
       text++) {
    lv_obj_t *label = theme_create_label(column, *text, false);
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
  session_cleanup_register(usb_stick_page_destroy);
  s.return_cb = return_cb;
  s.screen = theme_create_page_container(parent);
  s.timer = lv_timer_create(timer_cb, POLL_MS, NULL);
  show_guide();
}

void usb_stick_page_create_for_backup(lv_obj_t *parent,
                                      void (*return_cb)(void)) {
  if (!parent)
    return;
  s.backup = true;
  create(parent, return_cb);
}

void usb_stick_page_create_for_loading(lv_obj_t *parent,
                                       void (*return_cb)(void),
                                       void (*success_cb)(void)) {
  if (!parent)
    return;
  s.success_cb = success_cb;
  create(parent, return_cb);
}

void usb_stick_page_create_for_selection(lv_obj_t *parent,
                                         void (*return_cb)(void),
                                         usb_stick_select_cb_t select_cb) {
  if (!parent || !select_cb)
    return;
  s.select_cb = select_cb;
  create(parent, return_cb);
}

void usb_stick_page_show(void) { ui_show(s.screen); }

void usb_stick_page_hide(void) { ui_hide(s.screen); }

void usb_stick_page_destroy(void) {
  session_cleanup_unregister(usb_stick_page_destroy);
  if (!s.screen)
    return;
  if (s.timer)
    lv_timer_delete(s.timer);
  if (s.job != JOB_NONE) {
    s.stop = true;
    if (s.job != JOB_SAVE) // Half a file could harm the others.
      stick_link_cancel();
    worker_task_wait();
  }
  if (s.encrypting)
    kef_encrypt_page_destroy();
  ui_delete_obj(&s.progress);
  forget_all();
  ui_delete_obj(&s.screen);
  free(s.envelope);
  secure_memzero(&s, sizeof(s));
}
