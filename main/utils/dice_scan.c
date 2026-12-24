#include "dice_scan.h"
#include "secure_mem.h"

#define SAMPLE 32
#define PIXELS (SAMPLE * SAMPLE)

// Both the camera preview and host fixtures use native little-endian RGB565.
static uint8_t gray(const uint8_t *p) {
  uint16_t v = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
  unsigned r = ((v >> 11) & 31) * 255 / 31;
  unsigned g = ((v >> 5) & 63) * 255 / 63;
  unsigned b = (v & 31) * 255 / 31;
  return (uint8_t)((77 * r + 150 * g + 29 * b) >> 8);
}

static unsigned percentile(const uint16_t hist[256], unsigned rank) {
  unsigned sum = 0;
  for (unsigned i = 0; i < 256; ++i) {
    sum += hist[i];
    if (sum > rank)
      return i;
  }
  return 255;
}

typedef struct {
  uint8_t pix[PIXELS];
  uint16_t hist[256];
  uint16_t queue[PIXELS];
} scan_scratch_t;

static char read_cell(const uint8_t *frame, unsigned side, unsigned x0,
                      unsigned y0, unsigned cell, scan_scratch_t *w) {
  char result = '?';
  unsigned margin = cell / 10;
  unsigned span = cell - 2 * margin;
  memset(w->hist, 0, sizeof(w->hist));

  // Ignore the outer 10% of each cell (tray walls and die corners).
  for (unsigned y = 0; y < SAMPLE; ++y) {
    unsigned sy = y0 + margin + (2 * y + 1) * span / (2 * SAMPLE);
    for (unsigned x = 0; x < SAMPLE; ++x) {
      unsigned sx = x0 + margin + (2 * x + 1) * span / (2 * SAMPLE);
      uint8_t v = gray(frame + 2 * ((size_t)sy * side + sx));
      w->pix[y * SAMPLE + x] = v;
      ++w->hist[v];
    }
  }
  // A small pip on a one face must still be included in the dark quantile.
  unsigned dark = percentile(w->hist, PIXELS / 100);
  unsigned light = percentile(w->hist, PIXELS * 3 / 4);
  if (light < 100 || light - dark < 55)
    goto done;
  unsigned threshold = (dark + light) / 2;

  unsigned dark_count = 0;
  for (unsigned y = 0; y < SAMPLE; ++y) {
    for (unsigned x = 0; x < SAMPLE; ++x) {
      unsigned i = y * SAMPLE + x;
      w->pix[i] = w->pix[i] <= threshold;
      dark_count += w->pix[i];
      // Pips should not touch the sampled perimeter. A clipped die, dark
      // background, tray wall, or strong shadow must be reviewed manually.
      if (w->pix[i] &&
          (x == 0 || y == 0 || x == SAMPLE - 1 || y == SAMPLE - 1))
        goto done;
    }
  }
  if (dark_count < 8 || dark_count > PIXELS * 35 / 100)
    goto done;

  unsigned count = 0, min_area = PIXELS, max_area = 0;
  for (unsigned i = 0; i < PIXELS; ++i) {
    if (!w->pix[i])
      continue;
    unsigned head = 0, tail = 1;
    w->queue[0] = (uint16_t)i;
    w->pix[i] = 0;
    unsigned min_x = SAMPLE, min_y = SAMPLE, max_x = 0, max_y = 0;

    // Four-connected flood fill. Mark on enqueue and never enqueue a pixel
    // twice, so the fixed-size queue cannot overflow.
    while (head < tail) {
      unsigned p = w->queue[head++];
      unsigned x = p % SAMPLE, y = p / SAMPLE;
      if (x < min_x)
        min_x = x;
      if (x > max_x)
        max_x = x;
      if (y < min_y)
        min_y = y;
      if (y > max_y)
        max_y = y;
      // The dark perimeter was rejected above; every visited point is inside.
      unsigned near[4] = {p - 1, p + 1, p - SAMPLE, p + SAMPLE};
      for (unsigned n = 0; n < 4; ++n) {
        unsigned q = near[n];
        if (w->pix[q]) {
          w->pix[q] = 0;
          w->queue[tail++] = (uint16_t)q;
        }
      }
    }
    unsigned width = max_x - min_x + 1, height = max_y - min_y + 1;
    // Reject elongated marks, large blobs, tiny specks, and irregular pips.
    if (tail < 8 || tail > PIXELS / 9 || width > 2 * height ||
        height > 2 * width || tail * 100 < width * height * 30)
      goto done;
    if (tail < min_area)
      min_area = tail;
    if (tail > max_area)
      max_area = tail;
    if (++count > 6)
      goto done;
  }
  if (count && max_area <= 3 * min_area)
    result = (char)('0' + count);

done:
  return result;
}

bool dice_scan_rgb565(const uint8_t *rgb565, size_t len, unsigned size,
                      char out[DICE_SCAN_COUNT + 1]) {
  if (!out)
    return false;
  memset(out, '?', DICE_SCAN_COUNT);
  out[DICE_SCAN_COUNT] = '\0';
  // Keep arithmetic bounded and reject previews too small for pip detection.
  if (!rgb565 || size < 240 || size > 4096 ||
      len < 2 * (size_t)size * size)
    return false;

  scan_scratch_t *w = malloc(sizeof(*w));
  if (!w)
    return false;
  unsigned cell = size / DICE_SCAN_COLS;
  unsigned left = (size - cell * DICE_SCAN_COLS) / 2;
  unsigned top = (size - cell * DICE_SCAN_ROWS) / 2;
  for (unsigned y = 0; y < DICE_SCAN_ROWS; ++y)
    for (unsigned x = 0; x < DICE_SCAN_COLS; ++x)
      out[y * DICE_SCAN_COLS + x] = read_cell(
          rgb565, size, left + x * cell, top + y * cell, cell, w);
  SECURE_FREE_BUFFER(w, sizeof(*w));
  return true;
}
