// Backup Menu Page

#include "backup_menu.h"
#include "../../../core/storage.h"
#include "../../../ui/assets/icons.h"
#include "../../../ui/dialog.h"
#include "../../../ui/menu.h"
#include "../../../ui/nav.h"
#include "../../../ui/theme_widgets.h"
#include "../../../utils/session_cleanup.h"
#include "../../shared/smartcard_page.h"
#include "../../shared/usb_stick_page.h"
#include "../../store_mnemonic.h"
#include "mnemonic_plate.h"
#include "mnemonic_qr.h"
#include "mnemonic_words.h"
#include <lvgl.h>
#include <stdint.h>
#include <string.h>

static struct {
  ui_menu_t *menu;
  lv_obj_t *screen;
  void (*return_callback)(void);
} s;

/* --- Child page adapters --- */

UI_NAV_SIMPLE_OPS(mnemonic_words_ops, mnemonic_words_page);
UI_NAV_SIMPLE_OPS(mnemonic_qr_ops, mnemonic_qr_page);
UI_NAV_SIMPLE_OPS(mnemonic_plate_ops, mnemonic_plate_page);

static void blank_plate_nav_create(lv_obj_t *parent, void (*return_cb)(void),
                                   void *arg) {
  (void)arg;
  mnemonic_blank_plate_page_create(parent, return_cb);
}
static const ui_page_ops_t blank_plate_ops = {
    .create = blank_plate_nav_create,
    .show = mnemonic_plate_page_show,
    .hide = mnemonic_plate_page_hide,
    .destroy = mnemonic_plate_page_destroy,
};

static void store_mnemonic_nav_create(lv_obj_t *parent, void (*return_cb)(void),
                                      void *arg) {
  storage_location_t loc = (storage_location_t)(uintptr_t)arg;
  store_mnemonic_page_create(parent, return_cb, loc);
}
static const ui_page_ops_t store_mnemonic_ops = {
    .create = store_mnemonic_nav_create,
    .show = store_mnemonic_page_show,
    .hide = store_mnemonic_page_hide,
    .destroy = store_mnemonic_page_destroy,
};

static void smartcard_nav_create(lv_obj_t *parent, void (*return_cb)(void),
                                 void *arg) {
  (void)arg;
  smartcard_page_create_for_backup(parent, return_cb);
}
static const ui_page_ops_t smartcard_ops = {
    .create = smartcard_nav_create,
    .show = smartcard_page_show,
    .hide = smartcard_page_hide,
    .destroy = smartcard_page_destroy,
};

static void usb_stick_nav_create(lv_obj_t *parent, void (*return_cb)(void),
                                 void *arg) {
  (void)arg;
  usb_stick_page_create_for_backup(parent, return_cb);
}
static const ui_page_ops_t usb_stick_ops = {
    .create = usb_stick_nav_create,
    .show = usb_stick_page_show,
    .hide = usb_stick_page_hide,
    .destroy = usb_stick_page_destroy,
};

/* --- Menu callbacks --- */

static void danger_confirm_cb(bool confirmed, void *user_data) {
  if (!confirmed || !user_data)
    return;
  ui_nav_push((const ui_page_ops_t *)user_data, NULL);
}

static void warn_and_push(const ui_page_ops_t *ops) {
  dialog_show_danger_confirm(DIALOG_SENSITIVE_DATA_WARNING, danger_confirm_cb,
                             (void *)ops, DIALOG_STYLE_OVERLAY);
}

static void menu_words_cb(void) { warn_and_push(&mnemonic_words_ops); }
static void menu_qr_cb(void) { warn_and_push(&mnemonic_qr_ops); }
static void menu_plate_cb(void) { warn_and_push(&mnemonic_plate_ops); }
static void menu_blank_plate_cb(void) { warn_and_push(&blank_plate_ops); }

static void menu_save_flash_cb(void) {
  ui_nav_push(&store_mnemonic_ops, (void *)(uintptr_t)STORAGE_FLASH);
}

static void menu_save_sd_cb(void) {
  ui_nav_push(&store_mnemonic_ops, (void *)(uintptr_t)STORAGE_SD);
}

static void menu_smartcard_cb(void) { ui_nav_push(&smartcard_ops, NULL); }

static void menu_usb_stick_cb(void) { ui_nav_push(&usb_stick_ops, NULL); }

static void back_cb(void) {
  if (s.return_callback)
    s.return_callback();
}

void backup_menu_page_create(lv_obj_t *parent, void (*return_cb)(void)) {
  session_cleanup_register(backup_menu_page_destroy);
  if (!parent)
    return;

  s.return_callback = return_cb;
  s.screen = theme_create_page_container(parent);

  s.menu = ui_menu_create(s.screen, "Back Up", back_cb);
  if (!s.menu)
    return;

  ui_menu_add_entry_with_icon(s.menu, LV_SYMBOL_LIST, "Words", menu_words_cb);
  ui_menu_add_entry_with_icon(s.menu, ICON_QR_CODE, "QR Code", menu_qr_cb);
  ui_menu_add_entry_with_icon(s.menu, LV_SYMBOL_EDIT, "Metal Plate",
                              menu_plate_cb);
  ui_menu_add_entry_with_icon(s.menu, LV_SYMBOL_EDIT, "Blank Plate",
                              menu_blank_plate_cb);
  ui_menu_add_entry_with_icon(s.menu, LV_SYMBOL_DRIVE, "Save to Flash",
                              menu_save_flash_cb);
  ui_menu_add_entry_with_icon(s.menu, ICON_SD_CARD, "Save to SD",
                              menu_save_sd_cb);
  ui_menu_add_entry_with_icon(s.menu, LV_SYMBOL_USB, "Save to Smart Card",
                              menu_smartcard_cb);
  ui_menu_add_entry_with_icon(s.menu, LV_SYMBOL_USB, "Save to USB Stick",
                              menu_usb_stick_cb);
}

void backup_menu_page_show(void) {
  ui_show(s.screen);
  ui_menu_show(s.menu);
}

void backup_menu_page_hide(void) {
  ui_hide(s.screen);
  ui_menu_hide(s.menu);
}

void backup_menu_page_destroy(void) {
  session_cleanup_unregister(backup_menu_page_destroy);
  if (s.menu)
    ui_menu_destroy(s.menu);
  ui_delete_obj(&s.screen);
  memset(&s, 0, sizeof(s));
}
