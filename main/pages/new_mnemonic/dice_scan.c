// Dice Scan Page - Read loose dice from one camera shot, then review them

#include "dice_scan.h"
#include "../../qr/frame_pool.h"
#include "../../ui/dialog.h"
#include "../../ui/input_helpers.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/camera_pipeline.h"
#include "../../utils/dice_detect.h"
#include "../../utils/secure_mem.h"
#include "../../utils/session_cleanup.h"
#include "../../utils/worker_task.h"
#include "video.h"
#include <bsp/esp-bsp.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "dice_scan";

#define CAMERA_FALLBACK_SIZE 800
#define UI_TIMER_MS 30
#define DETECT_STACK_BYTES 8192
#define AE_TARGET 80
// Edge of a die the user adds before any was found, as a share of the photo
#define DEFAULT_DIE_DIVISOR 16
// Photo shown around the selected die, and around the one being compared
#define MAGNIFIED_EDGES 1.8f
#define COMPARED_EDGES 2.4f

// Buttons of the review keypad
enum {
  KEY_SIX = 5,
  KEY_REMOVE = 6,
  KEY_MARKS = 7,
  KEY_ACCEPT = 8,
};
static const char *const review_map[] = {"1",
                                         "2",
                                         "3",
                                         "\n",
                                         "4",
                                         "5",
                                         "6",
                                         "\n",
                                         LV_SYMBOL_TRASH,
                                         LV_SYMBOL_EYE_OPEN,
                                         LV_SYMBOL_OK,
                                         ""};

// Buttons of the keypad that goes through the dice one by one
enum { KEY_PREVIOUS = 6, KEY_DISCARD = 7, KEY_NEXT = 8 };
static const char *const compare_map[] = {"1",
                                          "2",
                                          "3",
                                          "\n",
                                          "4",
                                          "5",
                                          "6",
                                          "\n",
                                          LV_SYMBOL_LEFT,
                                          LV_SYMBOL_TRASH,
                                          LV_SYMBOL_RIGHT,
                                          ""};

static portMUX_TYPE pool_lock = portMUX_INITIALIZER_UNLOCKED;

// Outlives the page if a stop cannot confirm that the PPA is idle, so that DMA
// never writes to freed memory.
static struct {
  camera_pipeline_t pipeline;
  uint8_t *preview[FRAME_POOL_SIZE];
  size_t preview_bytes;
  int32_t preview_size;
  frame_pool_t pool;
} cam;

typedef enum {
  STAGE_PREVIEW,
  STAGE_GRAB,    // Waiting for the camera task to copy a frame
  STAGE_GRABBED, // Copied: the UI task owns `photo` from here
  STAGE_READING, // The worker is running
  STAGE_REVIEW,
} stage_t;

// Everything here reveals the seed, and is wiped on destroy.
static struct {
  lv_obj_t *screen;
  lv_obj_t *camera_img;
  lv_obj_t *progress;
  lv_timer_t *timer;
  void (*return_callback)(void);
  lv_image_dsc_t preview_dsc;

  volatile int stage; // stage_t, crosses from the camera task
  volatile bool closing;
  volatile bool detect_done;
  volatile bool detect_ok;

  uint8_t *photo; // RGB565, photo_size squared
  size_t photo_bytes;
  uint32_t photo_size;
  lv_image_dsc_t photo_dsc;
  uint8_t *shown; // The photo at the size it is reviewed at
  size_t shown_bytes;
  int32_t shown_size;
  lv_image_dsc_t shown_dsc;

  dice_detect_result_t dice;
  int selected;
  bool marks_hidden;
  bool accepted;

  lv_obj_t *title;
  lv_obj_t *photo_img;
  lv_obj_t *magnifier;
  lv_obj_t *magnified_img;
  lv_obj_t *compare_button;
  lv_obj_t *hint;
  lv_obj_t *keypad;

  // Going through the dice one by one, on top of the review
  struct {
    lv_obj_t *screen;
    lv_obj_t *title;
    lv_obj_t *lens;
    lv_obj_t *img;
    lv_obj_t *value;
    lv_obj_t *keypad;
    size_t index;
  } compare;
} s;

static void show_camera(void);

static int stage_get(void) {
  return __atomic_load_n(&s.stage, __ATOMIC_ACQUIRE);
}

static void stage_set(stage_t stage) {
  __atomic_store_n(&s.stage, (int)stage, __ATOMIC_RELEASE);
}

// --- Camera --------------------------------------------------------------

static void reset_pool(void) {
  portENTER_CRITICAL_SAFE(&pool_lock);
  cam.pool = (frame_pool_t){0};
  portEXIT_CRITICAL_SAFE(&pool_lock);
}

static void free_preview(void) {
  reset_pool();
  for (size_t i = 0; i < FRAME_POOL_SIZE; i++)
    SECURE_FREE_BUFFER(cam.preview[i], cam.preview_bytes);
  cam.preview_bytes = 0;
}

static bool allocate_preview(void) {
  if (cam.preview[0]) {
    if (!camera_pipeline_is_idle(&cam.pipeline)) {
      ESP_LOGE(TAG, "Preview buffers are still in use");
      return false;
    }
    free_preview();
  }
  cam.preview_size = theme_min_dim();
  if (cam.preview_size > CAMERA_FALLBACK_SIZE)
    cam.preview_size = CAMERA_FALLBACK_SIZE;
  cam.preview_bytes = camera_pipeline_align_size((size_t)cam.preview_size *
                                                 (size_t)cam.preview_size * 2);
  for (size_t i = 0; i < FRAME_POOL_SIZE; i++) {
    cam.preview[i] = camera_pipeline_alloc_buffer(cam.preview_bytes);
    if (!cam.preview[i]) {
      free_preview();
      return false;
    }
  }
  reset_pool();
  return true;
}

// The part of the frame the preview shows, so that what is read is what was
// framed.
static uint32_t visible_crop(uint32_t width, uint32_t height) {
  uint32_t side = width < height ? width : height;
  return app_video_ppa_snap_crop(side, (uint32_t)cam.preview_size);
}

static void grab_photo(const uint8_t *frame, uint32_t width, uint32_t height,
                       size_t len) {
  uint32_t side = visible_crop(width, height);
  if (side != s.photo_size || (size_t)width * height * 2 > len)
    return;
  size_t x = (width - side) / 2, y = (height - side) / 2;
  for (uint32_t row = 0; row < side; row++)
    memcpy(s.photo + (size_t)row * side * 2,
           frame + ((y + row) * width + x) * 2, (size_t)side * 2);
#if CONFIG_KERN_CAMERA_ROTATE_180
  // The photo is shown and corrected by hand, so it is turned like the preview.
  uint16_t *pixels = (uint16_t *)s.photo;
  for (size_t i = 0, j = (size_t)side * side - 1; i < j; i++, j--) {
    uint16_t pixel = pixels[i];
    pixels[i] = pixels[j];
    pixels[j] = pixel;
  }
#endif
  stage_set(STAGE_GRABBED);
}

static void on_camera_frame(ppa_client_handle_t ppa, uint8_t *camera_buf,
                            uint32_t width, uint32_t height, size_t len,
                            void *ctx) {
  (void)ctx;
  int stage = stage_get();
  if (s.closing || stage > STAGE_GRAB || width == 0 || height == 0)
    return;
  if (stage == STAGE_GRAB) {
    grab_photo(camera_buf, width, height, len);
    return;
  }

  int index = -1;
  portENTER_CRITICAL_SAFE(&pool_lock);
  if (!frame_pool_has_ready(&cam.pool))
    index = frame_pool_acquire(&cam.pool);
  portEXIT_CRITICAL_SAFE(&pool_lock);
  if (index < 0)
    return;

  esp_err_t err = camera_pipeline_scale_rgb565_crop(
      ppa, camera_buf, width, height, 0, cam.preview[index], cam.preview_bytes,
      (uint32_t)cam.preview_size);

  portENTER_CRITICAL_SAFE(&pool_lock);
  if (err == ESP_OK)
    frame_pool_finish(&cam.pool, index);
  else
    frame_pool_abandon(&cam.pool, index);
  portEXIT_CRITICAL_SAFE(&pool_lock);
}

static bool start_camera(void) {
  if (app_video_is_streaming() || !allocate_preview())
    return false;
  const camera_pipeline_config_t cfg = {
      .on_frame = on_camera_frame,
      .max_pending_trans_num = 1,
      .core_id = 0,
      .stir_entropy = true,
  };
  if (!camera_pipeline_start(&cam.pipeline, &cfg)) {
    free_preview();
    return false;
  }
  app_video_set_ae_target(AE_TARGET);
  return true;
}

static void stop_camera(void) {
  // Also scrubs the driver's own frame buffers.
  if (camera_pipeline_stop(&cam.pipeline))
    free_preview();
}

// --- Detection -----------------------------------------------------------

static uint8_t rgb565_luma(uint16_t pixel) {
  uint32_t r = (pixel >> 11) & 31, g = (pixel >> 5) & 63, b = pixel & 31;
  // Rec. 601 weights, with 5 and 6 bit channels brought to 8.
  return (uint8_t)((r * 8 * 77 + g * 4 * 150 + b * 8 * 29) >> 8);
}

static void detect_worker(void) {
  size_t pixels = (size_t)s.photo_size * s.photo_size;
  uint8_t *gray = heap_caps_malloc(pixels, MALLOC_CAP_SPIRAM);
  if (!gray)
    return;
  const uint16_t *photo = (const uint16_t *)s.photo;
  for (size_t i = 0; i < pixels; i++)
    gray[i] = rgb565_luma(photo[i]);
  s.detect_ok =
      dice_detect(gray, (int)s.photo_size, (int)s.photo_size, &s.dice);
  SECURE_FREE_BUFFER(gray, pixels);
}

static void free_photo(void) {
  SECURE_FREE_BUFFER(s.photo, s.photo_bytes);
  SECURE_FREE_BUFFER(s.shown, s.shown_bytes);
  s.photo_size = 0;
}

static bool allocate_photo(void) {
  uint32_t width = 0, height = 0;
  if (app_video_get_resolution(&width, &height) != ESP_OK || !width || !height)
    return false;
  free_photo();
  s.photo_size = visible_crop(width, height);
  s.photo_bytes = (size_t)s.photo_size * s.photo_size * 2;
  s.photo = heap_caps_malloc(s.photo_bytes, MALLOC_CAP_SPIRAM);
  return s.photo != NULL;
}

// --- Review --------------------------------------------------------------

// Box-averages the photo down to the size it is reviewed at.
static bool shrink_photo(int32_t size) {
  s.shown_size = size;
  s.shown_bytes = (size_t)size * (size_t)size * 2;
  s.shown = heap_caps_malloc(s.shown_bytes, MALLOC_CAP_SPIRAM);
  if (!s.shown)
    return false;
  const uint16_t *src = (const uint16_t *)s.photo;
  uint16_t *dst = (uint16_t *)s.shown;
  uint32_t from = s.photo_size, to = (uint32_t)size;
  for (uint32_t y = 0; y < to; y++) {
    uint32_t y0 = y * from / to, y1 = (y + 1) * from / to;
    if (y1 == y0)
      y1++;
    for (uint32_t x = 0; x < to; x++) {
      uint32_t x0 = x * from / to, x1 = (x + 1) * from / to;
      if (x1 == x0)
        x1++;
      uint32_t r = 0, g = 0, b = 0, n = (x1 - x0) * (y1 - y0);
      for (uint32_t v = y0; v < y1; v++) {
        for (uint32_t u = x0; u < x1; u++) {
          uint16_t p = src[v * from + u];
          r += p >> 11;
          g += (p >> 5) & 63;
          b += p & 31;
        }
      }
      *dst++ = (uint16_t)((r / n) << 11 | (g / n) << 5 | (b / n));
    }
  }
  return true;
}

static lv_image_dsc_t image_of(const uint8_t *data, uint32_t size) {
  return (lv_image_dsc_t){
      .header = {.magic = LV_IMAGE_HEADER_MAGIC,
                 .cf = LV_COLOR_FORMAT_RGB565,
                 .w = size,
                 .h = size,
                 .stride = size * 2},
      .data_size = size * size * 2,
      .data = data,
  };
}

static size_t open_questions(void) {
  size_t n = 0;
  for (size_t i = 0; i < s.dice.count; i++)
    if (s.dice.dice[i].value == 0)
      n++;
  return n;
}

static void set_key(lv_obj_t *keypad, uint32_t id, lv_btnmatrix_ctrl_t ctrl,
                    bool on) {
  if (on)
    lv_btnmatrix_set_btn_ctrl(keypad, id, ctrl);
  else
    lv_btnmatrix_clear_btn_ctrl(keypad, id, ctrl);
}

static void enable_key(lv_obj_t *keypad, uint32_t id, bool enabled) {
  set_key(keypad, id, LV_BTNMATRIX_CTRL_DISABLED, !enabled);
}

static lv_obj_t *create_lens(lv_obj_t *parent, int32_t x, int32_t y,
                             int32_t size, lv_obj_t **img) {
  lv_obj_t *lens = lv_obj_create(parent);
  theme_apply_transparent_container(lens);
  lv_obj_clear_flag(lens, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_pad_all(lens, 0, 0);
  lv_obj_set_size(lens, size, size);
  lv_obj_set_pos(lens, x, y);
  *img = lv_image_create(lens);
  lv_image_set_src(*img, &s.photo_dsc);
  lv_image_set_pivot(*img, 0, 0);
  lv_obj_clear_flag(*img, LV_OBJ_FLAG_CLICKABLE);
  return lens;
}

static float lens_zoom(lv_obj_t *lens, const dice_detect_die_t *die,
                       float edges) {
  float dx = die->corner[2][0] - die->corner[0][0];
  float dy = die->corner[2][1] - die->corner[0][1];
  float around = (LV_ABS(dx) + LV_ABS(dy)) * 0.7f * edges;
  return around > 1.0f ? (float)lv_obj_get_width(lens) / around : 1.0f;
}

// Shows a die at full camera resolution, with some of its surroundings.
static void aim_lens(lv_obj_t *lens, lv_obj_t *img,
                     const dice_detect_die_t *die, float edges) {
  float middle = (float)lv_obj_get_width(lens) / 2;
  float zoom = lens_zoom(lens, die, edges);
  lv_image_set_scale(img, (uint32_t)(zoom * (float)LV_SCALE_NONE));
  lv_obj_set_pos(img, (int32_t)(middle - die->x * zoom),
                 (int32_t)(middle - die->y * zoom));
}

static void refresh_review(void) {
  size_t doubtful = 0, checked = 0;
  for (size_t i = 0; i < s.dice.count; i++) {
    if (s.dice.dice[i].uncertain)
      doubtful++;
    if (s.dice.dice[i].checked)
      checked++;
  }

  char text[96];
  snprintf(text, sizeof(text), "%u dice", (unsigned)s.dice.count);
  lv_label_set_text(s.title, text);

  const dice_detect_die_t *die =
      s.selected >= 0 ? &s.dice.dice[s.selected] : NULL;
  if (die) {
    snprintf(text, sizeof(text), die->value ? "Reads %u" : "Pick its value",
             (unsigned)die->value);
  } else if (checked) {
    snprintf(text, sizeof(text), "%u of %u checked", (unsigned)checked,
             (unsigned)s.dice.count);
  } else if (doubtful) {
    snprintf(text, sizeof(text), "Check %u in orange", (unsigned)doubtful);
  } else {
    snprintf(text, sizeof(text), "Tap a die to fix it");
  }
  lv_label_set_text(s.hint, text);
  secure_memzero(text, sizeof(text));

  for (uint32_t id = 0; id <= KEY_REMOVE; id++)
    enable_key(s.keypad, id, die != NULL);
  enable_key(s.keypad, KEY_ACCEPT, s.dice.count > 0 && open_questions() == 0);

  if (die) {
    aim_lens(s.magnifier, s.magnified_img, die, MAGNIFIED_EDGES);
    ui_show(s.magnifier);
    ui_hide(s.compare_button);
  } else {
    ui_hide(s.magnifier);
    ui_show(s.compare_button);
    if (s.dice.count == 0)
      lv_obj_add_state(s.compare_button, LV_STATE_DISABLED);
    else
      lv_obj_clear_state(s.compare_button, LV_STATE_DISABLED);
  }
  lv_obj_invalidate(s.photo_img);
}

static void draw_marks(lv_event_t *e) {
  if (s.marks_hidden)
    return;
  lv_layer_t *layer = lv_event_get_layer(e);
  lv_area_t area;
  lv_obj_get_coords(s.photo_img, &area);
  float k = (float)s.shown_size / (float)s.photo_size;
  const lv_font_t *font =
      theme_is_compact_display() ? LV_FONT_DEFAULT : theme_font_small();

  for (size_t i = 0; i < s.dice.count; i++) {
    const dice_detect_die_t *die = &s.dice.dice[i];
    bool selected = (int)i == s.selected;
    lv_color_t color = selected         ? highlight_color()
                       : die->uncertain ? lv_color_hex(0xFF9800)
                                        : lv_color_hex(0x00C853);

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = color;
    line.width = selected ? 4 : 2;
    for (int c = 0; c < 4; c++) {
      const float *p = die->corner[c], *q = die->corner[(c + 1) % 4];
      line.p1.x = area.x1 + (int32_t)(p[0] * k);
      line.p1.y = area.y1 + (int32_t)(p[1] * k);
      line.p2.x = area.x1 + (int32_t)(q[0] * k);
      line.p2.y = area.y1 + (int32_t)(q[1] * k);
      lv_draw_line(layer, &line);
    }

    char digit[2] = {die->value ? (char)('0' + die->value) : '?', '\0'};
    int32_t half = lv_font_get_line_height(font) / 2;
    int32_t x = area.x1 + (int32_t)(die->x * k);
    int32_t y = area.y1 + (int32_t)(die->y * k);
    lv_area_t box = {x - half * 2 / 3, y - half, x + half * 2 / 3, y + half};
    lv_draw_rect_dsc_t back;
    lv_draw_rect_dsc_init(&back);
    back.bg_color = lv_color_black();
    back.bg_opa = LV_OPA_70;
    back.radius = 3;
    lv_draw_rect(layer, &back, &box);
    lv_draw_label_dsc_t label;
    lv_draw_label_dsc_init(&label);
    label.color = color;
    label.font = font;
    label.align = LV_TEXT_ALIGN_CENTER;
    label.text = digit;
    label.text_local = 1; // LVGL draws later: it must keep its own copy
    lv_draw_label(layer, &label, &box);
  }
}

static void photo_tapped_cb(lv_event_t *e) {
  (void)e;
  lv_indev_t *indev = lv_indev_active();
  if (!indev || s.stage != STAGE_REVIEW)
    return;
  lv_point_t point;
  lv_indev_get_point(indev, &point);
  lv_area_t area;
  lv_obj_get_coords(s.photo_img, &area);
  float k = (float)s.photo_size / (float)s.shown_size;
  float x = (float)(point.x - area.x1) * k, y = (float)(point.y - area.y1) * k;

  int hit = dice_detect_find(&s.dice, x, y);
  if (hit < 0 && s.selected >= 0) {
    // First tap away from a die only lets go of it, so a miss adds nothing.
    s.selected = -1;
  } else if (hit < 0) {
    s.selected = dice_detect_add(&s.dice, x, y,
                                 (float)s.photo_size / DEFAULT_DIE_DIVISOR);
  } else {
    s.selected = hit;
  }
  refresh_review();
}

static void accept_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (!confirmed || s.stage != STAGE_REVIEW)
    return;
  dice_detect_sort(&s.dice);
  s.accepted = true;
  if (s.return_callback)
    s.return_callback();
}

static void ask_accept(void) {
  char message[128];
  snprintf(message, sizeof(message),
           "Are there exactly %u dice, and does every number match its die?",
           (unsigned)s.dice.count);
  dialog_show_confirm(message, accept_cb, NULL, DIALOG_STYLE_OVERLAY);
}

static void keypad_cb(lv_event_t *e) {
  (void)e;
  uint32_t id = lv_btnmatrix_get_selected_btn(s.keypad);
  if (id == KEY_MARKS) {
    s.marks_hidden = !s.marks_hidden;
  } else if (id == KEY_ACCEPT) {
    ask_accept();
    return;
  } else if (s.selected < 0) {
    return;
  } else if (id == KEY_REMOVE) {
    dice_detect_remove(&s.dice, (size_t)s.selected);
    s.selected = -1;
  } else if (id <= KEY_SIX) {
    s.dice.dice[s.selected].value = (uint8_t)(id + 1);
    s.dice.dice[s.selected].uncertain = false;
    s.dice.dice[s.selected].checked = true;
    s.selected = -1;
  }
  refresh_review();
}

// --- One by one ----------------------------------------------------------

static void refresh_compare(void) {
  const dice_detect_die_t *die = &s.dice.dice[s.compare.index];
  char text[32];
  snprintf(text, sizeof(text), "Die %u of %u", (unsigned)s.compare.index + 1,
           (unsigned)s.dice.count);
  lv_label_set_text(s.compare.title, text);
  snprintf(text, sizeof(text), die->value ? "Reads %u" : "Pick its value",
           (unsigned)die->value);
  lv_label_set_text(s.compare.value, text);
  secure_memzero(text, sizeof(text));

  // The number read is the one key that is filled in.
  for (uint32_t id = 0; id <= KEY_SIX; id++)
    set_key(s.compare.keypad, id, LV_BTNMATRIX_CTRL_CHECKED,
            die->value == id + 1);
  enable_key(s.compare.keypad, KEY_PREVIOUS, s.compare.index > 0);
  enable_key(s.compare.keypad, KEY_NEXT, die->value != 0);

  aim_lens(s.compare.lens, s.compare.img, die, COMPARED_EDGES);
  lv_obj_invalidate(s.compare.lens);
}

// Says which die is meant where several touch.
static void outline_compared(lv_event_t *e) {
  const dice_detect_die_t *die = &s.dice.dice[s.compare.index];
  float zoom = lens_zoom(s.compare.lens, die, COMPARED_EDGES);
  lv_area_t area;
  lv_obj_get_coords(s.compare.lens, &area);
  float middle = (float)lv_obj_get_width(s.compare.lens) / 2;
  lv_draw_line_dsc_t line;
  lv_draw_line_dsc_init(&line);
  line.color = highlight_color();
  line.width = 3;
  for (int c = 0; c < 4; c++) {
    const float *p = die->corner[c], *q = die->corner[(c + 1) % 4];
    line.p1.x = area.x1 + (int32_t)(middle + (p[0] - die->x) * zoom);
    line.p1.y = area.y1 + (int32_t)(middle + (p[1] - die->y) * zoom);
    line.p2.x = area.x1 + (int32_t)(middle + (q[0] - die->x) * zoom);
    line.p2.y = area.y1 + (int32_t)(middle + (q[1] - die->y) * zoom);
    lv_draw_line(lv_event_get_layer(e), &line);
  }
}

static void close_compare(void) {
  ui_delete_obj(&s.compare.screen);
  secure_memzero(&s.compare, sizeof(s.compare));
  refresh_review();
}

static void compare_back_cb(lv_event_t *e) {
  (void)e;
  close_compare();
}

static void discard_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (!confirmed || !s.compare.screen)
    return;
  dice_detect_remove(&s.dice, s.compare.index);
  if (s.compare.index >= s.dice.count)
    close_compare();
  else
    refresh_compare();
}

static void compare_keypad_cb(lv_event_t *e) {
  (void)e;
  uint32_t id = lv_btnmatrix_get_selected_btn(s.compare.keypad);
  dice_detect_die_t *die = &s.dice.dice[s.compare.index];
  if (id <= KEY_SIX) {
    // Stays on the die, so that the correction is seen before moving on.
    die->value = (uint8_t)(id + 1);
    die->uncertain = false;
  } else if (id == KEY_PREVIOUS && s.compare.index > 0) {
    s.compare.index--;
  } else if (id == KEY_DISCARD) {
    dialog_show_confirm("Remove this one? Do so only if it is not a die.",
                        discard_cb, NULL, DIALOG_STYLE_OVERLAY);
    return;
  } else if (id == KEY_NEXT && die->value != 0) {
    die->checked = true;
    die->uncertain = false;
    if (s.compare.index + 1 == s.dice.count) {
      close_compare();
      if (open_questions() == 0)
        ask_accept();
      return;
    }
    s.compare.index++;
  } else {
    return;
  }
  refresh_compare();
}

static void compare_cb(lv_event_t *e) {
  (void)e;
  if (s.stage != STAGE_REVIEW || s.compare.screen || s.dice.count == 0)
    return;
  s.selected = -1;
  dice_detect_sort(&s.dice);
  // Goes on where it was left.
  size_t first = 0;
  while (first < s.dice.count && s.dice.dice[first].checked)
    first++;
  s.compare.index = first < s.dice.count ? first : 0;

  s.compare.screen = theme_create_page_container(s.screen);
  s.compare.title = theme_create_page_title(s.compare.screen, "");
  ui_create_back_button(s.compare.screen, compare_back_cb);

  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  int32_t line = lv_font_get_line_height(theme_font_medium());
  bool wide = theme_is_landscape();
  int32_t size = wide ? LV_MIN(h - top - pad, w / 2)
                      : LV_MIN(w - 2 * pad, (h - top) * 11 / 20);
  s.compare.lens = create_lens(s.compare.screen, wide ? pad : (w - size) / 2,
                               top, size, &s.compare.img);
  lv_obj_add_event_cb(s.compare.lens, outline_compared, LV_EVENT_DRAW_POST,
                      NULL);

  int32_t cx = wide ? size + 2 * pad : pad;
  int32_t cy = wide ? top : top + size + pad;
  int32_t cw = w - cx - pad;
  s.compare.value = theme_create_label(s.compare.screen, "", false);
  lv_obj_set_style_text_font(s.compare.value, theme_font_medium(), 0);
  lv_obj_set_width(s.compare.value, cw);
  lv_obj_set_style_text_align(s.compare.value, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(s.compare.value, cx, cy);

  s.compare.keypad = lv_btnmatrix_create(s.compare.screen);
  lv_btnmatrix_set_map(s.compare.keypad, (const char **)compare_map);
  theme_apply_btnmatrix(s.compare.keypad);
  int32_t ky = cy + line + pad;
  lv_obj_set_pos(s.compare.keypad, cx, ky);
  lv_obj_set_size(s.compare.keypad, cw, h - ky - pad);
  lv_obj_add_event_cb(s.compare.keypad, compare_keypad_cb,
                      LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_update_layout(s.compare.screen);
  refresh_compare();
}

static void retake_confirm_cb(bool confirmed, void *user_data) {
  (void)user_data;
  if (confirmed)
    show_camera();
}

static void review_back_cb(lv_event_t *e) {
  (void)e;
  dialog_show_confirm("Discard this photo and take another?", retake_confirm_cb,
                      NULL, DIALOG_STYLE_OVERLAY);
}

static void clear_screen(void) {
  s.camera_img = s.title = s.photo_img = s.magnifier = NULL;
  s.magnified_img = s.compare_button = s.hint = s.keypad = NULL;
  secure_memzero(&s.compare, sizeof(s.compare));
  lv_obj_clean(s.screen);
}

static void show_review(void) {
  clear_screen();
  s.selected = -1;
  s.marks_hidden = false;

  s.title = theme_create_page_title(s.screen, "");
  ui_create_back_button(s.screen, review_back_cb);

  int32_t w = theme_screen_width(), h = theme_screen_height();
  int32_t pad = theme_small_padding();
  int32_t top = theme_corner_button_height() + pad;
  bool wide = theme_is_landscape();
  int32_t photo =
      wide ? LV_MIN(h - top - pad, w * 3 / 5) : LV_MIN(w, (h - top) * 2 / 3);
  if (!shrink_photo(photo)) {
    dialog_show_error_timeout("Not enough memory", show_camera, 0);
    return;
  }

  s.shown_dsc = image_of(s.shown, (uint32_t)photo);
  s.photo_img = lv_image_create(s.screen);
  lv_image_set_src(s.photo_img, &s.shown_dsc);
  lv_obj_set_size(s.photo_img, photo, photo);
  lv_obj_set_pos(s.photo_img, wide ? pad : (w - photo) / 2, top);
  lv_obj_add_flag(s.photo_img, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s.photo_img, draw_marks, LV_EVENT_DRAW_POST, NULL);
  lv_obj_add_event_cb(s.photo_img, photo_tapped_cb, LV_EVENT_CLICKED, NULL);

  // Controls below the photo, or beside it on a wide panel.
  int32_t cx = wide ? photo + 2 * pad : pad;
  int32_t cy = wide ? top : top + photo + pad;
  int32_t cw = w - cx - pad, ch = h - cy - pad;
  int32_t line = lv_font_get_line_height(theme_font_small());
  int32_t lens =
      wide ? LV_MIN(cw, ch * 2 / 5) : LV_MIN(cw / 3, ch - line - pad);

  s.photo_dsc = image_of(s.photo, s.photo_size);
  s.magnifier = create_lens(s.screen, cx, cy, lens, &s.magnified_img);

  // In the lens's place while no die is selected.
  s.compare_button = lv_btn_create(s.screen);
  theme_apply_touch_button(s.compare_button, true);
  lv_obj_set_size(s.compare_button, wide ? cw : lens,
                  LV_MIN(lens, 2 * theme_button_height()));
  lv_obj_set_pos(s.compare_button, cx, cy);
  lv_obj_add_event_cb(s.compare_button, compare_cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *label = lv_label_create(s.compare_button);
  lv_label_set_text(label, wide ? "Check one by one" : "Check\none by\none");
  theme_apply_button_label(label, false);
  lv_obj_set_style_text_font(label, theme_font_small(), 0);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(label);

  s.hint = theme_create_label(s.screen, "", true);
  lv_obj_set_style_text_font(s.hint, theme_font_small(), 0);
  lv_obj_set_width(s.hint, cw);
  lv_label_set_long_mode(s.hint, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(s.hint, cx, wide ? cy + lens + pad : h - pad - line);

  s.keypad = lv_btnmatrix_create(s.screen);
  lv_btnmatrix_set_map(s.keypad, (const char **)review_map);
  theme_apply_btnmatrix(s.keypad);
  theme_set_btnmatrix_action(s.keypad, KEY_REMOVE);
  theme_set_btnmatrix_action(s.keypad, KEY_MARKS);
  theme_set_btnmatrix_action(s.keypad, KEY_ACCEPT);
  if (wide) {
    int32_t ky = cy + lens + line + 2 * pad;
    lv_obj_set_pos(s.keypad, cx, ky);
    lv_obj_set_size(s.keypad, cw, h - ky - pad);
  } else {
    lv_obj_set_pos(s.keypad, cx + lens + pad, cy);
    lv_obj_set_size(s.keypad, cw - lens - pad, ch - line - pad);
  }
  lv_obj_add_event_cb(s.keypad, keypad_cb, LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_update_layout(s.screen);

  stage_set(STAGE_REVIEW);
  refresh_review();
  if (s.dice.too_oblique)
    dialog_show_message("Tilted photo",
                        "Side faces may have been read as dice. A photo from "
                        "straight above works best.");
}

// --- Page ----------------------------------------------------------------

static void leave_cb(lv_event_t *e) {
  (void)e;
  if (s.closing || stage_get() == STAGE_READING)
    return;
  s.closing = true;
  camera_pipeline_request_stop(&cam.pipeline);
  if (s.return_callback)
    s.return_callback();
}

static void capture_cb(lv_event_t *e) {
  (void)e;
  if (!s.closing && stage_get() == STAGE_PREVIEW)
    stage_set(STAGE_GRAB);
}

static void start_reading(void) {
  stage_set(STAGE_READING);
  // The preview shows the dice too: let go of its buffers before they are
  // freed.
  lv_image_set_src(s.camera_img, NULL);
  stop_camera();
  s.progress =
      dialog_show_progress("Scan Dice", "Reading...", DIALOG_STYLE_OVERLAY);
  s.detect_done = false;
  s.detect_ok = false;
  if (!worker_task_start("dice_detect", DETECT_STACK_BYTES, detect_worker,
                         &s.detect_done))
    s.detect_done = true;
}

static void finish_reading(void) {
  worker_task_wait();
  ui_delete_obj(&s.progress);
  if (!s.detect_ok) {
    dialog_show_error_timeout("Failed to read the photo", show_camera, 0);
    stage_set(STAGE_REVIEW);
    return;
  }
  if (s.dice.count == 0) {
    dialog_show_error_timeout(
        "No dice found.\nUse white dice with dark pips, evenly lit.",
        show_camera, 0);
    stage_set(STAGE_REVIEW);
    return;
  }
  show_review();
}

static void timer_cb(lv_timer_t *timer) {
  (void)timer;
  if (s.closing)
    return;
  int stage = stage_get();
  if (stage == STAGE_GRABBED) {
    start_reading();
  } else if (stage == STAGE_READING) {
    if (s.detect_done)
      finish_reading();
  } else if (stage == STAGE_PREVIEW && s.camera_img) {
    portENTER_CRITICAL_SAFE(&pool_lock);
    int index = frame_pool_claim(&cam.pool);
    portEXIT_CRITICAL_SAFE(&pool_lock);
    if (index < 0)
      return;
    s.preview_dsc = image_of(cam.preview[index], (uint32_t)cam.preview_size);
    lv_image_set_src(s.camera_img, &s.preview_dsc);
    // Live camera preview counts as activity: hold off screensaver/session lock
    lv_display_trigger_activity(NULL);
  }
}

static void show_camera(void) {
  if (!s.screen)
    return;
  clear_screen();
  free_photo();
  secure_memzero(&s.dice, sizeof(s.dice));
  stage_set(STAGE_PREVIEW);

  if (!start_camera() || !allocate_photo()) {
    stop_camera();
    dialog_show_error_timeout("Failed to start camera", s.return_callback, 0);
    return;
  }

  lv_obj_t *frame = lv_obj_create(s.screen);
  lv_obj_set_size(frame, cam.preview_size, cam.preview_size);
  lv_obj_center(frame);
  theme_apply_transparent_container(frame);
  lv_obj_clear_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(frame, capture_cb, LV_EVENT_CLICKED, NULL);
  s.camera_img = lv_image_create(frame);
  lv_obj_center(s.camera_img);

  theme_create_page_title(s.screen, "Scan Dice");
  lv_obj_t *hint = theme_create_label(
      s.screen, "Hold flat above the dice, tap to capture", false);
  lv_obj_set_style_text_color(hint, highlight_color(), 0);
  lv_obj_set_width(hint, LV_PCT(95));
  lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -theme_default_padding());
  ui_create_back_button(s.screen, leave_cb);
}

void dice_scan_page_create(lv_obj_t *parent, void (*return_cb)(void)) {
  session_cleanup_register(dice_scan_page_destroy);
  if (!parent)
    return;
  secure_memzero(&s, sizeof(s));
  s.return_callback = return_cb;
  s.selected = -1;

  if (!app_video_is_ready()) {
    dialog_show_error_timeout("Camera not available", return_cb, 0);
    return;
  }
  s.screen = theme_create_page_container(parent);
  s.timer = lv_timer_create(timer_cb, UI_TIMER_MS, NULL);
  show_camera();
}

void dice_scan_page_show(void) { ui_show(s.screen); }

void dice_scan_page_hide(void) { ui_hide(s.screen); }

void dice_scan_page_destroy(void) {
  session_cleanup_unregister(dice_scan_page_destroy);
  s.closing = true;
  if (s.timer) {
    lv_timer_delete(s.timer);
    s.timer = NULL;
  }
  // The worker reads the photo and writes the dice.
  worker_task_wait();
  bool locked = bsp_display_lock(1000);
  ui_delete_obj(&s.progress);
  ui_delete_obj(&s.screen);
  if (locked)
    bsp_display_unlock();
  stop_camera();
  free_photo();
  secure_memzero(&s, sizeof(s));
}

size_t dice_scan_get_rolls(char *out, size_t out_size) {
  if (!out || !s.accepted || s.dice.count == 0 || s.dice.count >= out_size)
    return 0;
  for (size_t i = 0; i < s.dice.count; i++)
    out[i] = (char)('0' + s.dice.dice[i].value);
  out[s.dice.count] = '\0';
  return s.dice.count;
}
