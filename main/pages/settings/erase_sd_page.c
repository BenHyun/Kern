/*
 * Erase SD Card page. The card is looked up and erased on a worker task; an
 * LVGL timer polls for completion.
 */

#include "erase_sd_page.h"
#include "../../ui/input_helpers.h"
#include "../../ui/oneshot.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/session_cleanup.h"
#include "../../utils/worker_task.h"
#include <sd_card.h>

#define STACK_BYTES 8192
#define POLL_MS 100
#define BLINK_MS 500

typedef enum { LOOKING, WARNING, ERASING, FINISHED } step_t;

static struct {
  void (*return_cb)(void);
  lv_obj_t *screen;
  lv_obj_t *back_button;
  lv_obj_t *body;
  lv_obj_t *blinking;
  lv_obj_t *status;
  lv_obj_t *bar;
  lv_timer_t *blink_timer;
  lv_timer_t *poll_timer;
  ui_oneshot_t next;
  step_t step;
  bool running;
  volatile bool job_done;
  /* The worker's, until it is done */
  esp_err_t err;
  uint64_t bytes;
  sd_card_erase_progress_t progress;
  sd_card_erase_stage_t timed_stage;
  uint32_t stage_start;
} s;

static void look_work(void) { s.err = sd_card_capacity(&s.bytes); }

static void erase_work(void) { s.err = sd_card_erase_all(&s.progress); }

static void clear_body(void) {
  if (s.blink_timer) {
    lv_timer_del(s.blink_timer);
    s.blink_timer = NULL;
  }
  lv_obj_clean(s.body);
  s.blinking = s.status = s.bar = NULL;
}

static lv_obj_t *add_text(lv_obj_t *parent, const char *text, bool small) {
  lv_obj_t *label = theme_create_label(parent, text, false);
  lv_obj_set_width(label, LV_PCT(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(
      label, small ? theme_font_small() : theme_font_medium(), 0);
  return label;
}

static lv_obj_t *add_button(lv_obj_t *parent, const char *text,
                            lv_event_cb_t cb) {
  lv_obj_t *button = theme_create_button(parent, text, false);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, NULL);
  return button;
}

static void go_back(void) {
  if (s.return_cb)
    s.return_cb();
}

static void back_cb(lv_event_t *e) {
  (void)e;
  go_back();
}

static void poll_cb(lv_timer_t *timer);

static bool start_work(const char *name, worker_task_fn_t work) {
  s.job_done = false;
  s.running = worker_task_start_io(name, STACK_BYTES, work, &s.job_done);
  if (s.running)
    s.poll_timer = lv_timer_create(poll_cb, POLL_MS, NULL);
  return s.running;
}

// ── Result ──

static void look_cb(lv_timer_t *timer);

/* Deferred: the next step deletes the button that was tapped. */
static void again_cb(lv_event_t *e) {
  (void)e;
  ui_oneshot_start(&s.next, look_cb, 0);
}

static void show_result(const char *title, const char *text, bool good,
                        bool again) {
  s.step = FINISHED;
  clear_body();
  ui_show(s.back_button);
  lv_obj_t *heading = add_text(s.body, title, false);
  lv_obj_set_style_text_color(heading, good ? good_color() : error_color(), 0);
  add_text(s.body, text, true);
  if (again)
    add_button(s.body, "Try again", again_cb);
  else
    add_button(s.body, "OK", back_cb);
}

static void show_erase_result(void) {
  if (s.err == ESP_OK)
    show_result("SD card erased",
                "The whole card was erased and formatted. It is ready to use.",
                true, false);
  else if (s.progress.erased)
    show_result("Erased, but not formatted",
                "Nothing is left on the card, but it could not be formatted. "
                "Format it on a computer before using it.",
                false, true);
  else if (s.err == ESP_ERR_NOT_FINISHED)
    show_result("Stopped",
                "The card is only partly erased. Some of what was on it may "
                "still be there and readable. Erase it again to finish.",
                false, true);
  else if (s.err == ESP_ERR_NOT_FOUND)
    show_result("No SD card", "Put the card back in and try again.", false,
                true);
  else if (s.err == ESP_ERR_NO_MEM)
    show_result("Not erased", "Not enough memory. Restart Kern and try again.",
                false, true);
  else
    show_result("The card could not be erased",
                "It is broken or write-protected. What was on it may still be "
                "there. To be sure, destroy the card.",
                false, true);
}

// ── Erasing ──

static void stop_cb(lv_event_t *e) {
  s.progress.cancel = true;
  lv_obj_add_state(lv_event_get_target(e), LV_STATE_DISABLED);
}

static void show_progress(void) {
  /* Nothing is loaded here, and a lock would leave the card half erased */
  lv_display_trigger_activity(NULL);

  sd_card_erase_stage_t stage = s.progress.stage;
  uint32_t total = s.progress.total, done = s.progress.done;
  uint32_t permille =
      total ? (uint32_t)((uint64_t)LV_MIN(done, total) * 1000 / total) : 0;
  if (stage != s.timed_stage) {
    s.timed_stage = stage;
    s.stage_start = lv_tick_get();
  }

  if (s.progress.cancel) {
    lv_label_set_text(s.status, "Stopping...");
  } else if (stage == SD_CARD_ERASE_CHECKING) {
    lv_label_set_text(s.status, "Checking that it is blank...");
  } else if (stage == SD_CARD_ERASE_FORMATTING) {
    lv_label_set_text(s.status, "Formatting...");
    permille = 1000;
  } else if (stage == SD_CARD_ERASE_OVERWRITING) {
    uint32_t seconds = lv_tick_elaps(s.stage_start) / 1000;
    char left[32] = "";
    if (permille >= 5 && seconds >= 10) {
      uint32_t minutes =
          (uint32_t)((uint64_t)seconds * (1000 - permille) / permille / 60);
      lv_snprintf(left, sizeof(left), "\nAbout %u min left",
                  (unsigned)minutes + 1);
    }
    lv_label_set_text_fmt(s.status,
                          "Erasing by command did not clear this card, so all "
                          "of it is being overwritten.\n%u.%u%%%s",
                          (unsigned)permille / 10, (unsigned)permille % 10,
                          left);
  } else {
    lv_label_set_text_fmt(s.status, "Erasing... %u%%", (unsigned)permille / 10);
  }
  lv_bar_set_value(s.bar, (int32_t)permille, LV_ANIM_OFF);
}

static void erase_cb(lv_timer_t *timer) {
  (void)timer;
  s.step = ERASING;
  clear_body();
  ui_hide(s.back_button);
  s.status = add_text(s.body, "Erasing...", false);
  s.bar = lv_bar_create(s.body);
  lv_bar_set_range(s.bar, 0, 1000);
  lv_obj_set_size(s.bar, LV_PCT(80), theme_slider_height());
  lv_obj_set_style_bg_color(s.bar, panel_color(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s.bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s.bar, highlight_color(), LV_PART_INDICATOR);
  add_text(s.body, "Keep the card in and the power on.", true);
  add_button(s.body, "Stop", stop_cb);

  s.progress = (sd_card_erase_progress_t){0};
  s.timed_stage = SD_CARD_ERASE_ERASING;
  s.stage_start = lv_tick_get();
  if (!start_work("sd_erase", erase_work)) {
    s.err = ESP_ERR_NO_MEM;
    show_erase_result();
  }
}

// ── Warning ──

static void blink_cb(lv_timer_t *timer) {
  (void)timer;
  bool dim = lv_obj_get_style_opa(s.blinking, LV_PART_MAIN) == LV_OPA_COVER;
  lv_obj_set_style_opa(s.blinking, dim ? LV_OPA_20 : LV_OPA_COVER, 0);
}

static void erase_button_cb(lv_event_t *e) {
  (void)e;
  ui_oneshot_start(&s.next, erase_cb, 0);
}

static void show_warning(void) {
  s.step = WARNING;
  clear_body();

  s.blinking = theme_create_flex_column(s.body);
  lv_obj_set_width(s.blinking, LV_PCT(100));
  lv_obj_set_style_pad_all(s.blinking, theme_default_padding(), 0);
  lv_obj_set_style_border_width(s.blinking, 4, 0);
  lv_obj_set_style_border_color(s.blinking, error_color(), 0);
  lv_obj_set_style_radius(s.blinking, 12, 0);
  lv_obj_t *heading = add_text(
      s.blinking, LV_SYMBOL_WARNING " WARNING " LV_SYMBOL_WARNING, false);
  lv_obj_set_style_text_color(heading, error_color(), 0);
  lv_obj_t *text =
      add_text(s.blinking, "EVERYTHING on this SD card will be erased!", false);
  lv_obj_set_style_text_color(text, error_color(), 0);
  s.blink_timer = lv_timer_create(blink_cb, BLINK_MS, NULL);

  uint32_t tenths = (uint32_t)(s.bytes / 100000000u);
  lv_label_set_text_fmt(
      add_text(s.body, "", true),
      "Card in the slot: %u.%u GB\n"
      "Seed backups saved by Kern and files from other devices are erased "
      "too. This cannot be undone.",
      (unsigned)tenths / 10, (unsigned)tenths % 10);

  lv_obj_t *row = theme_create_button_row(s.body, theme_default_padding());
  add_button(row, "Cancel", back_cb);
  lv_obj_t *erase = add_button(row, "Erase all", erase_button_cb);
  lv_obj_set_style_text_color(lv_obj_get_child(erase, 0), error_color(), 0);
}

static void look_cb(lv_timer_t *timer) {
  (void)timer;
  s.step = LOOKING;
  clear_body();
  add_text(s.body, "Looking for the SD card...", false);
  if (!start_work("sd_look", look_work))
    show_result("Not erased", "Not enough memory. Restart Kern and try again.",
                false, true);
}

static void poll_cb(lv_timer_t *timer) {
  (void)timer;
  if (!s.job_done) {
    if (s.step == ERASING)
      show_progress();
    return;
  }
  worker_task_wait();
  s.running = false;
  lv_timer_del(s.poll_timer);
  s.poll_timer = NULL;
  if (s.step == ERASING)
    show_erase_result();
  else if (s.err == ESP_OK)
    show_warning();
  else
    show_result("No SD card", "Put in the card to erase and try again.", false,
                true);
}

void erase_sd_page_create(lv_obj_t *parent, void (*return_cb)(void)) {
  session_cleanup_register(erase_sd_page_destroy);
  s.return_cb = return_cb;
  s.screen = theme_create_page_container(parent);
  s.back_button = ui_create_back_button(s.screen, back_cb);
  theme_create_page_title(s.screen, "Erase SD Card");

  int32_t top_h = theme_corner_button_height() + theme_default_padding();
  s.body = theme_create_page_container(s.screen);
  lv_obj_set_size(s.body, LV_PCT(100), theme_screen_height() - top_h);
  lv_obj_align(s.body, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_pad_all(s.body, theme_default_padding(), 0);
  lv_obj_set_style_pad_gap(s.body, theme_default_padding(), 0);
  lv_obj_set_flex_flow(s.body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s.body, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  look_cb(NULL);
}

void erase_sd_page_destroy(void) {
  session_cleanup_unregister(erase_sd_page_destroy);
  ui_oneshot_cancel(&s.next);
  if (s.running) {
    s.progress.cancel = true;
    worker_task_wait();
    s.running = false;
  }
  if (s.poll_timer)
    lv_timer_del(s.poll_timer);
  if (s.blink_timer)
    lv_timer_del(s.blink_timer);
  s.poll_timer = s.blink_timer = NULL;
  ui_delete_obj(&s.screen);
  s.back_button = s.body = s.blinking = s.status = s.bar = NULL;
  s.return_cb = NULL;
}
