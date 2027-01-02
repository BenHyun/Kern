#include "dot_qr.h"
#include "../utils/blob_grid.h"
#include "../utils/secure_mem.h"
#include <math.h>
#include <stdlib.h>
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
#define MAX_PEAKS 600

// Modules around the seed. A code has at most 29 a side.
#define REACH 34
#define CELLS (2 * REACH + 1)
#define FINDER 7
#define MAX_SIDE 29
#define MAX_FINDER_ERRORS 5
#define MAX_TOTAL_ERRORS 9

struct dot_qr {
  blob_grid_t grid;
  int way;        // To look at the next frame
  float mass;     // Of a typical dot
  uint8_t *frame; // As it came
  uint8_t cells[CELLS][CELLS];
  float levels[MAX_SIDE][MAX_SIDE]; // How much stands out at each module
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

// Where module (r, c) of the upright code is in `cells`
static uint8_t *module_at(dot_qr_t *d, const code_t *code, int r, int c) {
  for (int t = 0; t < code->turns; t++) {
    int turned = code->modules - 1 - r;
    r = c;
    c = turned;
  }
  return &d->cells[code->r + r][code->c + c];
}

// Tells dents from the rest by how much the ones nearby stand out, as light
// falls on a plate unevenly. The modules that are alike in every code show what
// is what, and the others join in once they have been judged. Takes the peaks
// in the first `count` blobs.
static void judge_dents(dot_qr_t *d, const code_t *code, const blob_t *seed,
                        const grid_map_t *map, int count) {
  int n = code->modules;
  memset(d->levels, 0, sizeof(d->levels));
  static const float reach = 0.45f; // Of a module, off its place
  for (int i = 0; i < count; i++) {
    const blob_t *b = &d->grid.blobs[i];
    float u, v;
    grid_map_apply(map, b->x - seed->x, b->y - seed->y, &u, &v);
    if (fabsf(u - roundf(u)) > reach || fabsf(v - roundf(v)) > reach)
      continue;
    int r = (int)roundf(v) + REACH - code->r;
    int c = (int)roundf(u) + REACH - code->c;
    if (r < 0 || c < 0 || r >= n || c >= n)
      continue;
    for (int t = 0; t < code->turns; t++) { // Undoes module_at()
      int turned = n - 1 - c;
      c = r;
      r = turned;
    }
    d->levels[r][c] = fmaxf(d->levels[r][c], b->mass);
  }
  for (int pass = 0; pass < 4; pass++) {
    for (int r = 0; r < n; r++) {
      for (int c = 0; c < n; c++) {
        if (fixed_module(n, r, c) >= 0)
          continue;
        float sum[2] = {0}, weights[2] = {0};
        for (int y = 0; y < n; y++) {
          for (int x = 0; x < n; x++) {
            int on = fixed_module(n, y, x);
            if (on < 0 && pass > 0 && (y != r || x != c))
              on = *module_at(d, code, y, x) & 1;
            if (on < 0)
              continue;
            float far = (float)((y - r) * (y - r) + (x - c) * (x - c));
            float weight = 1.0f / (6.0f + far);
            sum[on] += weight * d->levels[y][x];
            weights[on] += weight;
          }
        }
        if (weights[0] <= 0 || weights[1] <= 0)
          continue;
        float limit = 0.5f * (sum[0] / weights[0] + sum[1] / weights[1]);
        // Bit 1 until the pass is over
        *module_at(d, code, r, c) |= d->levels[r][c] > limit ? 2 : 0;
      }
    }
    for (int r = 0; r < n; r++)
      for (int c = 0; c < n; c++)
        if (fixed_module(n, r, c) < 0)
          *module_at(d, code, r, c) >>= 1;
  }
}

static void draw(dot_qr_t *d, const code_t *code, uint8_t *out) {
  int n = code->modules, size = d->grid.size;
  int step = size / (n + 8), margin = (size - n * step) / 2;
  memset(out, 255, (size_t)size * (size_t)size);
  for (int r = 0; r < n; r++) {
    for (int c = 0; c < n; c++) {
      int on = fixed_module(n, r, c);
      if (on < 0)
        on = *module_at(d, code, r, c);
      for (int y = 0; on && y < step; y++)
        memset(out + (size_t)(margin + r * step + y) * (size_t)size + margin +
                   c * step,
               0, (size_t)step);
    }
  }
}

// With `peaks`, that many blobs are peaks to judge the modules by. The grid is
// fitted to the strongest.
static bool redraw_dots(dot_qr_t *d, int peaks, uint8_t *out) {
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
      if (peaks > 0)
        judge_dents(d, &code, seed, &map, peaks);
      draw(d, &code, out);
      return true;
    }
  }
  return false;
}

static int stronger(const void *a, const void *b) {
  float x = ((const blob_t *)a)->mass, y = ((const blob_t *)b)->mass;
  return (x < y) - (x > y);
}

static int further_down(const void *a, const void *b) {
  float x = ((const blob_t *)a)->y, y = ((const blob_t *)b)->y;
  return (x > y) - (x < y);
}

// Punched dents are dark on one side and shine on the other, so they have no
// outline. They still stand out from the metal around them, more than most
// scratches do.
static bool redraw_dents(dot_qr_t *d, int radius, bool dark, bool judge,
                         uint8_t *out) {
  blob_grid_t *g = &d->grid;
  if (radius < 2)
    return false;
  memcpy(d->frame, g->gray, (size_t)g->size * (size_t)g->size);
  blob_grid_fold(g, d->frame, radius, dark);
  blob_grid_find_peaks(g, radius, MAX_PEAKS, NULL, 0);
  static const float cuts[] = {0.5f, 0.35f, 0.65f, 0.25f};
  int found = g->count;
  d->mass = INFINITY; // None run together
  for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
    g->count = found;
    qsort(g->blobs, (size_t)found, sizeof(blob_t), stronger);
    if (found < MIN_DOTS)
      return false;
    float least = cuts[i] * g->blobs[MIN_DOTS / 2].mass;
    while (g->blobs[g->count - 1].mass < least)
      g->count--;
    if (g->count < MIN_DOTS)
      continue;
    qsort(g->blobs, (size_t)g->count, sizeof(blob_t), further_down);
    if (redraw_dots(d, judge ? found : 0, out))
      return true;
  }
  return false;
}

// --- Interface -----------------------------------------------------------

dot_qr_t *dot_qr_new(int size) {
  dot_qr_t *d = DOT_MALLOC(sizeof(*d));
  if (!d)
    return NULL;
  memset(d, 0, sizeof(*d));
  if (size > 0)
    d->frame = DOT_MALLOC((size_t)size * (size_t)size);
  if (!d->frame || !blob_grid_init(&d->grid, size)) {
    free(d->frame);
    free(d);
    return NULL;
  }
  return d;
}

void dot_qr_free(dot_qr_t *d) {
  if (!d)
    return;
  secure_memzero(d->frame, (size_t)d->grid.size * (size_t)d->grid.size);
  free(d->frame);
  blob_grid_free(&d->grid);
  secure_memzero(d, sizeof(*d));
  free(d);
}

uint8_t *dot_qr_frame(dot_qr_t *d) { return d ? d->grid.gray : NULL; }

bool dot_qr_redraw(dot_qr_t *d, uint8_t *out) {
  if (!d || !out)
    return false;
  // Radii for dents, as parts of a side
  static const int parts[] = {66, 100, 45};
  const int folds = 2 * (int)(sizeof(parts) / sizeof(parts[0]));
  const int ways = MAX_EROSIONS + folds;
  int way = d->way % ways;
  bool judge = d->way < ways; // Every other round goes by the strongest alone
  d->way = (d->way + 1) % (2 * ways);
  // Dots with an outline and dents in turn, one way a frame to keep the time a
  // frame takes short.
  bool dents = way % 2 != 0 || way >= 2 * MAX_EROSIONS;
  if (dents) {
    int fold = way >= 2 * MAX_EROSIONS ? way - MAX_EROSIONS : way / 2;
    return redraw_dents(d, d->grid.size / parts[fold / 2], fold % 2 == 0, judge,
                        out);
  }
  blob_grid_threshold(&d->grid, INK_RATIO, false);
  // The more the dots run together, the more has to come off to part them.
  for (int i = 0; i <= way / 2; i++)
    blob_grid_erode(&d->grid);
  return find_dots(d) && redraw_dots(d, 0, out);
}
