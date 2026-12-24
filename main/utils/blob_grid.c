#include "blob_grid.h"
#include "secure_mem.h"
#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#define FRAME_MALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define FRAME_MALLOC(n) malloc(n)
#endif

#define MIN_SIZE 64
#define TILES 24           // Tiles a side the surroundings are measured in
#define MAX_RESIDUAL 0.36f // Of a grid step, off the grid
#define SCALE 16.0f        // Grid steps per unit in the fit, to condition it

bool blob_grid_init(blob_grid_t *g, int size) {
  *g = (blob_grid_t){0};
  if (size < MIN_SIZE)
    return false;
  g->size = size;
  g->gray = FRAME_MALLOC((size_t)size * (size_t)size);
  g->mask = FRAME_MALLOC((size_t)size * (size_t)size);
  if (g->gray && g->mask)
    return true;
  blob_grid_free(g);
  return false;
}

void blob_grid_free(blob_grid_t *g) {
  size_t pixels = (size_t)g->size * (size_t)g->size;
  SECURE_FREE_BUFFER(g->gray, pixels);
  SECURE_FREE_BUFFER(g->mask, pixels);
  secure_memzero(g, sizeof(*g));
}

// --- Blobs ---------------------------------------------------------------

void blob_grid_threshold(blob_grid_t *g, float ratio, bool bright) {
  int n = g->size;
  float mean[TILES][TILES], around[TILES + 1][TILES + 1];
  for (int ty = 0; ty < TILES; ty++) {
    for (int tx = 0; tx < TILES; tx++) {
      int x0 = tx * n / TILES, x1 = (tx + 1) * n / TILES;
      int y0 = ty * n / TILES, y1 = (ty + 1) * n / TILES;
      uint32_t sum = 0;
      for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
          sum += g->gray[y * n + x];
      mean[ty][tx] = (float)sum / (float)((x1 - x0) * (y1 - y0));
    }
  }
  // At each tile corner, the mean of the tiles within two of it: wide enough
  // to take in several blobs and what is between them.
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
      around[ty][tx] = sum / (float)tiles;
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
      float top = around[ty][tx] * (1 - u) + around[ty][tx + 1] * u;
      float bottom = around[ty + 1][tx] * (1 - u) + around[ty + 1][tx + 1] * u;
      float level = ratio * (top * (1 - v) + bottom * v);
      float pixel = (float)g->gray[y * n + x];
      g->mask[y * n + x] = bright ? pixel > level : pixel < level;
    }
  }
}

void blob_grid_fill_holes(blob_grid_t *g) {
  int n = g->size;
  for (int start = 0; start < n * n; start++) {
    if (g->mask[start])
      continue;
    // 2 is queued, 3 is known to be no hole. A region too large to walk through
    // ends up in pieces, of which each borders on one that is marked 3.
    int head = 0, tail = 0;
    bool hole = true;
    g->queue[tail++] = (uint32_t)start;
    g->mask[start] = 2;
    while (head < tail) {
      int i = (int)g->queue[head++], x = i % n, y = i / n;
      if (x == 0 || y == 0 || x == n - 1 || y == n - 1) {
        hole = false;
        continue;
      }
      const int next[4] = {i - 1, i + 1, i - n, i + n};
      for (int k = 0; k < 4; k++) {
        uint8_t *m = &g->mask[next[k]];
        if (*m == 3 || (*m == 0 && tail == BLOB_GRID_QUEUE)) {
          hole = false;
        } else if (*m == 0) {
          *m = 2;
          g->queue[tail++] = (uint32_t)next[k];
        }
      }
    }
    for (int k = 0; k < tail; k++)
      g->mask[g->queue[k]] = hole ? 1 : 3;
  }
  for (int i = 0; i < n * n; i++)
    g->mask[i] = g->mask[i] == 1;
}

void blob_grid_erode(blob_grid_t *g) {
  // In place: bit 1 is the mask, bit 2 what is kept.
  int n = g->size;
  uint8_t *p = g->mask;
  for (int i = 0; i < n * n; i++)
    p[i] = p[i] != 0; // Collecting blobs marks their pixels
  for (int y = 1; y < n - 1; y++)
    for (int x = 1; x < n - 1; x++) {
      int i = y * n + x;
      if (p[i] & p[i - 1] & p[i + 1] & p[i - n] & p[i + n] & 1)
        p[i] |= 2;
    }
  for (int i = 0; i < n * n; i++)
    p[i] >>= 1;
}

blob_t blob_grid_collect(blob_grid_t *g, int start) {
  int n = g->size;
  uint32_t head = 0, tail = 0;
  float sum_x = 0, sum_y = 0;
  blob_t blob = {.x0 = n, .y0 = n};
  g->mask[start] = 2;
  g->queue[tail++] = (uint32_t)start;
  while (head < tail) {
    int i = (int)g->queue[head++];
    int x = i % n, y = i / n;
    sum_x += (float)x;
    sum_y += (float)y;
    blob.mass += 1.0f;
    blob.x0 = x < blob.x0 ? x : blob.x0;
    blob.x1 = x > blob.x1 ? x : blob.x1;
    blob.y0 = y < blob.y0 ? y : blob.y0;
    blob.y1 = y > blob.y1 ? y : blob.y1;
    // The outermost pixels were eroded, so the neighbours are in the frame.
    const int next[4] = {i - 1, i + 1, i - n, i + n};
    for (int k = 0; k < 4; k++) {
      // A piece larger than the queue is no blob of interest: splitting it does
      // no harm.
      if (g->mask[next[k]] == 1 && tail < BLOB_GRID_QUEUE) {
        g->mask[next[k]] = 2;
        g->queue[tail++] = (uint32_t)next[k];
      }
    }
  }
  blob.x = sum_x / blob.mass;
  blob.y = sum_y / blob.mass;
  return blob;
}

float blob_grid_typical_mass(const blob_grid_t *g) {
  float total = 0, below = 0;
  for (int i = 0; i < g->count; i++)
    total += g->blobs[i].mass;
  float mass = 0;
  while (below * 2 < total) {
    float next = INFINITY, sum = 0;
    for (int i = 0; i < g->count; i++) {
      float m = g->blobs[i].mass;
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
  return mass;
}

// --- Grid ----------------------------------------------------------------

void grid_map_apply(const grid_map_t *map, float x, float y, float *u,
                    float *v) {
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

// Fits the map to the blobs within `radius` steps of the seed that lie on the
// grid it gives now. Returns how many do, or 0 if too few of them do.
static int refit(const blob_grid_t *g, const blob_t *seed, float pitch,
                 float radius, bool perspective, grid_map_t *map) {
  float a[8][9] = {{0}};
  int n = perspective ? 8 : 6;
  int near = 0, on = 0;
  for (int i = 0; i < g->count; i++) {
    float x = g->blobs[i].x - seed->x, y = g->blobs[i].y - seed->y, u, v;
    grid_map_apply(map, x, y, &u, &v);
    if (fabsf(u) > radius || fabsf(v) > radius)
      continue;
    near++;
    float gu = roundf(u), gv = roundf(v);
    if (fabsf(u - gu) > MAX_RESIDUAL || fabsf(v - gv) > MAX_RESIDUAL)
      continue;
    on++;
    float px = x / (pitch * SCALE), py = y / (pitch * SCALE);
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
  grid_map_t fit = {{0}};
  float per_pixel = 1.0f / pitch;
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

bool blob_grid_fit(const blob_grid_t *g, const blob_t *seed, int min_blobs,
                   grid_map_t *map) {
  // The nearest blob gives the first axis, and the one nearest to a right angle
  // from it the second.
  float best = INFINITY, ux = 0, uy = 0;
  for (int i = 0; i < g->count; i++) {
    float x = g->blobs[i].x - seed->x, y = g->blobs[i].y - seed->y;
    float dist = x * x + y * y;
    if (dist > 0 && dist < best) {
      best = dist;
      ux = x;
      uy = y;
    }
  }
  if (best == INFINITY || best < 9.0f)
    return false;
  float pitch = sqrtf(best);
  float vx = -uy, vy = ux;
  float off = 0.3f * best;
  for (int i = 0; i < g->count; i++) {
    float x = g->blobs[i].x - seed->x, y = g->blobs[i].y - seed->y;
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
  *map = (grid_map_t){{vy / det, -vx / det, 0, -uy / det, ux / det, 0, 0, 0}};

  static const float radii[] = {1.6f,  2.6f,  3.6f,  5.0f, 7.0f,
                                10.0f, 14.0f, 20.0f, 30.0f};
  int on = 0;
  for (size_t i = 0; i < sizeof(radii) / sizeof(radii[0]); i++) {
    for (int pass = 0; pass < 2; pass++) {
      on = refit(g, seed, pitch, radii[i], radii[i] >= 5.0f, map);
      if (!on)
        return false;
    }
  }
  return on >= min_blobs;
}

bool grid_map_invert(const grid_map_t *map, grid_map_t *inverse) {
  const float *m = map->m;
  float a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5];
  float g = m[6], h = m[7];
  float scale = a * e - b * d;
  if (fabsf(scale) < 1e-12f)
    return false;
  *inverse = (grid_map_t){{(e - f * h) / scale, (c * h - b) / scale,
                           (b * f - c * e) / scale, (f * g - d) / scale,
                           (a - c * g) / scale, (c * d - a * f) / scale,
                           (d * h - e * g) / scale, (b * g - a * h) / scale}};
  return true;
}
