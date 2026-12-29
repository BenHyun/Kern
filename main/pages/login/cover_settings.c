// Calculator cover settings: set, change and remove its code

#include "cover_settings.h"
#include "../../core/settings.h"
#include "../../ui/dialog.h"
#include "../../ui/menu.h"
#include "../../ui/numeric_keypad.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/session_cleanup.h"
#include "../cover.h"

static ui_menu_t *menu = NULL;
static lv_obj_t *screen = NULL;
static ui_numeric_keypad_t *keypad = NULL;
static uint32_t new_code = 0;
static void (*return_callback)(void) = NULL;

static void rebuild_menu(void);

static void open_keypad(const char *title, ui_numeric_keypad_submit_cb submit) {
  ui_numeric_keypad_open(&keypad,
                         &(ui_numeric_keypad_config_t){
                             .title = title,
                             .min_value = COVER_CODE_MIN,
                             .max_value = COVER_CODE_MAX,
                             .max_digits = 9,
                             .invalid_message = "Use 4 to 9 digits, and do not "
                                                "start with 0",
                             .submit_cb = submit,
                         });
}

static void repeated_cb(uint32_t code, void *user_data) {
  (void)user_data;
  bool same = code == new_code;
  new_code = 0;
  if (!same) {
    dialog_show_error_timeout("The codes are not the same. Nothing changed.",
                              NULL, 0);
    return;
  }
  if (settings_set_cover_code(code) != ESP_OK) {
    dialog_show_error_timeout("Could not save the code", NULL, 0);
    return;
  }
  rebuild_menu();
  dialog_show_info("Cover is on",
                   "From the next start, and whenever the screensaver would "
                   "come up, the screen shows a calculator.\n\n"
                   "Type your code and press = to open Kern.",
                   NULL, NULL, DIALOG_STYLE_OVERLAY);
}

static void entered_cb(uint32_t code, void *user_data) {
  (void)user_data;
  new_code = code;
  open_keypad("Repeat Code", repeated_cb);
}

static void explained_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    open_keypad("New Code", entered_cb);
}

static void set_code_cb(void) {
  dialog_show_confirm(
      "Hide Kern behind a calculator?\n\n"
      "You will choose a code of 4 to 9 digits that opens it. Do not use your "
      "PIN: the code is typed in plain sight.\n\n"
      "The cover only hides Kern, so set a PIN too. If you forget the code, "
      "the only way back in is to erase the whole device.",
      explained_cb, NULL, DIALOG_STYLE_FULLSCREEN);
}

static void turn_off_cb(void) {
  if (settings_set_cover_code(0) != ESP_OK) {
    dialog_show_error_timeout("Could not turn the cover off", NULL, 0);
    return;
  }
  rebuild_menu();
}

static void back_cb(void) {
  if (return_callback)
    return_callback();
}

static void rebuild_menu(void) {
  if (menu)
    ui_menu_destroy(menu);
  menu = ui_menu_create(screen, "Calculator Cover", back_cb);
  if (cover_is_enabled()) {
    ui_menu_add_entry(menu, "Change Code", set_code_cb);
    ui_menu_add_entry(menu, "Turn Off", turn_off_cb);
  } else {
    ui_menu_add_entry(menu, "Turn On", set_code_cb);
  }
  ui_menu_show(menu);
}

void cover_settings_page_create(lv_obj_t *parent, void (*return_cb)(void)) {
  session_cleanup_register(cover_settings_page_destroy);
  menu = NULL;
  return_callback = return_cb;
  screen = theme_create_page_container(parent);
  rebuild_menu();
}

void cover_settings_page_destroy(void) {
  session_cleanup_unregister(cover_settings_page_destroy);
  ui_numeric_keypad_close(&keypad);
  if (menu)
    ui_menu_destroy(menu);
  menu = NULL;
  ui_delete_obj(&screen);
  new_code = 0;
  return_callback = NULL;
}
