// Session lock — inactivity screensaver and lock/power-off routing

#include "session_lock.h"
#include "../core/nvs_secure.h"
#include "../core/pin.h"
#include "../core/settings.h"
#include "../core/wallet.h"
#include "../ui/dialog.h"
#include "../ui/display_cleanup.h"
#include "../ui/session.h"
#include "../utils/session_cleanup.h"
#include "../utils/worker_task.h"
#include "cover.h"
#include "disclaimer.h"
#include "firmware_choice.h"
#include "login/login.h"
#include "pin/pin_page.h"
#include "screensaver.h"
#include <bsp/pmic.h>
#include <esp_log.h>
#ifdef ESP_PLATFORM
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

static const char *TAG = "SESSION_LOCK";

static bool device_locked = false;

static void login_now(void) { login_page_create(lv_screen_active()); }

static void choose_firmware(void) { firmware_choice_gate(login_now); }

// Gating the login page rather than boot itself keeps the disclaimer
// unskippable: an idle timeout at the dialog locks the device, and the login
// page it eventually returns to is behind the same gate.
static void unlock_finished(void) {
  device_locked = false;
  disclaimer_gate(choose_firmware);
}

// ---------------------------------------------------------------------------
// One-time migration: a PIN stored in plaintext NVS (set before storage
// encryption existed) survives reflashing, since flashing never erases the
// nvs partition. A stored PIN implies encrypted NVS, so after a successful
// unlock the user must re-run PIN setup through the encryption provisioning;
// declining removes the PIN.
// ---------------------------------------------------------------------------

static bool migration_pending(void) {
  return pin_is_configured() && !nvs_secure_is_encrypted();
}

// Declining the migration is meant to leave the device with no PIN. If the
// removal fails the PIN is still set, so say so rather than letting the user
// believe it is gone, and say it last: the login page would cover it.
static void finish_without_pin(void) {
  esp_err_t err = pin_remove();
  unlock_finished();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "PIN removal failed: %s", esp_err_to_name(err));
    dialog_show_error_timeout("Could not remove the PIN - it is still set",
                              NULL, 0);
  }
}

static void migration_setup_done(void) {
  pin_page_destroy();
  unlock_finished();
}

static void migration_setup_cancel(void) {
  pin_page_destroy();
  finish_without_pin();
}

static void migration_confirm_result(bool confirmed, void *user_data) {
  (void)user_data;
  if (!confirmed) {
    finish_without_pin();
    return;
  }
  pin_page_create(lv_screen_active(), PIN_PAGE_SETUP, migration_setup_done,
                  migration_setup_cancel);
}

static void post_unlock_cb(void) {
  pin_page_destroy();
  if (migration_pending()) {
    dialog_show_confirm(
        "Storage encryption upgrade\n\n"
        "This firmware stores the PIN in encrypted storage. Your PIN was "
        "saved by an older version and must be set up again.\n\n"
        "Declining removes the PIN.",
        migration_confirm_result, NULL, DIALOG_STYLE_FULLSCREEN);
    return;
  }
  unlock_finished();
}

static void lock_dismissed_cb(void) {
  if (pin_is_configured()) {
    pin_page_create(lv_screen_active(), PIN_PAGE_UNLOCK, post_unlock_cb, NULL);
  } else {
    unlock_finished();
  }
}

#ifdef ESP_PLATFORM
/* Left alone below the scrub's own frame: an interrupt saves the interrupted
 * context on this stack before switching to the ISR stack. */
#define STACK_SCRUB_MARGIN 1024
/* FreeRTOS's tskSTACK_FILL_BYTE: the overflow canary at the stack's end and
 * the high-water mark both expect it. */
#define STACK_SCRUB_FILL 0xa5

/* Below the live frames, the calling task's stack still holds what deeper
 * calls left there: words, entropy and keys from mnemonic entry, signing or
 * key derivation. Nothing else ever overwrites it. */
static void __attribute__((noinline)) scrub_unused_stack(void) {
  uint8_t here;
  uintptr_t end = (uintptr_t)&here;
  volatile uint8_t *p = (volatile uint8_t *)xTaskGetStackStart(NULL);
  if (!p || end <= (uintptr_t)p + STACK_SCRUB_MARGIN)
    return;
  end -= STACK_SCRUB_MARGIN;
  while ((uintptr_t)p < end)
    *p++ = STACK_SCRUB_FILL;
}
#else
static void scrub_unused_stack(void) {}
#endif

// ---------------------------------------------------------------------------
// Calculator cover (cover.h). When the owner has set a code it stands in for
// everything that shows what the device is before it is opened: the logo at
// start, the screensaver and the lock face.
// ---------------------------------------------------------------------------

/* Someone playing with the calculator keeps the device active, which must not
 * keep the session behind it open. */
static lv_timer_t *away_timer = NULL;

static void stop_away_timer(void) {
  if (away_timer)
    lv_timer_delete(away_timer);
  away_timer = NULL;
}

static void session_expired_handler(void);

static void away_timer_cb(lv_timer_t *timer) {
  (void)timer;
  session_expired_handler();
}

static void remove_cover(void) {
  stop_away_timer();
  cover_destroy();
}

static void cover_session(void) {
  cover_create(stop_away_timer);
  uint32_t timeout_sec = settings_get_session_timeout();
  if (timeout_sec)
    away_timer = lv_timer_create(away_timer_cb, timeout_sec * 1000, NULL);
}

void session_lock_now(void) {
  // A locked device may still have a partially entered PIN to discard.
  device_locked = true;
  // Tear down a plain screensaver before cleaning the screen, otherwise its
  // statics would dangle and the lock-face create below would touch freed
  // objects.
  screensaver_destroy();
  remove_cover();
  // Workers never call LVGL. Join them before deleting poll timers or buffers.
  worker_task_wait();
  session_cleanup_run();
  wallet_unload();
  lv_obj_clean(lv_screen_active());
  ui_display_scrub();
  if (cover_is_enabled())
    cover_create(lock_dismissed_cb);
  else
    screensaver_create(lv_screen_active(), lock_dismissed_cb,
                       pin_is_configured() ? "Locked" : "Unloaded");
  // Finish the clean frame before attempting power-off (USB can keep us on).
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(NULL);
  scrub_unused_stack();
}

void session_lock_dismiss(void) {
  screensaver_destroy();
  remove_cover();
  lock_dismissed_cb();
}

static void session_expired_handler(void) {
  session_lock_now();
  if (bsp_pmic_can_power_off())
    bsp_pmic_power_off();
}

static void screensaver_trigger_handler(void) {
  if (screensaver_is_active() || cover_is_active())
    return;
  if (cover_is_enabled())
    cover_session();
  else
    screensaver_create(lv_screen_active(), NULL, NULL);
}

void session_lock_reload_settings(void) {
  session_set_screensaver_timeout(settings_get_screensaver_timeout());
  session_set_timeout(settings_get_session_timeout());
}

void session_lock_init(void) {
  session_init(screensaver_trigger_handler, session_expired_handler);
  session_lock_reload_settings();
}

void session_lock_boot_gate(lv_obj_t *screen) {
  if (cover_is_enabled()) {
    device_locked = true;
    cover_create(lock_dismissed_cb);
    return;
  }
  if (pin_is_configured()) {
    device_locked = true;
    pin_page_create(screen, PIN_PAGE_UNLOCK, post_unlock_cb, NULL);
  } else {
    unlock_finished();
  }
}
