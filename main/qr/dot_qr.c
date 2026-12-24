#include "dot_qr.h"
#include "../utils/blob_grid.h"
#include "../utils/secure_mem.h"
#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#define DOT_MALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define DOT_MALLOC(n) malloc(n)
#endif

#define INK_RATIO 0.68f    // A dot is darker than this share of the paper
#define MIN_DOT_PIXELS 5   // After the outline has been eroded away
#define MIN_DOT_FILL 0.45f // Share of its bounding box: letters fall short
#define MIN_DOTS 90        // Three finder patterns alone have 99 dots
#define MAX_EROSIONS 4
#define SEEDS 90

// Modules around the seed. A code has at most 29 a side.
#define REACH 34
#define CELLS (2 * REACH + 1)
#define FINDER 7
#define MAX_FINDER_ERRORS 5
#define MAX_TOTAL_ERRORS 9

struct dot_qr {
  blob_grid_t grid;
  int erosions; // For the next frame
  float mass;   // Of a typical dot
  uint8_t cells[CELLS][CELLS];
  uint8_t finder_errors[CELLS][CELLS];
};

// --- Dots ----------------------------------------------------------------

static bool find_dots(dot_qr_t *d) {
  blob_grid_t *g = &d->grid;
  g->count = 0;
  int pixels = g->size * g->size;
  float largest = (float)pixels / (21.0f * 21.0f);
  for (int i = 0; i < pixels && g->count < BLOB_GRID_MAX_BLOBS; i++) {
    if (g->mask[i] != 1)
      continue;
    blob_t dot = blob_grid_collect(g, i);
    float w = (float)(dot.x1 - dot.x0 + 1), h = (float)(dot.y1 - dot.y0 + 1);
    if (dot.mass >= MIN_DOT_PIXELS && dot.mass <= largest &&
        dot.mass >= MIN_DOT_FILL * w * h && w <= 2.6f * h && h <= 2.6f * w)
      g->blobs[g->count++] = dot;
  }
  if (g->count < MIN_DOTS)
    return false;

  float mass = blob_grid_typical_mass(g);
  d->mass = mass;

  int kept = 0;
  for (int i = 0; i < g->count; i++)
    if (g->blobs[i].mass > 0.25f * mass && g->blobs[i].mass < 3.5f * mass)
      g->blobs[kept++] = g->blobs[i];
  g->count = kept;
  return kept >= MIN_DOTS;
}

static uint8_t *cell_at(dot_qr_t *d, float u, float v) {
  int c = (int)roundf(u) + REACH, r = (int)roundf(v) + REACH;
  return u > -REACH && v > -REACH && c < CELLS && r < CELLS && c >= 0 && r >= 0
             ? &d->cells[r][c]
             : NULL;
}

static void fill_cells(dot_qr_t *d, const blob_t *seed, const grid_map_t *map) {
  int n = d->grid.size;
  memset(d->cells, 0, sizeof(d->cells));
  for (int i = 0; i < d->grid.count; i++) {
    const blob_t *dot = &d->grid.blobs[i];
    float u, v;
    if (dot->mass < 1.8f * d->mass) {
      grid_map_apply(map, dot->x - seed->x, dot->y - seed->y, &u, &v);
      uint8_t *cell = cell_at(d, u, v);
      if (cell)
        *cell = 1;
      continue;
    }
    // Dots that run together: every module with a fair share of the ink is on.
    uint16_t ink[5][5] = {{0}};
    grid_map_apply(map, dot->x - seed->x, dot->y - seed->y, &u, &v);
    float cu = roundf(u), cv = roundf(v);
    for (int y = dot->y0; y <= dot->y1; y++) {
      for (int x = dot->x0; x <= dot->x1; x++) {
        if (d->grid.mask[y * n + x] != 2)
          continue;
        grid_map_apply(map, (float)x - seed->x, (float)y - seed->y, &u, &v);
        float du = roundf(u) - cu + 2, dv = roundf(v) - cv + 2;
        if (du >= 0 && dv >= 0 && du < 5 && dv < 5)
          ink[(int)dv][(int)du]++;
      }
    }
    for (int dv = 0; dv < 5; dv++)
      for (int du = 0; du < 5; du++) {
        uint8_t *cell = cell_at(d, cu + (float)(du - 2), cv + (float)(dv - 2));
        if (cell && (float)ink[dv][du] > 0.45f * d->mass)
          *cell = 1;
      }
  }
}

// --- Code ----------------------------------------------------------------

static bool finder_module(int r, int c) {
  int ring = abs(r - 3) > abs(c - 3) ? abs(r - 3) : abs(c - 3);
  return ring != 2;
}

typedef struct {
  int r, c; // Top left module in `cells`
  int modules;
  int turns; // Quarter turns to upright
} code_t;

static bool find_code(dot_qr_t *d, code_t *code) {
  for (int r = 0; r + FINDER <= CELLS; r++) {
    for (int c = 0; c + FINDER <= CELLS; c++) {
      int errors = 0;
      for (int i = 0; i < FINDER * FINDER && errors <= MAX_FINDER_ERRORS; i++)
        errors += d->cells[r + i / FINDER][c + i % FINDER] !=
                  finder_module(i / FINDER, i % FINDER);
      d->finder_errors[r][c] = (uint8_t)errors;
    }
  }
  int best = MAX_TOTAL_ERRORS + 1;
  for (int modules = 21; modules <= 29; modules += 4) {
    int far = modules - FINDER;
    for (int r = 0; r + modules <= CELLS; r++) {
      for (int c = 0; c + modules <= CELLS; c++) {
        // Clockwise from the top left
        const int errors[4] = {
            d->finder_errors[r][c], d->finder_errors[r][c + far],
            d->finder_errors[r + far][c + far], d->finder_errors[r + far][c]};
        for (int missing = 0; missing < 4; missing++) {
          int sum = 0;
          for (int i = 0; i < 4; i++)
            if (i != missing)
              sum += errors[i] > MAX_FINDER_ERRORS ? best : errors[i];
          if (sum < best) {
            best = sum;
            *code = (code_t){r, c, modules, (missing + 2) % 4};
          }
        }
      }
    }
  }
  return best <= MAX_TOTAL_ERRORS;
}

// The modules every code of this size has alike: -1 for those that vary.
static int fixed_module(int n, int r, int c) {
  int fr = r < 8 ? r : r >= n - 8 ? r - (n - FINDER) : -2;
  int fc = c < 8 ? c : c >= n - 8 ? c - (n - FINDER) : -2;
  if (fr != -2 && fc != -2 && !(r >= n - 8 && c >= n - 8)) {
    bool inside = fr >= 0 && fr < FINDER && fc >= 0 && fc < FINDER;
    return inside && finder_module(fr, fc);
  }
  if (r == 6 || c == 6)
    return (r + c) % 2 == 0;
  int ar = abs(r - (n - 7)), ac = abs(c - (n - 7));
  if (n > 21 && ar <= 2 && ac <= 2)
    return (ar > ac ? ar : ac) != 1;
  return -1;
}

static void draw(const dot_qr_t *d, const code_t *code, uint8_t *out) {
  int n = code->modules, size = d->grid.size;
  int step = size / (n + 8), margin = (size - n * step) / 2;
  memset(out, 255, (size_t)size * (size_t)size);
  for (int r = 0; r < n; r++) {
    for (int c = 0; c < n; c++) {
      int on = fixed_module(n, r, c);
      if (on < 0) {
        int sr = r, sc = c;
        for (int t = 0; t < code->turns; t++) {
          int turned = n - 1 - sr;
          sr = sc;
          sc = turned;
        }
        on = d->cells[code->r + sr][code->c + sc];
      }
      for (int y = 0; on && y < step; y++)
        memset(out + (size_t)(margin + r * step + y) * (size_t)size + margin +
                   c * step,
               0, (size_t)step);
    }
  }
}

static bool redraw_dots(dot_qr_t *d, uint8_t *out) {
  // Dots spread over the whole list, as it runs from top to bottom.
  for (int i = 0; i < SEEDS; i++) {
    const blob_t *seed =
        &d->grid.blobs[(2 * i + 1) * d->grid.count / (2 * SEEDS)];
    grid_map_t map;
    code_t code;
    if (!blob_grid_fit(&d->grid, seed, MIN_DOTS, &map))
      continue;
    fill_cells(d, seed, &map);
    if (find_code(d, &code)) {
      draw(d, &code, out);
      return true;
    }
  }
  return false;
}

// --- Interface -----------------------------------------------------------

dot_qr_t *dot_qr_new(int size) {
  dot_qr_t *d = DOT_MALLOC(sizeof(*d));
  if (!d)
    return NULL;
  memset(d, 0, sizeof(*d));
  if (!blob_grid_init(&d->grid, size)) {
    free(d);
    return NULL;
  }
  return d;
}

void dot_qr_free(dot_qr_t *d) {
  if (!d)
    return;
  blob_grid_free(&d->grid);
  secure_memzero(d, sizeof(*d));
  free(d);
}

uint8_t *dot_qr_frame(dot_qr_t *d) { return d ? d->grid.gray : NULL; }

bool dot_qr_redraw(dot_qr_t *d, uint8_t *out) {
  if (!d || !out)
    return false;
  blob_grid_threshold(&d->grid, INK_RATIO, false);
  // The more the dots run together, the more has to come off to part them. One
  // amount a frame keeps the time a frame takes short.
  d->erosions = d->erosions % MAX_EROSIONS + 1;
  for (int i = 0; i < d->erosions; i++)
    blob_grid_erode(&d->grid);
  return find_dots(d) && redraw_dots(d, out);
}
