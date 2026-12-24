#include "dot_qr.h"
#include "../utils/secure_mem.h"
#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#define DOT_MALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define DOT_MALLOC(n) malloc(n)
#endif

#define MIN_SIZE 64
#define TILES 24           // Tiles a side the paper's brightness is measured in
#define INK_RATIO 0.68f    // A dot is darker than this share of the paper
#define MIN_DOT_PIXELS 5   // After the outline has been eroded away
#define MIN_DOT_FILL 0.45f // Share of its bounding box: letters fall short
#define MAX_DOTS 900
#define MIN_DOTS 90 // Three finder patterns alone have 99 dots
#define MAX_EROSIONS 4
#define QUEUE_PIXELS 4096
#define SEEDS 90
#define MAX_RESIDUAL 0.36f // Of a module, off the grid
#define SCALE 16.0f        // Modules per unit in the fit, to condition it

// Modules around the seed. A code has at most 29 a side.
#define REACH 34
#define CELLS (2 * REACH + 1)
#define FINDER 7
#define MAX_FINDER_ERRORS 5
#define MAX_TOTAL_ERRORS 9

typedef struct {
  float x, y;
  float mass;
  int x0, y0, x1, y1;
} dot_t;

// Frame position, relative to the seed, to grid position:
// ((a x + b y + c) / (g x + h y + 1), (d x + e y + f) / (g x + h y + 1))
typedef struct {
  float m[8];
} map_t;

struct dot_qr {
  int size;
  int erosions; // For the next frame
  uint8_t *gray;
  uint8_t *ink;
  uint32_t queue[QUEUE_PIXELS];
  dot_t dots[MAX_DOTS];
  int count;
  float mass; // Of a typical dot
  float pitch;
  uint8_t cells[CELLS][CELLS];
  uint8_t finder_errors[CELLS][CELLS];
};

// --- Dots ----------------------------------------------------------------

static void find_ink(dot_qr_t *d) {
  int n = d->size;
  float mean[TILES][TILES], paper[TILES + 1][TILES + 1];
  for (int ty = 0; ty < TILES; ty++) {
    for (int tx = 0; tx < TILES; tx++) {
      int x0 = tx * n / TILES, x1 = (tx + 1) * n / TILES;
      int y0 = ty * n / TILES, y1 = (ty + 1) * n / TILES;
      uint32_t sum = 0;
      for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
          sum += d->gray[y * n + x];
      mean[ty][tx] = (float)sum / (float)((x1 - x0) * (y1 - y0));
    }
  }
  // At each tile corner, the mean of the tiles within two of it: wide enough
  // to take in several dots and the paper between them.
  for (int ty = 0; ty <= TILES; ty++) {
    for (int tx = 0; tx <= TILES; tx++) {
      float sum = 0.0f;
      int tiles = 0;
      for (int v = ty - 2; v < ty + 2; v++) {
        for (int u = tx - 2; u < tx + 2; u++) {
          if (v < 0 || u < 0 || v >= TILES || u >= TILES)
            continue;
          sum += mean[v][u];
          tiles++;
        }
      }
      paper[ty][tx] = sum / (float)tiles;
    }
  }
  float per_pixel = (float)TILES / (float)n;
  for (int y = 0; y < n; y++) {
    float v = (float)y * per_pixel;
    int ty = (int)v;
    v -= (float)ty;
    for (int x = 0; x < n; x++) {
      float u = (float)x * per_pixel;
      int tx = (int)u;
      u -= (float)tx;
      float top = paper[ty][tx] * (1 - u) + paper[ty][tx + 1] * u;
      float bottom = paper[ty + 1][tx] * (1 - u) + paper[ty + 1][tx + 1] * u;
      d->ink[y * n + x] =
          (float)d->gray[y * n + x] < INK_RATIO * (top * (1 - v) + bottom * v);
    }
  }
}

// Takes a pixel off every outline, which cuts dots loose from printed grid
// lines and from each other. In place: bit 1 is the ink, bit 2 what is kept.
static void erode(dot_qr_t *d) {
  int n = d->size;
  uint8_t *p = d->ink;
  for (int i = 0; i < n * n; i++)
    p[i] = p[i] != 0; // Collecting dots marks their pixels
  for (int y = 1; y < n - 1; y++)
    for (int x = 1; x < n - 1; x++) {
      int i = y * n + x;
      if (p[i] & p[i - 1] & p[i + 1] & p[i - n] & p[i + n] & 1)
        p[i] |= 2;
    }
  for (int i = 0; i < n * n; i++)
    p[i] >>= 1;
}

// Collects one connected piece of ink, and marks its pixels 2.
static dot_t collect(dot_qr_t *d, int start) {
  int n = d->size;
  uint32_t head = 0, tail = 0;
  float sum_x = 0, sum_y = 0;
  dot_t dot = {.x0 = n, .y0 = n};
  d->ink[start] = 2;
  d->queue[tail++] = (uint32_t)start;
  while (head < tail) {
    int i = (int)d->queue[head++];
    int x = i % n, y = i / n;
    sum_x += (float)x;
    sum_y += (float)y;
    dot.mass += 1.0f;
    dot.x0 = x < dot.x0 ? x : dot.x0;
    dot.x1 = x > dot.x1 ? x : dot.x1;
    dot.y0 = y < dot.y0 ? y : dot.y0;
    dot.y1 = y > dot.y1 ? y : dot.y1;
    // The outermost pixels were eroded, so the neighbours are in the frame.
    const int next[4] = {i - 1, i + 1, i - n, i + n};
    for (int k = 0; k < 4; k++) {
      // A piece larger than the queue is no dot: splitting it does no harm.
      if (d->ink[next[k]] == 1 && tail < QUEUE_PIXELS) {
        d->ink[next[k]] = 2;
        d->queue[tail++] = (uint32_t)next[k];
      }
    }
  }
  dot.x = sum_x / dot.mass;
  dot.y = sum_y / dot.mass;
  return dot;
}

static bool find_dots(dot_qr_t *d) {
  d->count = 0;
  int pixels = d->size * d->size;
  float largest = (float)pixels / (21.0f * 21.0f);
  for (int i = 0; i < pixels && d->count < MAX_DOTS; i++) {
    if (d->ink[i] != 1)
      continue;
    dot_t dot = collect(d, i);
    float w = (float)(dot.x1 - dot.x0 + 1), h = (float)(dot.y1 - dot.y0 + 1);
    if (dot.mass >= MIN_DOT_PIXELS && dot.mass <= largest &&
        dot.mass >= MIN_DOT_FILL * w * h && w <= 2.6f * h && h <= 2.6f * w)
      d->dots[d->count++] = dot;
  }
  if (d->count < MIN_DOTS)
    return false;

  // The typical mass is the one half of all the ink is below, so that specks,
  // however many, do not count.
  float total = 0, below = 0;
  for (int i = 0; i < d->count; i++)
    total += d->dots[i].mass;
  float mass = 0;
  while (below * 2 < total) {
    float next = INFINITY, sum = 0;
    for (int i = 0; i < d->count; i++) {
      float m = d->dots[i].mass;
      if (m > mass && m < next) {
        next = m;
        sum = m;
      } else if (m == next) {
        sum += m;
      }
    }
    if (next == INFINITY)
      break;
    mass = next;
    below += sum;
  }
  d->mass = mass;

  int kept = 0;
  for (int i = 0; i < d->count; i++)
    if (d->dots[i].mass > 0.25f * mass && d->dots[i].mass < 3.5f * mass)
      d->dots[kept++] = d->dots[i];
  d->count = kept;
  return kept >= MIN_DOTS;
}

// --- Grid ----------------------------------------------------------------

static void to_grid(const map_t *map, float x, float y, float *u, float *v) {
  const float *m = map->m;
  float w = m[6] * x + m[7] * y + 1.0f;
  if (w < 0.05f) { // On or past the horizon: nowhere on the grid
    *u = *v = 1e6f;
    return;
  }
  *u = (m[0] * x + m[1] * y + m[2]) / w;
  *v = (m[3] * x + m[4] * y + m[5]) / w;
}

// Gaussian elimination with pivoting on n equations. The last column is the
// right-hand side, replaced with the solution.
static bool solve(float a[8][9], int n) {
  for (int c = 0; c < n; c++) {
    int pivot = c;
    for (int r = c + 1; r < n; r++)
      if (fabsf(a[r][c]) > fabsf(a[pivot][c]))
        pivot = r;
    if (fabsf(a[pivot][c]) < 1e-6f)
      return false;
    for (int k = c; pivot != c && k <= n; k++) {
      float t = a[c][k];
      a[c][k] = a[pivot][k];
      a[pivot][k] = t;
    }
    for (int r = 0; r < n; r++) {
      if (r == c)
        continue;
      float f = a[r][c] / a[c][c];
      for (int k = c; k <= n; k++)
        a[r][k] -= f * a[c][k];
    }
  }
  for (int r = 0; r < n; r++)
    a[r][n] /= a[r][r];
  return true;
}

// Fits the map to the dots within `radius` modules of the seed that lie on the
// grid it gives now. Returns how many do, or 0 if too few of them do.
static int refit(const dot_qr_t *d, const dot_t *seed, float radius,
                 bool perspective, map_t *map) {
  float a[8][9] = {{0}};
  int n = perspective ? 8 : 6;
  int near = 0, on = 0;
  for (int i = 0; i < d->count; i++) {
    float x = d->dots[i].x - seed->x, y = d->dots[i].y - seed->y, u, v;
    to_grid(map, x, y, &u, &v);
    if (fabsf(u) > radius || fabsf(v) > radius)
      continue;
    near++;
    float gu = roundf(u), gv = roundf(v);
    if (fabsf(u - gu) > MAX_RESIDUAL || fabsf(v - gv) > MAX_RESIDUAL)
      continue;
    on++;
    float px = x / (d->pitch * SCALE), py = y / (d->pitch * SCALE);
    gu /= SCALE;
    gv /= SCALE;
    const float rows[2][9] = {{px, py, 1, 0, 0, 0, -px * gu, -py * gu, gu},
                              {0, 0, 0, px, py, 1, -px * gv, -py * gv, gv}};
    for (int k = 0; k < 2; k++) {
      const float *row = rows[k];
      for (int r = 0; r < n; r++) {
        if (row[r] == 0)
          continue;
        for (int c = 0; c < n; c++)
          a[r][c] += row[r] * row[c];
        a[r][n] += row[r] * row[8];
      }
    }
  }
  if (on < 4 || on * 10 < near * 6 || !solve(a, n))
    return 0;
  map_t fit = {{0}};
  float per_pixel = 1.0f / d->pitch;
  for (int k = 0; k < 2; k++) {
    fit.m[3 * k] = a[3 * k][n] * per_pixel;
    fit.m[3 * k + 1] = a[3 * k + 1][n] * per_pixel;
    fit.m[3 * k + 2] = a[3 * k + 2][n] * SCALE;
  }
  if (perspective) {
    fit.m[6] = a[6][n] * per_pixel / SCALE;
    fit.m[7] = a[7][n] * per_pixel / SCALE;
  }
  *map = fit;
  return on;
}

// Grows a grid outwards from one dot.
static bool grow(dot_qr_t *d, const dot_t *seed, map_t *map) {
  // The nearest dot gives the first axis, and the one nearest to a right angle
  // from it the second.
  float best = INFINITY, ux = 0, uy = 0;
  for (int i = 0; i < d->count; i++) {
    float x = d->dots[i].x - seed->x, y = d->dots[i].y - seed->y;
    float dist = x * x + y * y;
    if (dist > 0 && dist < best) {
      best = dist;
      ux = x;
      uy = y;
    }
  }
  if (best == INFINITY || best < 9.0f)
    return false;
  d->pitch = sqrtf(best);
  float vx = -uy, vy = ux;
  float off = 0.3f * best;
  for (int i = 0; i < d->count; i++) {
    float x = d->dots[i].x - seed->x, y = d->dots[i].y - seed->y;
    float ex = x + uy, ey = y - ux;
    float dist = ex * ex + ey * ey;
    if (dist < off) {
      off = dist;
      vx = x;
      vy = y;
    }
  }
  float det = ux * vy - uy * vx;
  if (det < 0.3f * best)
    return false;
  *map = (map_t){{vy / det, -vx / det, 0, -uy / det, ux / det, 0, 0, 0}};

  static const float radii[] = {1.6f,  2.6f,  3.6f,  5.0f, 7.0f,
                                10.0f, 14.0f, 20.0f, 30.0f};
  int on = 0;
  for (size_t i = 0; i < sizeof(radii) / sizeof(radii[0]); i++) {
    for (int pass = 0; pass < 2; pass++) {
      on = refit(d, seed, radii[i], radii[i] >= 5.0f, map);
      if (!on)
        return false;
    }
  }
  return on >= MIN_DOTS;
}

static uint8_t *cell_at(dot_qr_t *d, float u, float v) {
  int c = (int)roundf(u) + REACH, r = (int)roundf(v) + REACH;
  return u > -REACH && v > -REACH && c < CELLS && r < CELLS && c >= 0 && r >= 0
             ? &d->cells[r][c]
             : NULL;
}

static void fill_cells(dot_qr_t *d, const dot_t *seed, const map_t *map) {
  int n = d->size;
  memset(d->cells, 0, sizeof(d->cells));
  for (int i = 0; i < d->count; i++) {
    const dot_t *dot = &d->dots[i];
    float u, v;
    if (dot->mass < 1.8f * d->mass) {
      to_grid(map, dot->x - seed->x, dot->y - seed->y, &u, &v);
      uint8_t *cell = cell_at(d, u, v);
      if (cell)
        *cell = 1;
      continue;
    }
    // Dots that run together: every module with a fair share of the ink is on.
    uint16_t ink[5][5] = {{0}};
    to_grid(map, dot->x - seed->x, dot->y - seed->y, &u, &v);
    float cu = roundf(u), cv = roundf(v);
    for (int y = dot->y0; y <= dot->y1; y++) {
      for (int x = dot->x0; x <= dot->x1; x++) {
        if (d->ink[y * n + x] != 2)
          continue;
        to_grid(map, (float)x - seed->x, (float)y - seed->y, &u, &v);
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
  int n = code->modules, size = d->size;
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
    const dot_t *seed = &d->dots[(2 * i + 1) * d->count / (2 * SEEDS)];
    map_t map;
    code_t code;
    if (!grow(d, seed, &map))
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
  if (size < MIN_SIZE)
    return NULL;
  dot_qr_t *d = DOT_MALLOC(sizeof(*d));
  if (!d)
    return NULL;
  memset(d, 0, sizeof(*d));
  d->size = size;
  d->gray = DOT_MALLOC((size_t)size * (size_t)size);
  d->ink = DOT_MALLOC((size_t)size * (size_t)size);
  if (!d->gray || !d->ink) {
    dot_qr_free(d);
    return NULL;
  }
  return d;
}

void dot_qr_free(dot_qr_t *d) {
  if (!d)
    return;
  size_t pixels = (size_t)d->size * (size_t)d->size;
  SECURE_FREE_BUFFER(d->gray, pixels);
  SECURE_FREE_BUFFER(d->ink, pixels);
  secure_memzero(d, sizeof(*d));
  free(d);
}

uint8_t *dot_qr_frame(dot_qr_t *d) { return d ? d->gray : NULL; }

bool dot_qr_redraw(dot_qr_t *d, uint8_t *out) {
  if (!d || !out)
    return false;
  find_ink(d);
  // The more the dots run together, the more has to come off to part them. One
  // amount a frame keeps the time a frame takes short.
  d->erosions = d->erosions % MAX_EROSIONS + 1;
  for (int i = 0; i < d->erosions; i++)
    erode(d);
  return find_dots(d) && redraw_dots(d, out);
}
