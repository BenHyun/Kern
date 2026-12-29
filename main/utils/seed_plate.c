#include "seed_plate.h"
#include "blob_grid.h"
#include "guide_dots.h"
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
#define COLUMNS (BITS + 1) // With one of labels
#define EROSIONS 5
#define DOT_EROSIONS 2
#define DOT_RATIO 0.75f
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

// For comparing the places of a blank plate with its guide dots
#define LOOK 11         // Samples a side of what a dot looks like
#define LOOK_STEP 0.07f // Of a step of the grid
#define LOOK_SHIFT 5    // Samples: how far off its place a dot may be
#define LOOK_BLOCK (LOOK + 2 * LOOK_SHIFT)
#define LOOKS 6
#define LOOK_CELLS (BITS + 3) // With the guide dots, and one around

typedef struct {
  float looks[LOOKS][LOOK][LOOK];
  float sums[LOOKS][LOOK][LOOK];
  float block[LOOK_BLOCK][LOOK_BLOCK], sorted[LOOK_BLOCK * LOOK_BLOCK];
  float like[LOOK_CELLS][LOOK_CELLS], contrast[LOOK_CELLS][LOOK_CELLS];
  int8_t off[LOOK_CELLS][LOOK_CELLS][2]; // Of the likeness, in samples
} looks_t;

typedef struct {
  blob_grid_t grid;
  uint8_t cells[CELLS][CELLS];
  float size[MAX_ROWS][COLUMNS];
  looks_t looks;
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
    // What fills the queue is a piece of something larger.
    if (b.mass >= MIN_SQUARE_PIXELS && b.mass <= side * side &&
        b.mass < BLOB_GRID_QUEUE && b.mass >= 0.35f * w * h && w < 1.8f * h &&
        h < 1.8f * w)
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

// The dots that some plates have in every square, marked or not, for when the
// light leaves the squares without an edge on some side.
static bool find_dots(blob_grid_t *g) {
  int pixels = g->size * g->size;
  float side = (float)g->size / 16.0f;
  g->count = 0;
  for (int i = 0; i < pixels && g->count < BLOB_GRID_MAX_BLOBS; i++) {
    if (g->mask[i] != 1)
      continue;
    blob_t b = blob_grid_collect(g, i);
    float w = (float)(b.x1 - b.x0 + 1), h = (float)(b.y1 - b.y0 + 1);
    if (b.mass >= 3.0f && b.mass <= side * side && b.mass >= 0.5f * w * h &&
        w < 2.0f * h && h < 2.0f * w)
      g->blobs[g->count++] = b;
  }
  if (g->count < MIN_SQUARES)
    return false;
  float typical = blob_grid_typical_mass(g);
  int kept = 0;
  for (int i = 0; i < g->count; i++)
    if (g->blobs[i].mass > 0.03f * typical && g->blobs[i].mass < 8.0f * typical)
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
  // Rows and columns, with a spare row or with labels
  static const int shapes[][2] = {{25, 13}, {13, 25}, {25, 12}, {12, 25},
                                  {24, 12}, {12, 24}, {13, 13}, {13, 12},
                                  {12, 13}, {12, 12}};
  float best = 0.0f;
  for (size_t k = 0; k < sizeof(shapes) / sizeof(shapes[0]); k++) {
    int h = shapes[k][0], v = shapes[k][1];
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
        if (out[0] * 10 >= v * 6 || out[1] * 10 >= v * 6 ||
            out[2] * 10 >= h * 6 || out[3] * 10 >= h * 6)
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
    bool lying = columns > rows;
    float uc = lying ? 0 : 1, ur = lying ? 1 : 0;
    float vc = lying ? -1 : 0, vr = lying ? 0 : 1;
    if (lying)
      v0 += (float)(rows - 1);
    plate->height = lying ? columns : rows;
    plate->width = lying ? rows : columns;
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

// From (column, row) as found
static void to_frame(const seed_plate_t *plate, float column, float row,
                     float *x, float *y) {
  const float *m = plate->to_frame;
  float w = m[6] * column + m[7] * row + m[8];
  *x = (m[0] * column + m[1] * row + m[2]) / w;
  *y = (m[3] * column + m[4] * row + m[5]) / w;
}

// From (column, row) of the reading to those as found
static void find_square(const seed_plate_t *plate, float *column, float *row) {
  float c = *column + (float)plate->label_column;
  float r = *row + (float)plate->label_row;
  if (plate->mirrored) {
    float swap = c;
    c = r;
    r = swap;
  }
  float right = (float)(plate->width - 1), bottom = (float)(plate->height - 1);
  switch (plate->turns) {
  case 0:
    *column = c;
    *row = r;
    break;
  case 1:
    *column = r;
    *row = bottom - c;
    break;
  case 2:
    *column = right - c;
    *row = bottom - r;
    break;
  default:
    *column = right - r;
    *row = c;
    break;
  }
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
      to_frame(plate, (float)column + dc, (float)row + dr, &x, &y);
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
  int rows = plate->height, columns = plate->width, n = 0;
  float sorted[MAX_ROWS * COLUMNS], total = 0.0f;
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < columns; c++) {
      float size = mark_size(&w->grid, plate, r, c);
      w->size[r][c] = size;
      // The digits of labels, which may be on any side, are no marks.
      if (((rows & 1) && (r == 0 || r == rows - 1)) ||
          ((columns & 1) && (c == 0 || c == columns - 1)))
        continue;
      sorted[n++] = size;
      total += size;
    }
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
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < columns; c++) {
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
    if (!found) {
      blob_grid_threshold(&w->grid, DOT_RATIO, false);
      for (int k = 0; k < DOT_EROSIONS && !found; k++) {
        blob_grid_erode(&w->grid);
        found = find_dots(&w->grid) && find_plate(w, plate);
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

// A quarter turn makes rows of the columns, which works if there are 12 or 13.
static bool can_turn(const seed_plate_t *plate, int turns) {
  if (plate->blank)
    return plate->guided_turns >> turns & 1;
  return turns % 2 == 0 || plate->height <= COLUMNS;
}

// --- Blank plates --------------------------------------------------------

#define NEAR_NEXT 0.32f // Of a step, off its place: may belong to the next
#define FAINT 0.35f     // Of a typical dot
#define MAX_BESIDE 5
#define FAINT_PEAK 0.1f // Sorted out by keep_marks()
#define LOW_PEAK 0.35f  // Of a guide dot: less is never a mark
#define HIGH_PEAK 0.8f  // More always is one
#define UNSURE 0.05f    // Of a guide dot, from the limit between them
#define OFF_PLACE 0.42f // Of a step
#define MIN_GAP 0.12f   // Of a guide dot: less is too blurred to tell
#define MAX_LOST 1
#define SAME 0.2f  // Of a step
#define NOISE 1.5f // Gray levels
#define LEAST_LIKE 0.15f
#define SURELY_LIKE 0.65f
#define MIN_LOOK_GAP 0.06f
#define UNSURE_LIKE 0.09f
#define EDGE 0.7f // Of a peak
#define MIN_PEAK 6
#define MAX_PEAKS 220
#define BLANK_MAX_MARKS 150 // With the guide dots. More: one in every square

static bool find_round_dots(blob_grid_t *g) {
  int pixels = g->size * g->size;
  float side = (float)g->size / 16.0f;
  g->count = 0;
  for (int i = 0; i < pixels && g->count < BLOB_GRID_MAX_BLOBS; i++) {
    if (g->mask[i] != 1)
      continue;
    blob_t b = blob_grid_collect(g, i);
    float w = (float)(b.x1 - b.x0 + 1), h = (float)(b.y1 - b.y0 + 1);
    if (b.mass >= 5.0f && b.mass <= side * side && b.mass >= 0.35f * w * h &&
        w < 2.4f * h && h < 2.4f * w)
      g->blobs[g->count++] = b;
  }
  if (g->count < 2 * GUIDE_DOTS_SIDE)
    return false;
  float typical = blob_grid_typical_mass(g);
  int kept = 0;
  for (int i = 0; i < g->count; i++)
    if (g->blobs[i].mass > 0.2f * typical && g->blobs[i].mass < 4.0f * typical)
      g->blobs[kept++] = g->blobs[i];
  g->count = kept;
  return kept >= 2 * GUIDE_DOTS_SIDE;
}

// The way back from the frame to the grid
static bool frame_to_grid(const seed_plate_t *plate, grid_map_t *to_grid) {
  const float *t = plate->to_frame;
  grid_map_t map;
  for (int i = 0; i < 8; i++)
    map.m[i] = t[i] / t[8];
  return grid_map_invert(&map, to_grid);
}

// The marks are on the grid as well as the guide dots, and place it better far
// from those. Takes the ones up to `depth` places from the nearest guide dots.
static void refine_grid(const blob_grid_t *g, seed_plate_t *plate, int depth) {
  grid_point_t from[GUIDE_DOTS_SIDE * GUIDE_DOTS_SIDE],
      to[GUIDE_DOTS_SIDE * GUIDE_DOTS_SIDE];
  grid_map_t to_grid, map;
  float x0, y0;
  int n = 0;
  if (!frame_to_grid(plate, &to_grid))
    return;
  to_frame(plate, 0, 0, &x0, &y0);
  for (int i = 0; i < g->count && n < GUIDE_DOTS_SIDE * GUIDE_DOTS_SIDE; i++) {
    float u, v;
    grid_map_apply(&to_grid, g->blobs[i].x, g->blobs[i].y, &u, &v);
    float c = roundf(u), r = roundf(v);
    if (c < 0 || r < 0 || c >= GUIDE_DOTS_SIDE || r >= GUIDE_DOTS_SIDE ||
        (c > (float)depth && r > (float)depth) || fabsf(u - c) > NEAR_NEXT ||
        fabsf(v - r) > NEAR_NEXT)
      continue;
    from[n] = (grid_point_t){c, r};
    to[n++] = (grid_point_t){g->blobs[i].x - x0, g->blobs[i].y - y0};
  }
  if (n >= 2 * GUIDE_DOTS_SIDE - 3 && grid_map_fit(from, to, n, &map)) {
    for (int c = 0; c < 3; c++) {
      float last = c < 2 ? map.m[6 + c] : 1.0f;
      plate->to_frame[c] = map.m[c] + x0 * last;
      plate->to_frame[3 + c] = map.m[3 + c] + y0 * last;
      plate->to_frame[6 + c] = last;
    }
  }
  secure_memzero(from, sizeof(from));
  secure_memzero(to, sizeof(to));
}

// Puts each dot in the place it is nearest to, and points out what could be
// taken either way.
static bool place_dots(work_t *w, seed_plate_t *plate, float faint) {
  const blob_grid_t *g = &w->grid;
  grid_map_t to_grid;
  if (!frame_to_grid(plate, &to_grid))
    return false;
  int n = GUIDE_DOTS_SIDE, marks = 0, beside[4] = {0};
  float typical = blob_grid_typical_mass(g);
  for (int i = 0; i < g->count; i++) {
    float u, v;
    grid_map_apply(&to_grid, g->blobs[i].x, g->blobs[i].y, &u, &v);
    float end = (float)n - 0.5f;
    if (!(u > -0.5f && v > -0.5f && u < end && v < end)) {
      // Next to the grid and in line with it
      if (u > -0.5f && u < end && fabsf(u - roundf(u)) < NEAR_NEXT)
        beside[v < 0 ? 0 : 1] += v > -1.4f && v < end + 0.9f;
      else if (v > -0.5f && v < end && fabsf(v - roundf(v)) < NEAR_NEXT)
        beside[u < 0 ? 2 : 3] += u > -1.4f && u < end + 0.9f;
      continue;
    }
    int c = (int)roundf(u), r = (int)roundf(v);
    float du = u - (float)c, dv = v - (float)r;
    marks += !plate->marked[r][c];
    // Two in one place: one of them may be meant for the next.
    bool doubt = plate->marked[r][c] || g->blobs[i].mass < faint * typical;
    plate->marked[r][c] = true;
    int nc = fabsf(du) > NEAR_NEXT ? c + (du > 0 ? 1 : -1) : c;
    int nr = fabsf(dv) > NEAR_NEXT ? r + (dv > 0 ? 1 : -1) : r;
    if (nc != c || nr != r) {
      doubt = true;
      if (nc >= 0 && nr >= 0 && nc < n && nr < n)
        plate->uncertain[nr][nc] = true;
    }
    plate->uncertain[r][c] |= doubt;
  }
  // A row of marks was taken for guide dots if there is more beyond it.
  for (int i = 0; i < 4; i++)
    if (beside[i] >= MAX_BESIDE)
      return false;
  return marks < BLANK_MAX_MARKS;
}

// Which ends could be up: those that have the guide dots at the top and left.
static bool find_guided_turns(seed_plate_t *plate) {
  plate->label_row = plate->label_column = 1;
  for (int turns = 0; turns < 4; turns++) {
    int top = 0, left = 0;
    plate->turns = turns;
    for (int i = -1; i < BITS; i++) {
      float c = (float)i, r = -1.0f;
      find_square(plate, &c, &r);
      top += plate->marked[(int)r][(int)c];
      c = -1.0f;
      r = (float)i;
      find_square(plate, &c, &r);
      left += plate->marked[(int)r][(int)c];
    }
    if (top >= GUIDE_DOTS_SIDE - 1 && left >= GUIDE_DOTS_SIDE - 1)
      plate->guided_turns |= (uint8_t)(1u << turns);
  }
  return plate->guided_turns != 0;
}

// Marks too faint to be found as dots are at least pointed out.
static void doubt_faint_marks(const work_t *w, seed_plate_t *plate) {
  float marked[GUIDE_DOTS_SIDE * GUIDE_DOTS_SIDE];
  int count = 0;
  for (int r = 0; r < GUIDE_DOTS_SIDE; r++)
    for (int c = 0; c < GUIDE_DOTS_SIDE; c++)
      if (plate->marked[r][c])
        marked[count++] = mark_size(&w->grid, plate, r, c);
  qsort(marked, (size_t)count, sizeof(marked[0]), compare_sizes);
  float limit = 0.5f * marked[count / 4];
  for (int r = 0; r < GUIDE_DOTS_SIDE; r++)
    for (int c = 0; c < GUIDE_DOTS_SIDE; c++)
      if (!plate->marked[r][c] && mark_size(&w->grid, plate, r, c) > limit)
        plate->uncertain[r][c] = true;
}

// An edge, unlike a dot, goes on to both sides.
static bool on_edge(const blob_grid_t *g, int x, int y, int radius) {
  static const float ways[][2] = {
      {1.0f, 0.0f}, {0.92f, 0.38f},  {0.71f, 0.71f},  {0.38f, 0.92f},
      {0.0f, 1.0f}, {-0.38f, 0.92f}, {-0.71f, 0.71f}, {-0.92f, 0.38f}};
  const uint8_t *p = &g->gray[y * g->size + x];
  float least = EDGE * (float)(255 - *p);
  for (size_t i = 0; i < sizeof(ways) / sizeof(ways[0]); i++) {
    int off = (int)lroundf(ways[i][1] * (float)radius) * g->size +
              (int)lroundf(ways[i][0] * (float)radius);
    if ((float)(255 - p[off]) > least && (float)(255 - p[-off]) > least)
      return true;
  }
  return false;
}

// Dents and holes that a blurred or dull photo leaves without an outline are
// still the places that differ most from what is around them. Takes the peaks
// of a folded frame for dots, with how much they stand out for a mass: those of
// the grid only, if one is given.
static bool find_peaks(blob_grid_t *g, int radius, const seed_plate_t *plate) {
  int n = g->size;
  grid_map_t to_grid;
  if (plate && !frame_to_grid(plate, &to_grid))
    return false;
  g->count = 0;
  for (int y = radius; y < n - radius; y++) {
    for (int x = radius; x < n - radius; x++) {
      const uint8_t *p = &g->gray[y * n + x];
      int peak = *p; // The lowest
      if (peak > 255 - MIN_PEAK || p[-1] <= peak || p[1] < peak ||
          p[-n] <= peak || p[n] < peak)
        continue;
      bool lowest = true;
      float mass = 0, sum_x = 0, sum_y = 0;
      for (int v = -radius; v <= radius && lowest; v++) {
        for (int u = -radius; u <= radius; u++) {
          int level = p[v * n + u];
          if (level < peak || (level == peak && (v < 0 || (v == 0 && u < 0)))) {
            lowest = false;
            break;
          }
          // The upper half of the peak
          float above = (float)(255 - level) - 0.5f * (float)(255 - peak);
          if (above > 0) {
            mass += above;
            sum_x += above * (float)u;
            sum_y += above * (float)v;
          }
        }
      }
      if (!lowest || on_edge(g, x, y, radius))
        continue;
      if (plate) {
        float u, v, end = (float)GUIDE_DOTS_SIDE + 0.5f;
        grid_map_apply(&to_grid, (float)x, (float)y, &u, &v);
        if (!(u > -1.5f && v > -1.5f && u < end && v < end))
          continue;
      }
      blob_t b = {.x = (float)x + sum_x / mass,
                  .y = (float)y + sum_y / mass,
                  .mass = (float)(255 - peak)};
      int at = g->count;
      if (at == MAX_PEAKS) { // In place of the least one
        at = 0;
        for (int i = 1; i < MAX_PEAKS; i++)
          if (g->blobs[i].mass < g->blobs[at].mass)
            at = i;
        if (g->blobs[at].mass >= b.mass)
          continue;
      } else {
        g->count++;
      }
      g->blobs[at] = b;
    }
  }
  return g->count >= 2 * GUIDE_DOTS_SIDE;
}

// Peaks are everywhere on a rough plate. Marks stand out as much as the guide
// dots do, the rest much less: the widest gap in between tells them apart.
// Keeps only the marks. Returns how clear the gap is, 0 if this is no plate.
static float keep_marks(blob_grid_t *g, seed_plate_t *plate) {
  float cells[GUIDE_DOTS_SIDE][GUIDE_DOTS_SIDE] = {{0}};
  float guides[2 * GUIDE_DOTS_SIDE], levels[MAX_PEAKS + 2];
  grid_map_t to_grid;
  int n = 0, count = 0, missing = 0, astray = 0, kept = 0;
  if (!frame_to_grid(plate, &to_grid))
    return 0;
  for (int i = 0; i < g->count; i++) {
    float u, v;
    grid_map_apply(&to_grid, g->blobs[i].x, g->blobs[i].y, &u, &v);
    float c = roundf(u), r = roundf(v);
    if (c >= 0 && r >= 0 && c < GUIDE_DOTS_SIDE && r < GUIDE_DOTS_SIDE &&
        hypotf(u - c, v - r) < OFF_PLACE)
      cells[(int)r][(int)c] = fmaxf(cells[(int)r][(int)c], g->blobs[i].mass);
  }
  for (int i = 0; i < GUIDE_DOTS_SIDE; i++) {
    guides[n++] = cells[0][i];
    if (i > 0)
      guides[n++] = cells[i][0];
  }
  qsort(guides, (size_t)n, sizeof(guides[0]), compare_sizes);
  float typical = guides[n / 2];
  if (typical <= 0)
    return 0;
  levels[count++] = LOW_PEAK * typical;
  levels[count++] = HIGH_PEAK * typical;
  for (int r = 1; r < GUIDE_DOTS_SIDE; r++)
    for (int c = 1; c < GUIDE_DOTS_SIDE; c++)
      if (cells[r][c] > levels[0] && cells[r][c] < levels[1])
        levels[count++] = cells[r][c];
  qsort(levels, (size_t)count, sizeof(levels[0]), compare_sizes);
  float gap = 0, limit = 0;
  for (int i = 1; i < count; i++) {
    if (levels[i] - levels[i - 1] > gap) {
      gap = levels[i] - levels[i - 1];
      limit = 0.5f * (levels[i] + levels[i - 1]);
    }
  }
  for (int i = 0; i < n; i++)
    missing += guides[i] < limit;
  for (int i = 0; i < g->count; i++) {
    float u, v;
    if (g->blobs[i].mass < limit)
      continue;
    grid_map_apply(&to_grid, g->blobs[i].x, g->blobs[i].y, &u, &v);
    astray += u > 0 && v > 0 && u < GUIDE_DOTS_SIDE - 1 &&
              v < GUIDE_DOTS_SIDE - 1 &&
              hypotf(u - roundf(u), v - roundf(v)) > OFF_PLACE;
    g->blobs[kept++] = g->blobs[i];
  }
  g->count = kept;
  if (missing > MAX_LOST || astray > MAX_LOST || gap < MIN_GAP * typical)
    return 0;
  // Those next to the limit are for the person to check.
  for (int r = 1; r < GUIDE_DOTS_SIDE; r++)
    for (int c = 1; c < GUIDE_DOTS_SIDE; c++)
      if (fabsf(cells[r][c] - limit) < UNSURE * typical)
        plate->uncertain[r][c] = true;
  return gap / typical;
}

static bool same_grid(const seed_plate_t *a, const seed_plate_t *b) {
  float x0, y0, x1, y1, step_x, step_y;
  for (int k = 0; k < 4; k++) { // At the corners
    float c = k % 2 ? GUIDE_DOTS_SIDE - 1 : 0,
          r = k / 2 * (GUIDE_DOTS_SIDE - 1);
    to_frame(a, c, r, &x0, &y0);
    to_frame(b, c, r, &x1, &y1);
    to_frame(b, c + 1, r, &step_x, &step_y);
    if (hypotf(x0 - x1, y0 - y1) > SAME * hypotf(step_x - x1, step_y - y1))
      return false;
  }
  return true;
}

// Where two readings of the same grid differ, neither is sure.
static void compare_readings(seed_plate_t *a, seed_plate_t *b) {
  if (!same_grid(a, b))
    return;
  for (int r = 1; r < GUIDE_DOTS_SIDE; r++)
    for (int c = 1; c < GUIDE_DOTS_SIDE; c++)
      if (a->marked[r][c] != b->marked[r][c])
        a->uncertain[r][c] = b->uncertain[r][c] = true;
}

// Starts from where the plate was `placed`, or finds it if that is NULL.
static bool find_guided_grid(work_t *w, seed_plate_t *plate,
                             const seed_plate_t *placed) {
  secure_memzero(plate, sizeof(*plate));
  plate->blank = true;
  plate->height = plate->width = GUIDE_DOTS_SIDE;
  if (placed)
    memcpy(plate->to_frame, placed->to_frame, sizeof(plate->to_frame));
  else if (!guide_dots_find(&w->grid, plate->to_frame))
    return false;
  for (int depth = 1; depth < GUIDE_DOTS_SIDE; depth++)
    refine_grid(&w->grid, plate, depth);
  return true;
}

// From dots with an outline
static bool find_outlined(work_t *w, seed_plate_t *plate) {
  return find_round_dots(&w->grid) && find_guided_grid(w, plate, NULL) &&
         place_dots(w, plate, FAINT) && find_guided_turns(plate);
}

// --- Looks: what is at each place, compared with the guide dots

static void to_unit(float *look) {
  float mean = 0, sum = 0;
  for (int i = 0; i < LOOK * LOOK; i++)
    mean += look[i] / (LOOK * LOOK);
  for (int i = 0; i < LOOK * LOOK; i++) {
    look[i] -= mean;
    sum += look[i] * look[i];
  }
  float scale = sum > 0 ? 1.0f / sqrtf(sum) : 0;
  for (int i = 0; i < LOOK * LOOK; i++)
    look[i] *= scale;
}

// Samples what is around a place. What shines, as scratches do, is cut down to
// the level of the plate. Returns false if it is out of the frame.
static bool take_block(looks_t *k, const uint8_t *gray, int size,
                       const seed_plate_t *plate, int column, int row) {
  float *to = (float *)k->block;
  for (int y = 0; y < LOOK_BLOCK; y++) {
    for (int x = 0; x < LOOK_BLOCK; x++) {
      float px, py;
      to_frame(plate, (float)column + (float)(x - LOOK_BLOCK / 2) * LOOK_STEP,
               (float)row + (float)(y - LOOK_BLOCK / 2) * LOOK_STEP, &px, &py);
      if (!(px >= 0 && py >= 0 && px < (float)(size - 1) &&
            py < (float)(size - 1)))
        return false;
      int ix = (int)px, iy = (int)py;
      float u = px - (float)ix, v = py - (float)iy;
      const uint8_t *p = &gray[iy * size + ix];
      *to++ = ((float)p[0] * (1 - u) + (float)p[1] * u) * (1 - v) +
              ((float)p[size] * (1 - u) + (float)p[size + 1] * u) * v;
    }
  }
  const int n = LOOK_BLOCK * LOOK_BLOCK;
  memcpy(k->sorted, k->block, sizeof(k->sorted));
  qsort(k->sorted, (size_t)n, sizeof(float), compare_sizes);
  float middle = k->sorted[n / 2];
  float limit = middle + 0.15f * (middle - k->sorted[n / 50]);
  for (int i = 0; i < n; i++)
    ((float *)k->block)[i] = fminf(((float *)k->block)[i], limit);
  return true;
}

// How much the block is like one of the looks, up to 1, and where in it.
static float best_look(const looks_t *k, uint32_t looks, int *at_x, int *at_y,
                       float *contrast) {
  float best = -1;
  for (int sy = 0; sy <= 2 * LOOK_SHIFT; sy++) {
    for (int sx = 0; sx <= 2 * LOOK_SHIFT; sx++) {
      float sum = 0, squares = 0, with[LOOKS] = {0};
      for (int y = 0; y < LOOK; y++) {
        const float *line = &k->block[sy + y][sx];
        for (int x = 0; x < LOOK; x++) {
          sum += line[x];
          squares += line[x] * line[x];
        }
        for (int i = 0; i < LOOKS; i++) {
          if (!(looks >> i & 1))
            continue;
          const float *look = k->looks[i][y];
          for (int x = 0; x < LOOK; x++)
            with[i] += line[x] * look[x];
        }
      }
      float spread = squares - sum * sum / (LOOK * LOOK);
      spread = sqrtf(fmaxf(spread, 0.001f));
      for (int i = 0; i < LOOKS; i++) {
        // Noise looks like anything: a little contrast is needed.
        float like = with[i] / (spread + LOOK * NOISE);
        if (looks >> i & 1 && like > best) {
          best = like;
          *at_x = sx;
          *at_y = sy;
          *contrast = spread / LOOK;
        }
      }
    }
  }
  return best;
}

// Compares every place with round dark dots, and with what the guide dots in
// the four parts of the two lines look like. Sets the marks of a plate whose
// grid was found. Returns how clearly they differ from the rest, 0 if they are
// no marks. If `forced`, sets them anyway, with more of them uncertain, and the
// guide dots that are not there too.
static float judge_looks(looks_t *k, const uint8_t *gray, int size,
                         seed_plate_t *plate, bool forced) {
  const int n = GUIDE_DOTS_SIDE;
  memset(k, 0, sizeof(*k));
  for (int y = 0; y < LOOK; y++) {
    for (int x = 0; x < LOOK; x++) {
      float d =
          LOOK_STEP * hypotf((float)(x - LOOK / 2), (float)(y - LOOK / 2));
      k->looks[0][y][x] = fminf(fmaxf((d - 0.24f) / 0.12f, -1.0f), 0.0f);
      k->looks[LOOKS - 1][y][x] =
          fminf(fmaxf((d - 0.28f) / 0.12f, -1.0f), 0.0f);
    }
  }
  to_unit((float *)k->looks[0]);
  to_unit((float *)k->looks[LOOKS - 1]);
  const uint32_t round = 1u | 1u << (LOOKS - 1), all = (1u << LOOKS) - 1;
  int x = 0, y = 0;
  for (int i = 0; i < 2 * n - 1; i++) {
    int c = i < n ? i : 0, r = i < n ? 0 : i - n + 1;
    float contrast;
    if (!take_block(k, gray, size, plate, c, r)) {
      if (forced)
        continue;
      return 0;
    }
    float like = best_look(k, round, &x, &y, &contrast);
    float *sum = (float *)k->sums[1 + (r ? 2 + (r > n / 2) : c > n / 2)];
    float *look = k->sorted; // As long as it is not in use
    for (int j = 0; j < LOOK * LOOK; j++)
      look[j] = k->block[y + j / LOOK][x + j % LOOK];
    to_unit(look);
    for (int j = 0; j < LOOK * LOOK; j++)
      sum[j] += fmaxf(like, 0) * look[j];
  }
  for (int i = 1; i < LOOKS - 1; i++) {
    memcpy(k->looks[i], k->sums[i], sizeof(k->looks[i]));
    to_unit((float *)k->looks[i]);
  }
  for (int r = 0; r < LOOK_CELLS; r++)
    for (int c = 0; c < LOOK_CELLS; c++)
      if (take_block(k, gray, size, plate, c - 1, r - 1)) {
        k->like[r][c] = best_look(k, all, &x, &y, &k->contrast[r][c]);
        k->off[r][c][0] = (int8_t)(x - LOOK_SHIFT);
        k->off[r][c][1] = (int8_t)(y - LOOK_SHIFT);
      }

  // A mark is also about as strong as those near it.
  float *weak = k->sorted;
  for (int r = 0; r < LOOK_CELLS; r++) {
    for (int c = 0; c < LOOK_CELLS; c++) {
      float sum = 0, weights = 0;
      for (int i = 1; i <= n; i++) {
        for (int j = 1; j <= n; j++) {
          if ((i == r && j == c) ||
              (i > 1 && j > 1 && k->like[i][j] < SURELY_LIKE))
            continue;
          float weight =
              1.0f / (float)(1 + (i - r) * (i - r) + (j - c) * (j - c));
          sum += weight * weight * k->contrast[i][j];
          weights += weight * weight;
        }
      }
      weak[r * LOOK_CELLS + c] =
          fminf(1.0f, k->contrast[r][c] * weights / (0.6f * sum + 0.001f));
    }
  }
  for (int i = 0; i < LOOK_CELLS * LOOK_CELLS; i++)
    ((float *)k->like)[i] = fmaxf(((float *)k->like)[i] * weak[i], 0);

  int count = 0, missing = 0, beside[4] = {0}, marks = 0;
  float *levels = k->sorted;
  levels[count++] = LEAST_LIKE;
  levels[count++] = SURELY_LIKE;
  for (int r = 2; r <= n; r++)
    for (int c = 2; c <= n; c++)
      if (k->like[r][c] > LEAST_LIKE && k->like[r][c] < SURELY_LIKE)
        levels[count++] = k->like[r][c];
  qsort(levels, (size_t)count, sizeof(float), compare_sizes);
  float gap = 0, limit = 0;
  for (int i = 1; i < count; i++) {
    if (levels[i] - levels[i - 1] > gap) {
      gap = levels[i] - levels[i - 1];
      limit = 0.5f * (levels[i] + levels[i - 1]);
    }
  }
  // Rows of marks beyond the grid: the edge of a plate is less like dots.
  for (int i = 1; i <= n; i++) {
    missing += (k->like[1][i] < limit) + (i > 1 && k->like[i][1] < limit);
    beside[0] += k->like[0][i] > SURELY_LIKE;
    beside[1] += k->like[n + 1][i] > SURELY_LIKE;
    beside[2] += k->like[i][0] > SURELY_LIKE;
    beside[3] += k->like[i][n + 1] > SURELY_LIKE;
  }
  bool sure = missing <= MAX_LOST && gap >= MIN_LOOK_GAP;
  for (int i = 0; i < 4; i++)
    sure = sure && beside[i] < MAX_BESIDE;
  if (!sure && !forced)
    return 0;
  float unsure = sure ? UNSURE_LIKE : 0.15f;
  if (!sure)
    limit = 0.4f;
  for (int r = 0; r < n; r++) {
    for (int c = 0; c < n; c++) {
      float like = k->like[r + 1][c + 1];
      bool guide = r == 0 || c == 0;
      plate->marked[r][c] = like > limit || guide;
      plate->uncertain[r][c] =
          guide ? forced && like < limit : fabsf(like - limit) < unsure;
      marks += plate->marked[r][c];
    }
  }
  return marks < BLANK_MAX_MARKS && find_guided_turns(plate) ? gap : 0;
}

// Moves a grid placed by hand onto the dots that were judged to be there.
static bool settle_grid(const looks_t *k, seed_plate_t *plate) {
  const int n = GUIDE_DOTS_SIDE;
  grid_point_t from[GUIDE_DOTS_SIDE * GUIDE_DOTS_SIDE],
      to[GUIDE_DOTS_SIDE * GUIDE_DOTS_SIDE];
  grid_map_t map;
  float x0, y0;
  int count = 0;
  to_frame(plate, 0, 0, &x0, &y0);
  for (int r = 0; r < n; r++) {
    for (int c = 0; c < n; c++) {
      if (k->like[r + 1][c + 1] < SURELY_LIKE)
        continue;
      const int8_t *off = k->off[r + 1][c + 1];
      float x, y;
      to_frame(plate, (float)c + LOOK_STEP * (float)off[0],
               (float)r + LOOK_STEP * (float)off[1], &x, &y);
      from[count] = (grid_point_t){(float)c, (float)r};
      to[count++] = (grid_point_t){x - x0, y - y0};
    }
  }
  bool ok = count >= 2 * n - 3 && grid_map_fit(from, to, count, &map);
  for (int c = 0; ok && c < 3; c++) {
    float last = c < 2 ? map.m[6 + c] : 1.0f;
    plate->to_frame[c] = map.m[c] + x0 * last;
    plate->to_frame[3 + c] = map.m[3 + c] + y0 * last;
    plate->to_frame[6 + c] = last;
  }
  secure_memzero(from, sizeof(from));
  secure_memzero(to, sizeof(to));
  return ok;
}

static int count_doubts(const seed_plate_t *plate) {
  int n = 0;
  for (int r = 0; r < plate->height; r++)
    for (int c = 0; c < plate->width; c++)
      n += plate->uncertain[r][c];
  return n;
}

static bool detect_blank(const uint8_t *gray, int size,
                         const seed_plate_t *placed, seed_plate_t *plate) {
  work_t *w = PLATE_MALLOC(sizeof(*w));
  if (!w)
    return false;
  // Holes are dark, unless there is light behind them. Dents are dark on one
  // side and shine on the other. What leaves the least in doubt is right.
  static const struct {
    float ratio;
    bool bright, fold;
  } levels[] = {{0.7f, false, false},  {0.82f, false, false},
                {0.55f, false, false}, {1.3f, true, false},
                {0.75f, false, true},  {0.6f, false, true}};
  int fewest = -1;
  seed_plate_t found = {0};
  if (blob_grid_init(&w->grid, size)) {
    for (size_t i = 0;
         i < sizeof(levels) / sizeof(levels[0]) && fewest != 0 && !placed;
         i++) {
      memcpy(w->grid.gray, gray, (size_t)size * (size_t)size);
      if (levels[i].fold)
        blob_grid_fold(&w->grid, gray, size / 66, false);
      blob_grid_threshold(&w->grid, levels[i].ratio, levels[i].bright);
      bool here = false;
      for (int k = 0; k < 3 && !here; k++) {
        blob_grid_erode(&w->grid);
        here = find_outlined(w, &found);
      }
      if (!here)
        continue;
      memcpy(w->grid.gray, gray, (size_t)size * (size_t)size);
      doubt_faint_marks(w, &found);
      int doubts = count_doubts(&found);
      if (fewest < 0 || doubts < fewest) {
        fewest = doubts;
        *plate = found;
      }
    }
    // One pixel out of this many of a side for the size of a dot
    static const int PARTS[] = {45, 66, 100, 140};
    seed_plate_t judged = {0}; // The last grid whose looks were judged
    float clearest = 0;
    if (fewest >= 0) {
      judged = *plate;
      clearest = 3.0f * judge_looks(&w->looks, gray, size, &judged, false);
      if (clearest > 0) {
        compare_readings(&judged, plate);
        fewest = count_doubts(&judged);
        *plate = judged;
      }
    }
    for (size_t i = 0; i < 2 * sizeof(PARTS) / sizeof(PARTS[0]) && fewest != 0;
         i++) {
      int radius = size / PARTS[i / 2];
      if (radius < 1)
        break;
      blob_grid_fold(&w->grid, gray, radius, i % 2 == 0);
      if (!find_peaks(&w->grid, radius, placed) ||
          !find_guided_grid(w, &found, placed))
        continue;
      for (int way = 0; way < 2; way++) {
        float gap = 0;
        if (way == 0) {
          if (judged.blank && same_grid(&judged, &found))
            continue;
          judged = found;
          gap = judge_looks(&w->looks, gray, size, &judged, false);
        } else if (find_peaks(&w->grid, radius, &found)) {
          gap = keep_marks(&w->grid, &found);
          if (gap > 0 &&
              !(place_dots(w, &found, FAINT_PEAK) && find_guided_turns(&found)))
            gap = 0;
        }
        seed_plate_t *here = way ? &found : &judged;
        if (gap <= 0)
          continue;
        // Scratches can stand out like marks, but do not look like them.
        if (way == 0)
          gap *= 3.0f;
        if (clearest > 0 && fminf(gap, clearest) > 0.4f * fmaxf(gap, clearest))
          compare_readings(here, plate);
        if (gap > clearest) {
          clearest = gap;
          fewest = count_doubts(here);
          *plate = *here;
        }
      }
    }
    if (fewest < 0 && placed) {
      *plate = *placed;
      judge_looks(&w->looks, gray, size, plate, true);
      for (int i = 0; i < 2 && settle_grid(&w->looks, plate); i++)
        judge_looks(&w->looks, gray, size, plate, true);
      fewest = count_doubts(plate);
    }
    if (fewest < 0) // Not readable, but this may be where it is
      memcpy(plate->to_frame, judged.to_frame, sizeof(plate->to_frame));
    plate->blank = judged.blank || fewest >= 0;
    secure_memzero(&judged, sizeof(judged));
    blob_grid_free(&w->grid);
  }
  secure_memzero(&found, sizeof(found));
  secure_memzero(w, sizeof(*w));
  free(w);
  return fewest >= 0;
}

// The corner of the guide dots is at 0, 0.
static void set_guided(seed_plate_t *plate) {
  plate->blank = true;
  plate->height = plate->width = GUIDE_DOTS_SIDE;
  plate->guided_turns = 1;
  for (int i = 0; i < GUIDE_DOTS_SIDE; i++)
    plate->marked[0][i] = plate->marked[i][0] = true;
}

static void select_upright(seed_plate_t *plate) {
  float steepest = -INFINITY;
  for (int turns = 0; turns < 4; turns++) {
    if (!can_turn(plate, turns))
      continue;
    float x0, y0, x1, y1;
    plate->turns = turns;
    seed_plate_position(plate, 0, 0, &x0, &y0);
    seed_plate_position(plate, 0, BITS - 1, &x1, &y1);
    float down = (y1 - y0) / hypotf(x1 - x0, y1 - y0);
    if (down > steepest) {
      steepest = down;
      plate->first_turns = turns;
    }
  }
  seed_plate_read(plate, 0);
}

bool seed_plate_detect(const uint8_t *gray, int size, seed_plate_t *plate) {
  if (!gray || !plate || size < 1)
    return false;
  secure_memzero(plate, sizeof(*plate));
  if (!detect(gray, size, 1, plate) && !detect(gray, size, 2, plate))
    return false;
  select_upright(plate);
  return true;
}

bool seed_plate_detect_blank(const uint8_t *gray, int size,
                             seed_plate_t *plate) {
  if (!gray || !plate || size < 1)
    return false;
  secure_memzero(plate, sizeof(*plate));
  bool found = detect_blank(gray, size, NULL, plate);
  if (!found) {
    if (!plate->blank)
      return false;
    float guess[9];
    memcpy(guess, plate->to_frame, sizeof(guess));
    secure_memzero(plate, sizeof(*plate));
    set_guided(plate);
    memcpy(plate->to_frame, guess, sizeof(guess));
  }
  select_upright(plate);
  return found;
}

bool seed_plate_read_blank_at(const uint8_t *gray, int size,
                              const float corners[4][2], seed_plate_t *plate) {
  if (!gray || !corners || !plate || size < 1)
    return false;
  const float end = GUIDE_DOTS_SIDE - 1;
  // The diagonals meet in the middle, seen from any side.
  const float *a = corners[0], *b = corners[1], *c = corners[2],
              *d = corners[3];
  float ux = c[0] - a[0], uy = c[1] - a[1], vx = d[0] - b[0], vy = d[1] - b[1];
  float cross = ux * vy - uy * vx;
  if (fabsf(cross) < 1.0f)
    return false;
  float t = ((b[0] - a[0]) * vy - (b[1] - a[1]) * vx) / cross;
  const grid_point_t from[5] = {
      {0, 0}, {end, 0}, {end, end}, {0, end}, {end / 2, end / 2}};
  grid_point_t to[5] = {{0, 0},
                        {b[0] - a[0], b[1] - a[1]},
                        {c[0] - a[0], c[1] - a[1]},
                        {d[0] - a[0], d[1] - a[1]},
                        {t * ux, t * uy}};
  grid_map_t map;
  if (!(t > 0.1f && t < 0.9f) || !grid_map_fit(from, to, 5, &map))
    return false;
  seed_plate_t placed = {0};
  set_guided(&placed);
  for (int i = 0; i < 3; i++) {
    float last = i < 2 ? map.m[6 + i] : 1.0f;
    placed.to_frame[i] = map.m[i] + a[0] * last;
    placed.to_frame[3 + i] = map.m[3 + i] + a[1] * last;
    placed.to_frame[6 + i] = last;
  }
  secure_memzero(plate, sizeof(*plate));
  bool ok = detect_blank(gray, size, &placed, plate);
  if (ok)
    seed_plate_read(plate, 0);
  else
    secure_memzero(plate, sizeof(*plate));
  return ok;
}

// Selects reading number `wanted`, or counts them all if it is negative.
static int select_reading(seed_plate_t *plate, int wanted) {
  static const int order[] = {0, 2, 1, 3};
  int count = 0;
  // From the back, rows are columns: the guide dots look the same.
  for (int i = 0; i < 8 && plate->blank; i++) {
    int turns = (plate->first_turns + order[i % 4]) % 4;
    if (!can_turn(plate, turns) || count++ != wanted)
      continue;
    plate->turns = turns;
    plate->mirrored = i >= 4;
    plate->reversed = false;
    plate->label_row = plate->label_column = 1;
    plate->rows = BITS;
    return count;
  }
  if (plate->blank)
    return count;
  for (int reversed = 0; reversed < 2; reversed++) {
    for (int i = 0; i < 4; i++) {
      int turns = (plate->first_turns + order[i]) % 4;
      if (!can_turn(plate, turns))
        continue;
      int height = turns % 2 ? plate->width : plate->height;
      int width = turns % 2 ? plate->height : plate->width;
      int extra = height % BITS; // A spare row, or one of labels
      // With labels beside the rows, the extra one has those of the columns.
      for (int labels = extra && width > BITS ? 1 : 0; labels <= extra;
           labels++) {
        if (count++ != wanted)
          continue;
        plate->turns = turns;
        plate->reversed = reversed;
        plate->label_row = labels;
        plate->label_column = width - BITS;
        plate->rows = height - labels;
        return count;
      }
    }
  }
  return count;
}

int seed_plate_readings(const seed_plate_t *plate) {
  seed_plate_t copy = {.height = plate->height,
                       .width = plate->width,
                       .blank = plate->blank,
                       .guided_turns = plate->guided_turns};
  return select_reading(&copy, -1);
}

void seed_plate_read(seed_plate_t *plate, int reading) {
  select_reading(plate, reading);
}

static uint16_t to_bits(const seed_plate_t *plate,
                        const bool squares[MAX_ROWS][COLUMNS], int row) {
  uint16_t bits = 0;
  for (int i = 0; i < BITS; i++) {
    float c = (float)i, r = (float)row;
    find_square(plate, &c, &r);
    if (squares[(int)r][(int)c])
      bits |= (uint16_t)(1u << (plate->reversed ? i : BITS - 1 - i));
  }
  return bits;
}

uint16_t seed_plate_number(const seed_plate_t *plate, int row) {
  return to_bits(plate, plate->marked, row);
}

uint16_t seed_plate_doubt(const seed_plate_t *plate, int row) {
  return to_bits(plate, plate->uncertain, row);
}

void seed_plate_position(const seed_plate_t *plate, float column, float row,
                         float *x, float *y) {
  find_square(plate, &column, &row);
  to_frame(plate, column, row, x, y);
}

bool seed_plate_guide_missing(const seed_plate_t *plate, int column, int row) {
  float c = (float)column, r = (float)row;
  find_square(plate, &c, &r);
  return plate->uncertain[(int)r][(int)c];
}
