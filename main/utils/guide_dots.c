#include "guide_dots.h"
#include "secure_mem.h"
#include <math.h>
#include <string.h>

#define SIDE GUIDE_DOTS_SIDE
#define LAST (SIDE - 1)
#define MAX_BLOBS 400
#define MAX_LINES 48
#define BUCKETS 24 // A side of the frame, to look up what is near a place
#define MIN_STEP 6.0f
#define MAX_MISSING 1 // Dots a row may lack
// How far from its place a dot may be, in steps: at first, when the place is
// only known from the ends of the row, which are off themselves; and fitted.
#define LOOSE 0.42f
#define CLOSE 0.36f

typedef struct {
  short dot[SIDE]; // Blobs, or -1
  float off;       // Sum of squared distances, in steps
  int missing;
} line_t;

typedef struct {
  const blob_grid_t *g;
  short head[BUCKETS][BUCKETS];
  short next[MAX_BLOBS];
  int count;
} lookup_t;

static int bucket(const lookup_t *l, float x) {
  int b = (int)(x * BUCKETS / (float)l->g->size);
  return b < 0 ? 0 : b >= BUCKETS ? BUCKETS - 1 : b;
}

static void fill_lookup(lookup_t *l, const blob_grid_t *g) {
  l->g = g;
  l->count = g->count < MAX_BLOBS ? g->count : MAX_BLOBS;
  memset(l->head, -1, sizeof(l->head));
  for (int i = 0; i < l->count; i++) {
    short *head = &l->head[bucket(l, g->blobs[i].y)][bucket(l, g->blobs[i].x)];
    l->next[i] = *head;
    *head = (short)i;
  }
}

// The blob nearest to a place, or -1 if there is none within `reach` pixels.
static int nearest(const lookup_t *l, float x, float y, float reach,
                   float *distance2) {
  int found = -1;
  float best = reach * reach;
  int y1 = bucket(l, y + reach), x1 = bucket(l, x + reach);
  for (int by = bucket(l, y - reach); by <= y1; by++) {
    for (int bx = bucket(l, x - reach); bx <= x1; bx++) {
      for (int i = l->head[by][bx]; i >= 0; i = l->next[i]) {
        float dx = l->g->blobs[i].x - x, dy = l->g->blobs[i].y - y;
        if (dx * dx + dy * dy < best) {
          best = dx * dx + dy * dy;
          found = i;
        }
      }
    }
  }
  *distance2 = best;
  return found;
}

// Whether the blobs `from` and `to` are the ends of a row of dots. Seen at an
// angle, the steps get shorter towards the far end.
static bool find_line(const lookup_t *l, int from, int to, line_t *line) {
  const blob_t *a = &l->g->blobs[from], *b = &l->g->blobs[to];
  float dx = b->x - a->x, dy = b->y - a->y;
  float step = sqrtf(dx * dx + dy * dy) / LAST;
  if (step < MIN_STEP)
    return false;
  bool any = false;
  for (int k = -3; k <= 3; k++) {
    float slant = 0.1f * (float)k;
    line_t found = {.off = 0};
    found.dot[0] = (short)from;
    found.dot[LAST] = (short)to;
    for (int i = 1; i < LAST && found.missing <= MAX_MISSING; i++) {
      float t = (float)i / LAST, d2;
      t = t * (1.0f + slant) / (1.0f + slant * t);
      int dot = nearest(l, a->x + t * dx, a->y + t * dy, LOOSE * step, &d2);
      found.dot[i] = (short)dot;
      if (dot < 0)
        found.missing++;
      else
        found.off += d2 / (step * step);
    }
    if (found.missing > MAX_MISSING)
      continue;
    if (!any || found.missing < line->missing ||
        (found.missing == line->missing && found.off < line->off))
      *line = found;
    any = true;
  }
  return any;
}

// The corner is given its place among the ends of both rows, so that the
// columns go right when the rows go down.
static bool find_corner(const blob_grid_t *g, line_t *top, line_t *left) {
  for (int k = 0; k < 4; k++) {
    line_t *turned = k & 1 ? top : left;
    if (top->dot[0] == left->dot[0])
      break;
    if (k == 3)
      return false;
    for (int i = 0; i < SIDE / 2; i++) {
      short dot = turned->dot[i];
      turned->dot[i] = turned->dot[LAST - i];
      turned->dot[LAST - i] = dot;
    }
  }
  const blob_t *o = &g->blobs[top->dot[0]];
  const blob_t *a = &g->blobs[top->dot[LAST]], *b = &g->blobs[left->dot[LAST]];
  float ax = a->x - o->x, ay = a->y - o->y, bx = b->x - o->x, by = b->y - o->y;
  float la = sqrtf(ax * ax + ay * ay), lb = sqrtf(bx * bx + by * by);
  float sine = (ax * by - ay * bx) / (la * lb);
  if (fabsf(sine) < 0.75f || la > 1.6f * lb || lb > 1.6f * la)
    return false;
  if (sine < 0) {
    line_t line = *top;
    *top = *left;
    *left = line;
  }
  return true;
}

// The share of all blobs that is where the grid has places for dots. Marks can
// happen to line up like guide dots, but they leave others out.
static float share_on_grid(const blob_grid_t *g, const blob_t *corner,
                           const grid_map_t *map) {
  grid_map_t to_grid;
  if (!grid_map_invert(map, &to_grid))
    return 0;
  int on = 0;
  for (int i = 0; i < g->count; i++) {
    float u, v;
    grid_map_apply(&to_grid, g->blobs[i].x - corner->x,
                   g->blobs[i].y - corner->y, &u, &v);
    on += u > -0.5f && v > -0.5f && u < SIDE - 0.5f && v < SIDE - 0.5f &&
          fabsf(u - roundf(u)) < CLOSE && fabsf(v - roundf(v)) < CLOSE;
  }
  return (float)on / (float)g->count;
}

// How bad a fit it is
static float fit(const blob_grid_t *g, const line_t *top, const line_t *left,
                 float to_frame[9]) {
  grid_point_t from[2 * SIDE], to[2 * SIDE];
  const blob_t *o = &g->blobs[top->dot[0]];
  int n = 0;
  for (int i = 0; i < 2 * SIDE; i++) {
    int k = i % SIDE, dot = i < SIDE ? top->dot[k] : left->dot[k];
    if (dot < 0 || i == SIDE) // The corner once
      continue;
    from[n] =
        i < SIDE ? (grid_point_t){(float)k, 0} : (grid_point_t){0, (float)k};
    to[n++] = (grid_point_t){g->blobs[dot].x - o->x, g->blobs[dot].y - o->y};
  }
  grid_map_t map;
  if (!grid_map_fit(from, to, n, &map))
    return INFINITY;
  const blob_t *a = &g->blobs[top->dot[LAST]], *b = &g->blobs[left->dot[LAST]];
  float step2 =
      fabsf((a->x - o->x) * (b->y - o->y) - (a->y - o->y) * (b->x - o->x)) /
      (LAST * LAST);
  float off = 0;
  for (int i = 0; i < n; i++) {
    float x, y;
    grid_map_apply(&map, from[i].x, from[i].y, &x, &y);
    float d2 =
        ((x - to[i].x) * (x - to[i].x) + (y - to[i].y) * (y - to[i].y)) / step2;
    if (d2 > CLOSE * CLOSE)
      return INFINITY;
    off += d2;
  }
  // The far corner must not be past the horizon.
  float w = map.m[6] * LAST + map.m[7] * LAST + 1.0f;
  if (w < 0.4f || w > 2.5f)
    return INFINITY;
  for (int c = 0; c < 3; c++) {
    float last = c < 2 ? map.m[6 + c] : 1.0f;
    to_frame[c] = map.m[c] + o->x * last;
    to_frame[3 + c] = map.m[3 + c] + o->y * last;
    to_frame[6 + c] = last;
  }
  return off / (float)n + 0.1f * (float)(top->missing + left->missing) + 1.0f -
         share_on_grid(g, o, &map);
}

bool guide_dots_find(const blob_grid_t *g, float to_frame[9]) {
  static line_t lines[MAX_LINES];
  static lookup_t lookup;
  fill_lookup(&lookup, g);
  int count = 0;
  for (int i = 0; i < lookup.count; i++) {
    for (int k = i + 1; k < lookup.count; k++) {
      line_t line;
      if (!find_line(&lookup, i, k, &line))
        continue;
      if (count < MAX_LINES) {
        lines[count++] = line;
        continue;
      }
      int worst = 0;
      for (int n = 1; n < MAX_LINES; n++)
        if ((float)lines[n].missing + lines[n].off >
            (float)lines[worst].missing + lines[worst].off)
          worst = n;
      if ((float)line.missing + line.off <
          (float)lines[worst].missing + lines[worst].off)
        lines[worst] = line;
    }
  }
  float best = INFINITY;
  for (int i = 0; i < count; i++) {
    for (int k = i + 1; k < count; k++) {
      line_t top = lines[i], left = lines[k];
      float map[9];
      if (!find_corner(g, &top, &left))
        continue;
      float off = fit(g, &top, &left, map);
      if (off < best) {
        best = off;
        memcpy(to_frame, map, sizeof(map));
      }
    }
  }
  secure_memzero(lines, sizeof(lines));
  secure_memzero(&lookup, sizeof(lookup));
  return best < INFINITY;
}
