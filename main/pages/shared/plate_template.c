// Plate Template - Where to get the page to print for punching a blank plate

#include "plate_template.h"
#include "../../ui/input_helpers.h"
#include "../../ui/qr_widget.h"
#include "../../ui/theme_widgets.h"

#define SITE "github.com/BenHyun/Kern"
#define FOLDER "/raw/Guition_7/docs"
#define FILE_NAME "/blank-plate-template.pdf"

static void close_cb(lv_event_t *e) {
  // Called by the page, and by the back button on it
  lv_obj_t *page = lv_event_get_user_data(e);
  lv_obj_delete_async(page ? page : lv_obj_get_parent(lv_event_get_target(e)));
}

static void add_text(lv_obj_t *column, const char *text) {
  lv_obj_t *label = theme_create_label(column, text, false);
  lv_obj_set_width(label, LV_PCT(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
}

void plate_template_show(lv_obj_t *screen) {
  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_default_padding();
  int32_t top = theme_corner_button_height() + 2 * theme_small_padding();
  bool wide = w > h;

  lv_obj_t *page = theme_create_page_container(screen);
  lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(page, close_cb, LV_EVENT_CLICKED, page);

  lv_obj_t *column = theme_create_flex_column(page);
  lv_obj_clear_flag(column, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(column, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_width(column, wide ? w / 2 - 2 * pad : w - 2 * pad);
  add_text(column, "Scan this with a phone, or open:");
  add_text(column, SITE "\n" FOLDER "\n" FILE_NAME);
  add_text(column, "Print it at 100 %, not fitted to the page. The line on it "
                   "must measure 100 mm.");
  add_text(column, "A marked template holds your words. Destroy it after use.");
  lv_obj_update_layout(column);
  int32_t text_h = lv_obj_get_height(column);

  int32_t room = h - top - pad - (wide ? 0 : text_h + pad);
  int32_t side = LV_MIN(room, wide ? w / 2 - 2 * pad : w - 2 * pad);
  int32_t quiet = side / 12;
  lv_obj_t *holder = theme_create_qr_container(page, side, quiet);
  lv_obj_clear_flag(holder, LV_OBJ_FLAG_CLICKABLE);
  qr_create_optimal(holder, side - 2 * quiet, "https://" SITE FOLDER FILE_NAME);
  if (wide) {
    lv_obj_set_pos(holder, (w / 2 - side) / 2, top + (room - side) / 2);
    lv_obj_set_pos(column, w / 2 + pad / 2, top + (room - text_h) / 2);
  } else {
    int32_t y = top + (room - side) / 2;
    lv_obj_set_pos(holder, (w - side) / 2, y);
    lv_obj_set_pos(column, pad, y + side + pad);
  }

  theme_create_page_title(page, "Punch Template");
  ui_create_back_button(page, close_cb);
}
