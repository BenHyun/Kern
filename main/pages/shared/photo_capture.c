// Photo Capture - Camera preview that turns into one photo when tapped

#include "photo_capture.h"
#include "../../qr/frame_pool.h"
#include "../../ui/input_helpers.h"
#include "../../ui/theme_widgets.h"
#include "../../utils/camera_pipeline.h"
#include "../../utils/secure_mem.h"
#include "video.h"
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <string.h>

static const char *TAG = "photo_capture";

#define CAMERA_FALLBACK_SIZE 800
#define UI_TIMER_MS 30
#define AE_TARGET 80

static portMUX_TYPE pool_lock = portMUX_INITIALIZER_UNLOCKED;

// Outlives a capture if a stop cannot confirm that the PPA is idle, so that DMA
// never writes to freed memory.
static struct {
  camera_pipeline_t pipeline;
  uint8_t *preview[FRAME_POOL_SIZE];
  size_t preview_bytes;
  int32_t preview_size;
  frame_pool_t pool;
} cam;

typedef enum {
  STAGE_IDLE,
  STAGE_PREVIEW,
  STAGE_GRAB,    // Waiting for the camera task to copy a frame
  STAGE_GRABBED, // Copied: the UI task owns `photo` from here
} stage_t;

static struct {
  lv_obj_t *camera_img;
  lv_timer_t *timer;
  void (*taken_cb)(photo_t photo);
  void (*leave_cb)(void);
  lv_image_dsc_t preview_dsc;
  volatile int stage; // stage_t, crosses from the camera task
  volatile bool closing;
  bool started; // The camera is this module's, not another page's
  photo_t photo;
} s;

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
  if (side != s.photo.size || (size_t)width * height * 2 > len)
    return;
  size_t x = (width - side) / 2, y = (height - side) / 2;
  for (uint32_t row = 0; row < side; row++)
    memcpy(s.photo.pixels + (size_t)row * side * 2,
           frame + ((y + row) * width + x) * 2, (size_t)side * 2);
#if CONFIG_KERN_CAMERA_ROTATE_180
  // The photo is shown and corrected by hand, so it is turned like the preview.
  uint16_t *pixels = (uint16_t *)s.photo.pixels;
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
  if (s.closing || (stage != STAGE_PREVIEW && stage != STAGE_GRAB) ||
      width == 0 || height == 0)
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

static bool allocate_photo(void) {
  uint32_t width = 0, height = 0;
  if (app_video_get_resolution(&width, &height) != ESP_OK || !width || !height)
    return false;
  photo_free(&s.photo);
  s.photo.size = visible_crop(width, height);
  s.photo.bytes = (size_t)s.photo.size * s.photo.size * 2;
  s.photo.pixels = heap_caps_malloc(s.photo.bytes, MALLOC_CAP_SPIRAM);
  return s.photo.pixels != NULL;
}

// --- Preview -------------------------------------------------------------

static void leave_cb(lv_event_t *e) {
  (void)e;
  if (s.closing || stage_get() == STAGE_IDLE)
    return;
  s.closing = true;
  camera_pipeline_request_stop(&cam.pipeline);
  if (s.leave_cb)
    s.leave_cb();
}

static void capture_cb(lv_event_t *e) {
  (void)e;
  if (!s.closing && stage_get() == STAGE_PREVIEW)
    stage_set(STAGE_GRAB);
}

static void hand_over(void) {
  // Let go of the preview buffers before they are freed.
  lv_image_set_src(s.camera_img, NULL);
  photo_t photo = s.photo;
  void (*taken_cb)(photo_t) = s.taken_cb;
  s.photo = (photo_t){0};
  photo_capture_stop();
  taken_cb(photo);
}

static void timer_cb(lv_timer_t *timer) {
  (void)timer;
  if (s.closing)
    return;
  int stage = stage_get();
  if (stage == STAGE_GRABBED) {
    hand_over();
  } else if (stage == STAGE_PREVIEW) {
    portENTER_CRITICAL_SAFE(&pool_lock);
    int index = frame_pool_claim(&cam.pool);
    portEXIT_CRITICAL_SAFE(&pool_lock);
    if (index < 0)
      return;
    const photo_t frame = {.pixels = cam.preview[index],
                           .size = (uint32_t)cam.preview_size};
    s.preview_dsc = photo_image(&frame);
    lv_image_set_src(s.camera_img, &s.preview_dsc);
    // Live camera preview counts as activity: hold off screensaver/session lock
    lv_display_trigger_activity(NULL);
  }
}

bool photo_capture_start(lv_obj_t *screen, const char *title, const char *hint,
                         void (*taken_cb)(photo_t photo), void (*leave)(void)) {
  photo_capture_stop();
  s.taken_cb = taken_cb;
  s.leave_cb = leave;
  // The camera task runs as soon as it is started, but does nothing while idle.
  s.started = true;
  if (!start_camera() || !allocate_photo()) {
    photo_capture_stop();
    return false;
  }

  lv_obj_t *frame = lv_obj_create(screen);
  lv_obj_set_size(frame, cam.preview_size, cam.preview_size);
  lv_obj_center(frame);
  theme_apply_transparent_container(frame);
  lv_obj_clear_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(frame, capture_cb, LV_EVENT_CLICKED, NULL);
  s.camera_img = lv_image_create(frame);
  lv_obj_center(s.camera_img);

  theme_create_page_title(screen, title);
  lv_obj_t *label = theme_create_label(screen, hint, false);
  lv_obj_set_style_text_color(label, highlight_color(), 0);
  lv_obj_set_width(label, LV_PCT(95));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -theme_default_padding());
  ui_create_back_button(screen, leave_cb);

  s.timer = lv_timer_create(timer_cb, UI_TIMER_MS, NULL);
  stage_set(STAGE_PREVIEW);
  return true;
}

void photo_capture_stop(void) {
  s.closing = true;
  if (s.timer)
    lv_timer_delete(s.timer);
  if (s.started)
    stop_camera();
  photo_free(&s.photo);
  secure_memzero(&s, sizeof(s));
}

// --- Photo ---------------------------------------------------------------

void photo_free(photo_t *photo) {
  SECURE_FREE_BUFFER(photo->pixels, photo->bytes);
  *photo = (photo_t){0};
}

static uint8_t rgb565_luma(uint16_t pixel) {
  uint32_t r = (pixel >> 11) & 31, g = (pixel >> 5) & 63, b = pixel & 31;
  // Rec. 601 weights, with 5 and 6 bit channels brought to 8.
  return (uint8_t)((r * 8 * 77 + g * 4 * 150 + b * 8 * 29) >> 8);
}

uint8_t *photo_to_gray(const photo_t *photo) {
  size_t pixels = (size_t)photo->size * photo->size;
  uint8_t *gray = heap_caps_malloc(pixels, MALLOC_CAP_SPIRAM);
  if (!gray)
    return NULL;
  const uint16_t *from = (const uint16_t *)photo->pixels;
  for (size_t i = 0; i < pixels; i++)
    gray[i] = rgb565_luma(from[i]);
  return gray;
}

bool photo_shrink(const photo_t *photo, uint32_t size, photo_t *shrunk) {
  shrunk->size = size;
  shrunk->bytes = (size_t)size * size * 2;
  shrunk->pixels = heap_caps_malloc(shrunk->bytes, MALLOC_CAP_SPIRAM);
  if (!shrunk->pixels)
    return false;
  const uint16_t *src = (const uint16_t *)photo->pixels;
  uint16_t *dst = (uint16_t *)shrunk->pixels;
  uint32_t from = photo->size, to = size;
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

lv_image_dsc_t photo_image(const photo_t *photo) {
  uint32_t size = photo->size;
  return (lv_image_dsc_t){
      .header = {.magic = LV_IMAGE_HEADER_MAGIC,
                 .cf = LV_COLOR_FORMAT_RGB565,
                 .w = size,
                 .h = size,
                 .stride = size * 2},
      .data_size = size * size * 2,
      .data = photo->pixels,
  };
}
