#include "seed_plate.h"
#include "blob_grid.h"
#include "secure_mem.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#define PLATE_MALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define PLATE_MALLOC(n) malloc(n)
#endif

#define BITS SEED_PLATE_BITS
#define MAX_ROWS SEED_PLATE_MAX_ROWS
#define EROSIONS 5
#define SEEDS 12
#define MIN_SQUARES (12 * 12 * 8 / 10)
#define MIN_SQUARE_PIXELS 12
#define REACH 30 // Grid steps kept around the seed
#define CELLS (2 * REACH + 1)

// Squares are looked at in this many samples a side, over this much of a step:
// inside the grooves between them.
#define SAMPLES 17
#define SAMPLED 0.68f
#define MARK_RADIUS 0.32f // Of a step: where a mark is looked for
// Differences from the metal, as a share of it, that count for nothing and in
// full. What is between counts in part, which measures edges finer than pixels.
#define NO_CONTRAST 0.08f
#define FULL_CONTRAST 0.4f
// What a mark has to add over the plate's own dots, as a share of that circle
#define MIN_MARK 0.08f

typedef struct {
  blob_grid_t grid;
  uint8_t cells[CELLS][CELLS];
  float size[MAX_ROWS][BITS];
} work_t;

// --- Squares -------------------------------------------------------------

static bool find_squares(blob_grid_t *g) {
  int pixels = g->size * g->size;
  float side = (float)g->size / 11.0f; // Twelve do not fit when larger
  g->count = 0;
  for (int i = 0; i < pixels && g->count < BLOB_GRID_MAX_BLOBS; i++) {
    if (g->mask[i] != 1)
      continue;
    blob_t b = blob_grid_collect(g, i);
    float w = (float)(b.x1 - b.x0 + 1), h = (float)(b.y1 - b.y0 + 1);
    // A square on its corner fills half of its bounding box.
    if (b.mass >= MIN_SQUARE_PIXELS && b.mass <= side * side &&
        b.mass >= 0.35f * w * h && w < 1.8f * h && h < 1.8f * w)
      g->blobs[g->count++] = b;
  }
  if (g->count < MIN_SQUARES)
    return false;
  float typical = blob_grid_typical_mass(g);
  int kept = 0;
  for (int i = 0; i < g->count; i++)
    if (g->blobs[i].mass > 0.4f * typical && g->blobs[i].mass < 1.8f * typical)
      g->blobs[kept++] = g->blobs[i];
  g->count = kept;
  return kept >= MIN_SQUARES;
}

static int filled(const work_t *w, int r, int c, int rows, int columns) {
  int n = 0;
  for (int i = 0; i < rows; i++)
    for (int k = 0; k < columns; k++)
      if (r + i >= 0 && c + k >= 0 && r + i < CELLS && c + k < CELLS)
        n += w->cells[r + i][c + k];
  return n;
}

// The block of squares that has the shape of a plate, with nothing beside it.
static bool find_block(const work_t *w, int *top, int *left, int *rows,
                       int *columns) {
  static const int lengths[] = {25, 24, 13, 12};
  float best = 0.0f;
  for (int k = 0; k < 8; k++) {
    int h = k % 2 ? BITS : lengths[k / 2], v = k % 2 ? lengths[k / 2] : BITS;
    if (k == 7)
      continue; // 12 x 12 is the same both ways
    for (int r = 0; r + h <= CELLS; r++) {
      for (int c = 0; c + v <= CELLS; c++) {
        // Every edge must be there, and what lies beyond it not.
        const int in[4] = {filled(w, r, c, 1, v), filled(w, r + h - 1, c, 1, v),
                           filled(w, r, c, h, 1),
                           filled(w, r, c + v - 1, h, 1)};
        if (in[0] * 10 < v * 6 || in[1] * 10 < v * 6 || in[2] * 10 < h * 6 ||
            in[3] * 10 < h * 6)
          continue;
        const int out[4] = {
            filled(w, r - 1, c, 1, v), filled(w, r + h, c, 1, v),
            filled(w, r, c - 1, h, 1), filled(w, r, c + v, h, 1)};
        if (out[0] * 3 > v || out[1] * 3 > v || out[2] * 3 > h ||
            out[3] * 3 > h)
          continue;
        float share = (float)filled(w, r, c, h, v) / (float)(h * v);
        if (share < 0.85f || share * (float)(h * v) <= best)
          continue;
        best = share * (float)(h * v);
        *top = r;
        *left = c;
        *rows = h;
        *columns = v;
      }
    }
  }
  return best > 0.0f;
}

static bool find_plate(work_t *w, seed_plate_t *plate) {
  blob_grid_t *g = &w->grid;
  for (int i = 0; i < SEEDS; i++) {
    const blob_t *seed = &g->blobs[(2 * i + 1) * g->count / (2 * SEEDS)];
    grid_map_t map, back;
    if (!blob_grid_fit(g, seed, MIN_SQUARES, &map))
      continue;
    memset(w->cells, 0, sizeof(w->cells));
    for (int k = 0; k < g->count; k++) {
      float u, v;
      grid_map_apply(&map, g->blobs[k].x - seed->x, g->blobs[k].y - seed->y, &u,
                     &v);
      if (fabsf(u) < REACH && fabsf(v) < REACH && fabsf(u - roundf(u)) < 0.3f &&
          fabsf(v - roundf(v)) < 0.3f)
        w->cells[(int)roundf(v) + REACH][(int)roundf(u) + REACH] = 1;
    }
    int top = 0, left = 0, rows = 0, columns = 0;
    if (!find_block(w, &top, &left, &rows, &columns) ||
        !grid_map_invert(&map, &back))
      continue;

    // Rows run along the short side. (column, row) to grid, without mirroring:
    // u = left + column, v = top + row; or, for a plate lying on its side,
    // u = left + row, v = bottom - column.
    float u0 = (float)(left - REACH), v0 = (float)(top - REACH);
    bool lying = columns != BITS;
    float uc = lying ? 0 : 1, ur = lying ? 1 : 0;
    float vc = lying ? -1 : 0, vr = lying ? 0 : 1;
    if (lying)
      v0 += (float)(rows - 1);
    plate->rows = lying ? columns : rows;
    const float *m = back.m;
    const float full[3][3] = {
        {m[0] + seed->x * m[6], m[1] + seed->x * m[7], m[2] + seed->x},
        {m[3] + seed->y * m[6], m[4] + seed->y * m[7], m[5] + seed->y},
        {m[6], m[7], 1.0f}};
    for (int r = 0; r < 3; r++) {
      const float *f = full[r];
      plate->to_frame[3 * r] = f[0] * uc + f[1] * vc;
      plate->to_frame[3 * r + 1] = f[0] * ur + f[1] * vr;
      plate->to_frame[3 * r + 2] = f[0] * u0 + f[1] * v0 + f[2];
    }
    return true;
  }
  return false;
}

// --- Marks ---------------------------------------------------------------

static int compare_levels(const void *a, const void *b) {
  return *(const uint8_t *)a - *(const uint8_t *)b;
}

// How much of the middle of a square does not look like the rest of it. Punched
// metal is dark on one side of the hole and shines on the other: both count.
static float mark_size(const blob_grid_t *g, const seed_plate_t *plate, int row,
                       int column) {
  uint8_t level[SAMPLES][SAMPLES], rim[SAMPLES * SAMPLES];
  int rim_count = 0;
  for (int i = 0; i < SAMPLES; i++) {
    for (int k = 0; k < SAMPLES; k++) {
      float dc = ((float)k / (SAMPLES - 1) - 0.5f) * SAMPLED;
      float dr = ((float)i / (SAMPLES - 1) - 0.5f) * SAMPLED;
      float x, y;
      seed_plate_position(plate, (float)column + dc, (float)row + dr, &x, &y);
      int px = (int)(x + 0.5f), py = (int)(y + 0.5f);
      px = px < 0 ? 0 : px >= g->size ? g->size - 1 : px;
      py = py < 0 ? 0 : py >= g->size ? g->size - 1 : py;
      level[i][k] = g->gray[py * g->size + px];
      if (dc * dc + dr * dr > MARK_RADIUS * MARK_RADIUS)
        rim[rim_count++] = level[i][k];
    }
  }
  qsort(rim, (size_t)rim_count, 1, compare_levels);
  float metal = (float)rim[rim_count / 2];
  float off = 0.0f;
  int inside = 0;
  for (int i = 0; i < SAMPLES; i++) {
    for (int k = 0; k < SAMPLES; k++) {
      float dc = ((float)k / (SAMPLES - 1) - 0.5f) * SAMPLED;
      float dr = ((float)i / (SAMPLES - 1) - 0.5f) * SAMPLED;
      if (dc * dc + dr * dr > MARK_RADIUS * MARK_RADIUS)
        continue;
      inside++;
      float contrast = fabsf((float)level[i][k] - metal) / (metal + 1.0f);
      contrast = (contrast - NO_CONTRAST) / (FULL_CONTRAST - NO_CONTRAST);
      off += contrast < 0.0f ? 0.0f : contrast > 1.0f ? 1.0f : contrast;
    }
  }
  secure_memzero(level, sizeof(level));
  return off / (float)inside;
}

static int compare_sizes(const void *a, const void *b) {
  float x = *(const float *)a, y = *(const float *)b;
  return (x > y) - (x < y);
}

// Splits the squares into two groups where that leaves each most alike (Otsu).
static void read_marks(work_t *w, seed_plate_t *plate) {
  int n = plate->rows * BITS;
  float sorted[MAX_ROWS * BITS], total = 0.0f;
  for (int i = 0; i < n; i++) {
    float size = mark_size(&w->grid, plate, i / BITS, i % BITS);
    w->size[i / BITS][i % BITS] = size;
    sorted[i] = size;
    total += size;
  }
  qsort(sorted, (size_t)n, sizeof(sorted[0]), compare_sizes);
  float best = -1.0f, low = 0, high = 0, sum = 0.0f;
  for (int i = 1; i < n; i++) {
    sum += sorted[i - 1];
    float a = sum / (float)i, b = (total - sum) / (float)(n - i);
    float between = (b - a) * (b - a) * (float)i * (float)(n - i);
    if (between > best) {
      best = between;
      low = a;
      high = b;
    }
  }
  secure_memzero(sorted, sizeof(sorted));
  bool any = high - low >= MIN_MARK && high >= 1.7f * low;
  float limit = 0.5f * (low + high), doubt = 0.22f * (high - low);
  for (int r = 0; r < plate->rows; r++) {
    for (int c = 0; c < BITS; c++) {
      plate->marked[r][c] = any && w->size[r][c] > limit;
      plate->uncertain[r][c] = any && fabsf(w->size[r][c] - limit) < doubt;
    }
  }
}

// --- Interface -----------------------------------------------------------

// `scale` times the size of the frame, which keeps narrow grooves open.
static void copy_frame(blob_grid_t *g, const uint8_t *gray, int size,
                       int scale) {
  for (int y = 0; y < g->size; y++) {
    for (int x = 0; x < g->size; x++) {
      int x0 = x / scale, y0 = y / scale;
      int x1 = x0 + 1 < size ? x0 + 1 : x0, y1 = y0 + 1 < size ? y0 + 1 : y0;
      int fx = x % scale, fy = y % scale;
      int top = gray[y0 * size + x0] * (scale - fx) + gray[y0 * size + x1] * fx;
      int low = gray[y1 * size + x0] * (scale - fx) + gray[y1 * size + x1] * fx;
      g->gray[y * g->size + x] =
          (uint8_t)((top * (scale - fy) + low * fy) / (scale * scale));
    }
  }
}

static bool detect(const uint8_t *gray, int size, int scale,
                   seed_plate_t *plate) {
  work_t *w = PLATE_MALLOC(sizeof(*w));
  if (!w)
    return false;
  bool found = false;
  // Bare metal differs from the grooves more or less, depending on the light.
  static const float ratios[] = {0.88f, 1.0f, 0.75f};
  if (blob_grid_init(&w->grid, size * scale)) {
    copy_frame(&w->grid, gray, size, scale);
    // One will do for the enlarged frame, which takes four times as long.
    for (int i = 0; i < (scale > 1 ? 1 : 3) && !found; i++) {
      blob_grid_threshold(&w->grid, ratios[i], true);
      blob_grid_fill_holes(&w->grid);
      for (int k = 0; k < EROSIONS && !found; k++) {
        blob_grid_erode(&w->grid);
        found = find_squares(&w->grid) && find_plate(w, plate);
      }
    }
    if (found)
      read_marks(w, plate);
    blob_grid_free(&w->grid);
  }
  secure_memzero(w, sizeof(*w));
  free(w);
  for (int i = 0; i < 6 && found; i++)
    plate->to_frame[i] /= (float)scale;
  return found;
}

bool seed_plate_detect(const uint8_t *gray, int size, seed_plate_t *plate) {
  if (!gray || !plate || size < 1)
    return false;
  secure_memzero(plate, sizeof(*plate));
  if (!detect(gray, size, 1, plate) && !detect(gray, size, 2, plate))
    return false;
  int best = 0, turns = seed_plate_turns(plate);
  float steepest = 0.0f;
  for (int i = 0; i < turns; i++) {
    float x0, y0, x1, y1;
    seed_plate_position(plate, 0, 0, &x0, &y0);
    seed_plate_position(plate, 0, (float)(plate->rows - 1), &x1, &y1);
    float down = (y1 - y0) / hypotf(x1 - x0, y1 - y0);
    if (i == 0 || down > steepest) {
      steepest = down;
      best = i;
    }
    seed_plate_turn(plate);
  }
  for (int i = 0; i < best; i++)
    seed_plate_turn(plate);
  return true;
}

int seed_plate_turns(const seed_plate_t *plate) {
  return plate->rows == BITS ? 4 : 2;
}

void seed_plate_turn(seed_plate_t *plate) {
  seed_plate_t old = *plate;
  int rows = plate->rows;
  bool quarter = rows == BITS;
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < BITS; c++) {
      int from_c = quarter ? r : BITS - 1 - c;
      int from_r = quarter ? BITS - 1 - c : rows - 1 - r;
      plate->marked[r][c] = old.marked[from_r][from_c];
      plate->uncertain[r][c] = old.uncertain[from_r][from_c];
    }
  }
  for (int i = 0; i < 3; i++) {
    const float *f = &old.to_frame[3 * i];
    float *t = &plate->to_frame[3 * i];
    if (quarter) {
      t[0] = -f[1];
      t[1] = f[0];
      t[2] = f[1] * (BITS - 1) + f[2];
    } else {
      t[0] = -f[0];
      t[1] = -f[1];
      t[2] = f[0] * (BITS - 1) + f[1] * (float)(rows - 1) + f[2];
    }
  }
  secure_memzero(&old, sizeof(old));
}

uint16_t seed_plate_number(const seed_plate_t *plate, int row) {
  uint16_t number = 0;
  for (int c = 0; c < BITS; c++)
    number = (uint16_t)(number << 1 | plate->marked[row][c]);
  return number;
}

void seed_plate_position(const seed_plate_t *plate, float column, float row,
                         float *x, float *y) {
  const float *m = plate->to_frame;
  float w = m[6] * column + m[7] * row + m[8];
  *x = (m[0] * column + m[1] * row + m[2]) / w;
  *y = (m[3] * column + m[4] * row + m[5]) / w;
}
