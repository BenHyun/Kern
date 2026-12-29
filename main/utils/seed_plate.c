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

typedef struct {
  blob_grid_t grid;
  uint8_t cells[CELLS][CELLS];
  float size[MAX_ROWS][COLUMNS];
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
static bool place_dots(work_t *w, seed_plate_t *plate) {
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
    bool doubt = plate->marked[r][c] || g->blobs[i].mass < FAINT * typical;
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

static bool find_blank(work_t *w, seed_plate_t *plate) {
  if (!find_round_dots(&w->grid))
    return false;
  secure_memzero(plate, sizeof(*plate));
  plate->blank = true;
  plate->height = plate->width = GUIDE_DOTS_SIDE;
  if (!guide_dots_find(&w->grid, plate->to_frame))
    return false;
  for (int depth = 1; depth < GUIDE_DOTS_SIDE; depth++)
    refine_grid(&w->grid, plate, depth);
  return place_dots(w, plate) && find_guided_turns(plate);
}

static int count_doubts(const seed_plate_t *plate) {
  int n = 0;
  for (int r = 0; r < plate->height; r++)
    for (int c = 0; c < plate->width; c++)
      n += plate->uncertain[r][c];
  return n;
}

static bool detect_blank(const uint8_t *gray, int size, seed_plate_t *plate) {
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
    for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]) && fewest != 0;
         i++) {
      memcpy(w->grid.gray, gray, (size_t)size * (size_t)size);
      if (levels[i].fold)
        blob_grid_fold(&w->grid, gray, size / 66);
      blob_grid_threshold(&w->grid, levels[i].ratio, levels[i].bright);
      bool here = false;
      for (int k = 0; k < 3 && !here; k++) {
        blob_grid_erode(&w->grid);
        here = find_blank(w, &found);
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
    blob_grid_free(&w->grid);
  }
  secure_memzero(&found, sizeof(found));
  secure_memzero(w, sizeof(*w));
  free(w);
  return fewest >= 0;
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
  bool found = detect_blank(gray, size, plate);
  if (found)
    select_upright(plate);
  else
    secure_memzero(plate, sizeof(*plate));
  return found;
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
