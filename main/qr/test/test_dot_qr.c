/* Dotted codes, drawn the way a hand marks them, must decode to their text
 * once redrawn. */
#include "dot_codes.h"
#include "dot_qr.h"
#include "k_quirc.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define FRAMES 20 // Tries: every way the reader has

static uint32_t rng_state;

static float noise(void) { // -1 to 1
  rng_state = rng_state * 1664525u + 1013904223u;
  return (float)(rng_state >> 8) / 8388608.0f - 1.0f;
}

typedef struct {
  const char *name;
  int size;
  float side;   // Of the code, as a share of the frame
  float turn;   // Radians
  float tilt;   // Perspective
  float jitter; // Largest offset of a dot, in modules
  float dot;    // Diameter, in modules
  bool grid;    // Printed lines and a shadow
  bool dents;   // Punched in scratched metal, seen a little blurred
} scene_t;

// Every pixel is traced back to the page, which is flat and seen at an angle.
static void draw(const scene_t *s, int code, uint8_t *gray) {
  int n = codes[code].modules;
  static float dx[29][29], dy[29][29], radius[29][29];
  for (int r = 0; r < n; r++) {
    for (int c = 0; c < n; c++) {
      dx[r][c] = s->jitter * noise();
      dy[r][c] = s->jitter * noise();
      radius[r][c] = 0.5f * s->dot * (1.0f + 0.12f * noise());
    }
  }
  float module = s->side * (float)s->size / (float)n;
  float cs = cosf(s->turn), sn = sinf(s->turn);
  for (int y = 0; y < s->size; y++) {
    for (int x = 0; x < s->size; x++) {
      float px = (float)x - (float)s->size / 2;
      float py = (float)y - (float)s->size / 2;
      float w = 1.0f + s->tilt * (px + 0.6f * py) / (float)s->size;
      float u = (cs * px + sn * py) / (w * module) + (float)n / 2;
      float v = (cs * py - sn * px) / (w * module) + (float)n / 2;
      float light = 200.0f;
      if (s->grid && u >= 0 && v >= 0 && u <= n && v <= n &&
          (fabsf(u - roundf(u)) < 0.04f || fabsf(v - roundf(v)) < 0.04f))
        light = 120.0f;
      // A dot can stray into the next module.
      for (int r = (int)floorf(v) - 1; r <= (int)floorf(v) + 1; r++) {
        for (int c = (int)floorf(u) - 1; c <= (int)floorf(u) + 1; c++) {
          if (r < 0 || c < 0 || r >= n || c >= n ||
              codes[code].rows[r][c] != '#')
            continue;
          float ex = u - ((float)c + 0.5f + dx[r][c]);
          float ey = v - ((float)r + 0.5f + dy[r][c]);
          if (ex * ex + ey * ey < radius[r][c] * radius[r][c])
            // The far wall of a dent shines, the near one is dark
            light = !s->dents ? 45.0f : ex + ey > 0.0f ? 225.0f : 60.0f;
        }
      }
      if (s->grid && px > 0.1f * (float)s->size)
        light *= 0.6f;
      if (s->dents) {
        light *= 0.55f + 0.4f * (float)x / (float)s->size;
        // Scratches, dark and shining
        if (fabsf(0.3f * px + py - 40.0f) < 1.2f)
          light += 40.0f;
        if (fabsf(px - 0.2f * py + 70.0f) < 1.0f)
          light -= 30.0f;
      }
      gray[y * s->size + x] = (uint8_t)(light + 5.0f * noise());
    }
  }
  for (int pass = 0; s->dents && pass < 3; pass++)
    for (int i = s->size + 1; i < s->size * (s->size - 1) - 1; i++)
      gray[i] = (uint8_t)((2 * gray[i] + gray[i - 1] + gray[i + 1] +
                           gray[i - s->size] + gray[i + s->size]) /
                          6);
}

static k_quirc_result_t result;

static bool reads(int size, const uint8_t *gray, const char *text) {
  dot_qr_t *d = dot_qr_new(size);
  k_quirc_t *q = k_quirc_new();
  assert(d && q && k_quirc_resize(q, size, size) == 0);
  bool ok = false;
  for (int i = 0; i < FRAMES && !ok; i++) {
    memcpy(dot_qr_frame(d), gray, (size_t)size * (size_t)size);
    if (!dot_qr_redraw(d, k_quirc_begin(q, NULL, NULL)))
      continue;
    k_quirc_end(q, false);
    if (k_quirc_count(q) != 1 ||
        k_quirc_decode(q, 0, &result) != K_QUIRC_SUCCESS)
      continue;
    ok = true;
    // Reading something else than what was marked is never acceptable.
    assert(text && result.data.payload_len == (int)strlen(text));
    assert(!memcmp(result.data.payload, text, strlen(text)));
  }
  k_quirc_destroy(q);
  dot_qr_free(d);
  return ok;
}

int main(void) {
  static const scene_t scenes[] = {
      {"square on", 600, 0.8f, 0.0f, 0.0f, 0.0f, 0.6f, false},
      {"by hand", 600, 0.8f, 0.05f, 0.1f, 0.15f, 0.6f, true},
      {"small frame", 400, 0.85f, -0.05f, 0.1f, 0.15f, 0.6f, true},
      {"far", 640, 0.6f, 0.1f, 0.1f, 0.12f, 0.6f, true},
      {"sideways", 600, 0.8f, 1.6f, 0.1f, 0.15f, 0.6f, true},
      {"upside down", 600, 0.8f, 3.1f, 0.1f, 0.15f, 0.6f, true},
      {"diagonal", 600, 0.6f, 0.8f, 0.1f, 0.12f, 0.6f, true},
      {"tilted", 600, 0.7f, 0.1f, 0.35f, 0.12f, 0.6f, true},
      {"fine pen", 600, 0.8f, 0.05f, 0.1f, 0.15f, 0.4f, true},
      {"touching", 600, 0.85f, 0.05f, 0.05f, 0.05f, 0.95f, true},
      {"dents", 600, 0.75f, 0.05f, 0.05f, 0.15f, 0.55f, false, true},
      {"dents sideways", 640, 0.7f, 1.6f, 0.1f, 0.2f, 0.55f, false, true},
      {"dents small", 480, 0.8f, 3.1f, 0.1f, 0.15f, 0.5f, false, true},
  };
  static uint8_t gray[640 * 640];
  int failures = 0;
  for (size_t s = 0; s < COUNT(scenes); s++) {
    for (size_t c = 0; c < COUNT(codes); c++) {
      rng_state = (uint32_t)(s * 100 + c + 1);
      draw(&scenes[s], (int)c, gray);
      if (!reads(scenes[s].size, gray, codes[c].text)) {
        printf("dot_qr: %s, %d modules: not read\n", scenes[s].name,
               codes[c].modules);
        failures++;
      }
    }
  }

  // Nothing to read: an empty page, and dots on no grid.
  memset(gray, 200, sizeof(gray));
  assert(!reads(600, gray, NULL));
  for (int i = 0; i < 400; i++) {
    int x = 300 + (int)(280 * noise()), y = 300 + (int)(280 * noise());
    for (int v = -6; v <= 6; v++)
      for (int u = -6; u <= 6; u++)
        if (u * u + v * v < 36)
          gray[(y + v) * 600 + x + u] = 40;
  }
  assert(!reads(600, gray, NULL));
  memset(gray, 0, sizeof(gray));
  assert(!reads(600, gray, NULL));
  assert(!dot_qr_new(8));

  if (!failures)
    printf("dot_qr: all tests passed\n");
  return failures != 0;
}
