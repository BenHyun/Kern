#include "firmware_choice.h"

#include "../core/dual_boot.h"
#include "../project.h"
#include "../ui/assets/icons.h"
#include "../ui/dialog.h"
#include "../ui/input_helpers.h"
#include "../ui/menu.h"
#include "../ui/nav.h"
#include "../ui/theme_widgets.h"
#include "../utils/worker_task.h"
#include <lvgl.h>

#define TASK_STACK_SIZE 16384
#define POLL_MS 50

static struct {
  lv_obj_t *screen;
  ui_menu_t *menu;
  lv_obj_t *progress;
  lv_timer_t *poll;
} s;
static void (*chosen_cb)(void);
static volatile bool done;
static esp_err_t result;

static void check_goldfish(void) { result = dual_boot_check_goldfish(); }

static void stop_poll(void) {
  if (s.poll)
    lv_timer_delete(s.poll);
  s.poll = NULL;
  ui_delete_obj(&s.progress);
}

static void failed(void) {
  dialog_show_info("Error",
                   "Goldfish could not be started. Install the combined "
                   "firmware again.",
                   NULL, NULL, DIALOG_STYLE_OVERLAY);
}

static void poll_cb(lv_timer_t *timer) {
  (void)timer;
  if (!done)
    return;
  worker_task_wait();
  if (result == ESP_OK)
    (void)dual_boot_start_goldfish(); /* restarts, unless it failed */
  stop_poll();
  failed();
}

static void goldfish_cb(void) {
  if (s.poll)
    return;
  done = false;
  if (!worker_task_start("goldfish", TASK_STACK_SIZE, check_goldfish, &done)) {
    failed();
    return;
  }
  s.progress =
      dialog_show_progress("Goldfish", "Starting...", DIALOG_STYLE_FULLSCREEN);
  s.poll = lv_timer_create(poll_cb, POLL_MS, NULL);
}

static void kern_cb(void) {
  if (chosen_cb && !s.poll)
    chosen_cb();
}

static void switch_confirmed(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    goldfish_cb();
}

void firmware_choice_switch(void) {
  dialog_show_confirm("Switch to Goldfish?\n\nThe device restarts.",
                      switch_confirmed, NULL, DIALOG_STYLE_OVERLAY);
}

void firmware_choice_cancel(void) { stop_poll(); }

static void choice_destroy(void) {
  stop_poll();
  if (s.menu)
    ui_menu_destroy(s.menu);
  s.menu = NULL;
  ui_delete_obj(&s.screen);
}

static void choice_create(lv_obj_t *parent, void (*return_cb)(void),
                          void *arg) {
  (void)return_cb;
  (void)arg;
  s.screen = theme_create_page_container(parent);
  s.menu = ui_menu_create(s.screen, "Choose", NULL);
  ui_menu_add_entry_with_icon(s.menu, ICON_KEY, PROJECT_NAME, kern_cb);
  ui_menu_add_entry_with_icon(s.menu, ICON_KEY, "Goldfish", goldfish_cb);
  ui_menu_show(s.menu);
}

static const ui_page_ops_t choice_ops = {
    .create = choice_create,
    .destroy = choice_destroy,
};

void firmware_choice_gate(void (*kern)(void)) {
  chosen_cb = kern;
  if (!dual_boot_available()) {
    kern();
    return;
  }
  ui_nav_replace_root_on(lv_screen_active(), &choice_ops, NULL);
}
