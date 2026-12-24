#include "dice_detect.h"

#include "secure_mem.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

#define PI_F 3.14159265f

// Blob extraction
#define LEVELS 12
#define MAX_COMPONENTS 24576
#define MAX_PIPS 768
#define PIP_MIN_AREA 12
#define PIP_MAX_AREA 1600
#define PIP_MIN_ASPECT 0.5f
#define PIP_MIN_CONTRAST 25.0f
#define RING_SAMPLES 16
#define RING_MAX_DARK 4

// Die geometry, as fractions of the edge length. Makers differ, hence ranges.
#define SQUARE_PITCH 0.5f // Corner pip spacing of a four or five
#define PITCH_MIN 0.40f
#define PITCH_MAX 0.62f
#define SIX_LONG_MIN 0.44f
#define SIX_LONG_MAX 0.74f
#define SIX_SHORT_MIN 0.34f
#define SIX_SHORT_MAX 0.62f
#define DIAG_MIN 0.56f // Outer pips of a two or three
#define DIAG_MAX 0.84f
#define PIP_CLEARANCE 0.17f // Around a pip centre, not sampled as face
#define PIP_MIN_ROUND 0.66f // On the top plane; side pips are squeezed
#define PIP_MIN_RADIUS 0.05f
#define PIP_MAX_RADIUS 0.24f
// A lone pip has no pattern to vouch for it, so it must look like the others
#define ONE_MIN_ROUND 0.78f
#define ONE_SURE_ROUND 0.88f
#define ONE_MIN_SIZE 0.90f // Of the median pip; makers often enlarge it
#define FACE_HALF 0.42f    // Sampled half width; rounded edges stay out
#define FACE_GRID 9
#define FACE_DARK_RATIO 0.72f
#define FACE_MAX_DARK 0.18f
#define FACE_SURE_DARK 0.05f
#define MIN_SEPARATION 0.86f // Centres of two dice, 1.0 when they touch

#define MAX_QUADS 1024
#define MAX_HYPOTHESES 2048
#define MAX_NEAR 96
#define SLOPE_RIDGE 0.1f
#define PLANE_STEPS 7
#define MAX_SEEDS 128
#define MIN_PLANE_VOTES 2.0f // One five, or two fours that agree
#define MAX_MISFIT 0.25f
#define OBLIQUE_RATIO 0.88f // cos(tilt): about 28 degrees

typedef struct {
  int parent;
  int32_t area;
  int32_t gray_sum;
  int16_t min_x, max_x, min_y, max_y;
  float sx, sy, sxx, syy, sxy; // Relative to (base_x, base_y)
  int16_t base_x, base_y;
} component_t;

typedef struct {
  int16_t start, end; // Inclusive
  int32_t comp;
} run_t;

typedef struct {
  float x, y;
  float cxx, cyy, cxy; // Covariance
  float radius;        // Geometric mean semi-axis
  float ring;          // Brightness of the face around it
  float round;         // Seen on the top plane: 1 for a circle
  float plane_radius;  // Radius on the top plane, in die edges
  float fit;           // |level - midpoint|, lower is a better segmentation
} pip_t;

// Second moment of a unit-pitch square on the top plane, u*u' + v*v'. It does
// not depend on how the die is turned, only on the camera.
typedef struct {
  float xx, xy, yy;
} sym_t;

typedef struct {
  sym_t s;
  float x, y;
  float weight;
} face_quad_t;

typedef struct {
  float x, y;
  float ux, uy; // Face axis, unit vector on the plane
  float dark;
  float score;
  int16_t pips[6];
  uint8_t value;
} hypothesis_t;

typedef struct {
  const uint8_t *gray;
  int w, h;
  component_t *comps;
  run_t *runs[2];
  pip_t pips[MAX_PIPS];
  int pip_count;
  face_quad_t quads[MAX_QUADS];
  int quad_count;
  hypothesis_t hyps[MAX_HYPOTHESES];
  int hyp_count;
  int16_t kept[DICE_DETECT_MAX_DICE];
  int kept_count;
  sym_t base, grad_x, grad_y;    // Plane model: s(x, y)
  float scratch[MAX_HYPOTHESES]; // Too large for a task stack
} ctx_t;

// Maps a plane offset (in die edges) to pixels and back, near one point.
typedef struct {
  float a, b, c;    // Lower triangular [a 0; b c]
  float ia, ib, ic; // Its inverse
} frame_t;

static void *work_alloc(size_t size) {
#ifdef ESP_PLATFORM
  return heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return calloc(1, size);
#endif
}

// --- Blobs ---------------------------------------------------------------

static int find_root(component_t *comps, int i) {
  while (comps[i].parent != i) {
    comps[i].parent = comps[comps[i].parent].parent;
    i = comps[i].parent;
  }
  return i;
}

static int join(component_t *comps, int a, int b) {
  a = find_root(comps, a);
  b = find_root(comps, b);
  if (a == b)
    return a;
  component_t *p = &comps[a], *q = &comps[b];
  // Moving q's moments to p's origin only matters while the blob could still be
  // a pip; big ones are discarded on area.
  float dx = (float)(q->base_x - p->base_x),
        dy = (float)(q->base_y - p->base_y);
  float n = (float)q->area;
  p->sxx += q->sxx + 2.0f * dx * q->sx + n * dx * dx;
  p->syy += q->syy + 2.0f * dy * q->sy + n * dy * dy;
  p->sxy += q->sxy + dx * q->sy + dy * q->sx + n * dx * dy;
  p->sx += q->sx + n * dx;
  p->sy += q->sy + n * dy;
  p->area += q->area;
  p->gray_sum += q->gray_sum;
  if (q->min_x < p->min_x)
    p->min_x = q->min_x;
  if (q->max_x > p->max_x)
    p->max_x = q->max_x;
  if (q->min_y < p->min_y)
    p->min_y = q->min_y;
  if (q->max_y > p->max_y)
    p->max_y = q->max_y;
  q->parent = a;
  return a;
}

static void add_run(component_t *c, const uint8_t *row, int y, int x0, int x1) {
  for (int x = x0; x <= x1; x++) {
    float dx = (float)(x - c->base_x), dy = (float)(y - c->base_y);
    c->sx += dx;
    c->sy += dy;
    c->sxx += dx * dx;
    c->syy += dy * dy;
    c->sxy += dx * dy;
    c->gray_sum += row[x];
  }
  c->area += x1 - x0 + 1;
  if (x0 < c->min_x)
    c->min_x = (int16_t)x0;
  if (x1 > c->max_x)
    c->max_x = (int16_t)x1;
  c->max_y = (int16_t)y;
}

static int sample(const ctx_t *ctx, float x, float y) {
  int ix = (int)lroundf(x), iy = (int)lroundf(y);
  if (ix < 0 || iy < 0 || ix >= ctx->w || iy >= ctx->h)
    return -1;
  return ctx->gray[(size_t)iy * (size_t)ctx->w + (size_t)ix];
}

static bool similar_size(const pip_t *a, const pip_t *b) {
  float r = a->radius / b->radius;
  return r > 0.65f && r < 1.55f;
}

static void consider_blob(ctx_t *ctx, const component_t *c, int level) {
  if (c->area < PIP_MIN_AREA || c->area > PIP_MAX_AREA || c->min_x == 0 ||
      c->min_y == 0 || c->max_x == ctx->w - 1 || c->max_y == ctx->h - 1)
    return;

  float n = (float)c->area;
  float mx = c->sx / n, my = c->sy / n;
  // 1/12: variance of a pixel's own extent, which matters for small blobs.
  float cxx = c->sxx / n - mx * mx + 1.0f / 12.0f;
  float cyy = c->syy / n - my * my + 1.0f / 12.0f;
  float cxy = c->sxy / n - mx * my;
  float mean = 0.5f * (cxx + cyy);
  float diff = sqrtf(0.25f * (cxx - cyy) * (cxx - cyy) + cxy * cxy);
  float major = mean + diff, minor = mean - diff;
  if (minor <= 0.0f || sqrtf(minor / major) < PIP_MIN_ASPECT)
    return;
  // An ellipse has area 4*pi*sqrt(det); rings, bars and corners fall short.
  float fill = n / (4.0f * PI_F * sqrtf(major * minor));
  if (fill < 0.82f)
    return;

  float x = (float)c->base_x + mx, y = (float)c->base_y + my;
  float la = sqrtf(cxx), lb = cxy / la, lc = sqrtf(cyy - lb * lb);
  // Just outside the blurred rim: the middle pips of a six have neighbours
  // barely more than a pip away.
  float grow = 1.25f + 1.0f / sqrtf(sqrtf(major * minor));
  int darker = 0;
  float ring = 0.0f;
  for (int i = 0; i < RING_SAMPLES; i++) {
    float t = 2.0f * PI_F * (float)i / RING_SAMPLES;
    // Two sigma is the rim of a uniform ellipse.
    float cu = 2.0f * cosf(t), su = 2.0f * sinf(t);
    int v = sample(ctx, x + grow * la * cu, y + grow * (lb * cu + lc * su));
    if (v < 0)
      return;
    if (v <= level)
      darker++;
    else
      ring += (float)v;
  }
  if (darker > RING_MAX_DARK)
    return;
  ring /= (float)(RING_SAMPLES - darker);
  float inner = (float)c->gray_sum / n;
  if (ring - inner < PIP_MIN_CONTRAST || inner > 0.72f * ring)
    return;

  pip_t pip = {
      .x = x,
      .y = y,
      .cxx = cxx,
      .cyy = cyy,
      .cxy = cxy,
      .radius = 2.0f * sqrtf(sqrtf(major * minor)),
      .ring = ring,
      .fit = fabsf((float)level - 0.5f * (ring + inner)),
  };
  // The same pip shows up at several levels: keep the one cut nearest the
  // middle of its own contrast.
  for (int i = 0; i < ctx->pip_count; i++) {
    pip_t *other = &ctx->pips[i];
    float dx = other->x - x, dy = other->y - y;
    float reach = fminf(other->radius, pip.radius);
    if (dx * dx + dy * dy < reach * reach && similar_size(other, &pip)) {
      if (pip.fit < other->fit)
        *other = pip;
      return;
    }
  }
  if (ctx->pip_count < MAX_PIPS)
    ctx->pips[ctx->pip_count++] = pip;
}

static void extract_level(ctx_t *ctx, int level) {
  int comp_count = 0, prev_count = 0;
  run_t *prev = ctx->runs[0], *cur = ctx->runs[1];

  for (int y = 0; y < ctx->h; y++) {
    const uint8_t *row = ctx->gray + (size_t)y * (size_t)ctx->w;
    int cur_count = 0, p = 0;
    for (int x = 0; x < ctx->w; x++) {
      if (row[x] > level)
        continue;
      int x0 = x;
      while (x + 1 < ctx->w && row[x + 1] <= level)
        x++;

      int comp = -1;
      while (p < prev_count && prev[p].end < x0)
        p++;
      for (int q = p; q < prev_count && prev[q].start <= x; q++)
        comp = comp < 0 ? find_root(ctx->comps, prev[q].comp)
                        : join(ctx->comps, comp, prev[q].comp);
      if (comp < 0) {
        // A level this noisy separates nothing useful.
        if (comp_count == MAX_COMPONENTS)
          return;
        comp = comp_count++;
        ctx->comps[comp] = (component_t){.parent = comp,
                                         .min_x = (int16_t)x0,
                                         .max_x = (int16_t)x,
                                         .min_y = (int16_t)y,
                                         .max_y = (int16_t)y,
                                         .base_x = (int16_t)x0,
                                         .base_y = (int16_t)y};
      }
      add_run(&ctx->comps[comp], row, y, x0, x);
      cur[cur_count++] = (run_t){(int16_t)x0, (int16_t)x, comp};
    }
    run_t *swap = prev;
    prev = cur;
    cur = swap;
    prev_count = cur_count;
  }

  for (int i = 0; i < comp_count; i++)
    if (ctx->comps[i].parent == i)
      consider_blob(ctx, &ctx->comps[i], level);
}

static void find_pips(ctx_t *ctx) {
  uint32_t hist[256] = {0};
  size_t total = (size_t)ctx->w * (size_t)ctx->h;
  for (size_t i = 0; i < total; i++)
    hist[ctx->gray[i]]++;
  int low = 0, high = 255;
  size_t acc = 0;
  while (low < 255 && (acc += hist[low]) < total / 200)
    low++;
  acc = 0;
  while (high > low && (acc += hist[high]) < total / 100)
    high--;

  int last = -1;
  for (int i = 1; i <= LEVELS; i++) {
    int level = low + (high - low) * i / (LEVELS + 2);
    if (level != last)
      extract_level(ctx, level);
    last = level;
  }
  secure_memzero(hist, sizeof(hist));
}

// --- Top plane -----------------------------------------------------------

typedef struct {
  int index;
  float x, y; // Relative to the pip being examined
} near_t;

static int near_at(const near_t *near, int n, float x, float y, float tol) {
  int best = -1;
  float best_d = tol * tol;
  for (int i = 0; i < n; i++) {
    float dx = near[i].x - x, dy = near[i].y - y;
    float d = dx * dx + dy * dy;
    if (d < best_d) {
      best_d = d;
      best = i;
    }
  }
  return best;
}

// Every parallelogram of four pips that could be a four or a five, seen from
// any direction. Most are nonsense; the vote sorts that out.
static void find_quads(ctx_t *ctx) {
  for (int i = 0; i < ctx->pip_count; i++) {
    const pip_t *o = &ctx->pips[i];
    float unit = 2.0f * o->radius;
    near_t near[MAX_NEAR];
    int n = 0;
    for (int j = 0; j < ctx->pip_count && n < MAX_NEAR; j++) {
      const pip_t *p = &ctx->pips[j];
      float dx = p->x - o->x, dy = p->y - o->y;
      float d = dx * dx + dy * dy;
      if (j != i && d < 49.0f * unit * unit && similar_size(o, p))
        near[n++] = (near_t){.index = j, .x = dx, .y = dy};
    }
    float tol = 0.5f * o->radius;
    for (int a = 0; a < n; a++) {
      float ux = near[a].x, uy = near[a].y;
      float uu = ux * ux + uy * uy;
      if (near[a].index < i || uu < 1.7f * unit * unit ||
          uu > 25.0f * unit * unit)
        continue;
      for (int b = a + 1; b < n; b++) {
        float vx = near[b].x, vy = near[b].y;
        float vv = vx * vx + vy * vy;
        if (near[b].index < i || vv < 1.7f * unit * unit ||
            vv > 25.0f * unit * unit)
          continue;
        float cross = ux * vy - uy * vx;
        if (fabsf(cross) < 0.55f * sqrtf(uu * vv) || uu > 4.0f * vv ||
            vv > 4.0f * uu)
          continue;
        int r = near_at(near, n, ux + vx, uy + vy, tol);
        if (r < 0 || near[r].index < i)
          continue;
        // A pip halfway along an edge makes it part of a six.
        if (near_at(near, n, ux / 2, uy / 2, tol) >= 0 ||
            near_at(near, n, vx / 2, vy / 2, tol) >= 0)
          continue;
        float cx = 0.5f * (ux + vx), cy = 0.5f * (uy + vy);
        bool five = near_at(near, n, cx, cy, tol) >= 0;
        if (ctx->quad_count == MAX_QUADS)
          return;
        ctx->quads[ctx->quad_count++] = (face_quad_t){
            .s = {ux * ux + vx * vx, ux * uy + vx * vy, uy * uy + vy * vy},
            .x = o->x + cx,
            .y = o->y + cy,
            .weight = five ? 2.0f : 1.0f};
      }
    }
  }
}

static sym_t plane_at(const ctx_t *ctx, float x, float y) {
  float dx = x - 0.5f * (float)ctx->w, dy = y - 0.5f * (float)ctx->h;
  return (sym_t){
      ctx->base.xx + dx * ctx->grad_x.xx + dy * ctx->grad_y.xx,
      ctx->base.xy + dx * ctx->grad_x.xy + dy * ctx->grad_y.xy,
      ctx->base.yy + dx * ctx->grad_x.yy + dy * ctx->grad_y.yy,
  };
}

static float sym_distance(sym_t a, sym_t b) {
  float dx = a.xx - b.xx, dy = a.yy - b.yy, dz = a.xy - b.xy;
  return sqrtf(dx * dx + dy * dy + 2.0f * dz * dz) / (0.5f * (b.xx + b.yy));
}

// Solves the symmetric 3x3 system m * x = r for one right-hand side.
static bool solve3(const float m[6], const float r[3], float x[3]) {
  float a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5];
  float c0 = d * f - e * e, c1 = c * e - b * f, c2 = b * e - c * d;
  float det = a * c0 + b * c1 + c * c2;
  if (fabsf(det) < 1e-3f * a * d * f || det == 0.0f)
    return false;
  x[0] = (c0 * r[0] + c1 * r[1] + c2 * r[2]) / det;
  x[1] = (c1 * r[0] + (a * f - c * c) * r[1] + (b * c - a * e) * r[2]) / det;
  x[2] = (c2 * r[0] + (b * c - a * e) * r[1] + (a * d - b * b) * r[2]) / det;
  return true;
}

static void set_constant_plane(ctx_t *ctx, sym_t s) {
  ctx->base = s;
  ctx->grad_x = (sym_t){0};
  ctx->grad_y = (sym_t){0};
}

// Refits the plane to the quads that agree with it within `reach` pixels of the
// seed. The slope with position is the perspective: dice nearer the camera are
// larger. Returns the weight of the quads used.
static float refit_plane(ctx_t *ctx, const face_quad_t *seed, float reach,
                         float tolerance) {
  float m[6] = {0}, r[3][3] = {{0}};
  float scale = 2.0f / (float)ctx->w;
  int used = 0;
  for (int i = 0; i < ctx->quad_count; i++) {
    const face_quad_t *q = &ctx->quads[i];
    if (hypotf(q->x - seed->x, q->y - seed->y) > reach)
      continue;
    sym_t s = plane_at(ctx, q->x, q->y);
    if (s.xx <= 0.0f || s.yy <= 0.0f || sym_distance(q->s, s) > tolerance)
      continue;
    float dx = (q->x - 0.5f * (float)ctx->w) * scale;
    float dy = (q->y - 0.5f * (float)ctx->h) * scale;
    float w = q->weight;
    const float basis[3] = {1.0f, dx, dy};
    const float target[3] = {q->s.xx, q->s.xy, q->s.yy};
    m[0] += w;
    m[1] += w * dx;
    m[2] += w * dy;
    m[3] += w * dx * dx;
    m[4] += w * dx * dy;
    m[5] += w * dy * dy;
    for (int t = 0; t < 3; t++)
      for (int k = 0; k < 3; k++)
        r[t][k] += w * target[t] * basis[k];
    used++;
  }
  if (used == 0)
    return 0.0f;
  float xx[3], xy[3], yy[3];
  // Few or badly spread dice cannot support a slope. The ridge keeps it near
  // zero unless the evidence is there.
  float weight = m[0];
  m[3] += SLOPE_RIDGE;
  m[5] += SLOPE_RIDGE;
  if (used >= 4 && solve3(m, r[0], xx) && solve3(m, r[1], xy) &&
      solve3(m, r[2], yy)) {
    ctx->base = (sym_t){xx[0], xy[0], yy[0]};
    ctx->grad_x = (sym_t){xx[1] * scale, xy[1] * scale, yy[1] * scale};
    ctx->grad_y = (sym_t){xx[2] * scale, xy[2] * scale, yy[2] * scale};
  } else {
    set_constant_plane(ctx,
                       (sym_t){r[0][0] / m[0], r[1][0] / m[0], r[2][0] / m[0]});
  }
  return weight;
}

static int compare_float(const void *a, const void *b) {
  float x = *(const float *)a, y = *(const float *)b;
  return (x > y) - (x < y);
}

static bool find_plane(ctx_t *ctx) {
  float size = (float)(ctx->w > ctx->h ? ctx->w : ctx->h);
  float best = 0.0f;
  sym_t best_base = {0}, best_x = {0}, best_y = {0};
  int stride = ctx->quad_count / MAX_SEEDS + 1;
  for (int i = 0; i < ctx->quad_count; i += stride) {
    const face_quad_t *seed = &ctx->quads[i];
    // Start from the seed's neighbours, which perspective hardly changes, and
    // widen, so that the slope is known before distant dice are judged by it.
    set_constant_plane(ctx, seed->s);
    float votes = 0.0f;
    for (int step = 1; step <= PLANE_STEPS; step++) {
      float reach = size * 1.5f * (float)step / PLANE_STEPS;
      votes = refit_plane(ctx, seed, reach, step < PLANE_STEPS ? 0.25f : 0.20f);
    }
    if (votes > best) {
      best = votes;
      best_base = ctx->base;
      best_x = ctx->grad_x;
      best_y = ctx->grad_y;
    }
  }
  if (best >= MIN_PLANE_VOTES) {
    ctx->base = best_base;
    ctx->grad_x = best_x;
    ctx->grad_y = best_y;
    return true;
  }

  // Too few fours and fives. Assume an overhead camera and size the dice from
  // their pips, which are about 0.1 edges in radius.
  if (ctx->pip_count == 0)
    return false;
  float *radii = ctx->scratch;
  for (int i = 0; i < ctx->pip_count; i++)
    radii[i] = ctx->pips[i].radius;
  qsort(radii, (size_t)ctx->pip_count, sizeof(float), compare_float);
  float pitch = radii[ctx->pip_count / 2] * SQUARE_PITCH / 0.1f;
  set_constant_plane(ctx, (sym_t){pitch * pitch, 0.0f, pitch * pitch});
  return true;
}

static bool frame_at(const ctx_t *ctx, float x, float y, frame_t *f) {
  sym_t s = plane_at(ctx, x, y);
  const float k = 1.0f / (SQUARE_PITCH * SQUARE_PITCH);
  s.xx *= k;
  s.xy *= k;
  s.yy *= k;
  if (s.xx < 16.0f)
    return false;
  f->a = sqrtf(s.xx);
  f->b = s.xy / f->a;
  float rest = s.yy - f->b * f->b;
  if (rest < 16.0f)
    return false;
  f->c = sqrtf(rest);
  f->ia = 1.0f / f->a;
  f->ic = 1.0f / f->c;
  f->ib = -f->b * f->ia * f->ic;
  return true;
}

static void to_plane(const frame_t *f, float dx, float dy, float *px,
                     float *py) {
  *px = f->ia * dx;
  *py = f->ib * dx + f->ic * dy;
}

static void to_image(const frame_t *f, float px, float py, float *dx,
                     float *dy) {
  *dx = f->a * px;
  *dy = f->b * px + f->c * py;
}

static void measure_pips(ctx_t *ctx) {
  for (int i = 0; i < ctx->pip_count; i++) {
    pip_t *p = &ctx->pips[i];
    frame_t f;
    if (!frame_at(ctx, p->x, p->y, &f))
      continue; // Leaves round at zero, which rules the pip out
    float xx = f.ia * f.ia * p->cxx;
    float yy = f.ib * f.ib * p->cxx + 2.0f * f.ib * f.ic * p->cxy +
               f.ic * f.ic * p->cyy;
    float xy = f.ia * f.ib * p->cxx + f.ia * f.ic * p->cxy;
    float mean = 0.5f * (xx + yy);
    float diff = sqrtf(0.25f * (xx - yy) * (xx - yy) + xy * xy);
    p->round = sqrtf(fmaxf(mean - diff, 0.0f) / (mean + diff));
    p->plane_radius = 2.0f * sqrtf(sqrtf(fmaxf(xx * yy - xy * xy, 0.0f)));
  }
}

static bool top_pip(const pip_t *p) {
  return p->round > PIP_MIN_ROUND && p->plane_radius > PIP_MIN_RADIUS &&
         p->plane_radius < PIP_MAX_RADIUS;
}

// --- Faces ---------------------------------------------------------------

// Fraction of the face that is darker than the rims of its own pips. Finds pips
// the pattern does not explain, gaps, and faces that run off the die. The
// dimmest rim is the reference, so a shadow across the die is tolerated.
static float face_darkness(const ctx_t *ctx, const frame_t *f,
                           const hypothesis_t *h, float ux, float uy) {
  float px[6], py[6], ref = 255.0f;
  for (int i = 0; i < h->value; i++) {
    const pip_t *p = &ctx->pips[h->pips[i]];
    ref = fminf(ref, p->ring);
    to_plane(f, p->x - h->x, p->y - h->y, &px[i], &py[i]);
  }
  ref *= FACE_DARK_RATIO;

  int dark = 0, total = 0;
  for (int gy = 0; gy < FACE_GRID; gy++) {
    for (int gx = 0; gx < FACE_GRID; gx++) {
      float a = FACE_HALF * (2.0f * (float)gx / (FACE_GRID - 1) - 1.0f);
      float b = FACE_HALF * (2.0f * (float)gy / (FACE_GRID - 1) - 1.0f);
      float x = a * ux - b * uy, y = a * uy + b * ux;
      bool on_pip = false;
      for (int i = 0; i < h->value && !on_pip; i++) {
        float ex = x - px[i], ey = y - py[i];
        on_pip = ex * ex + ey * ey < PIP_CLEARANCE * PIP_CLEARANCE;
      }
      if (on_pip)
        continue;
      float dx, dy;
      to_image(f, x, y, &dx, &dy);
      total++;
      if ((float)sample(ctx, h->x + dx, h->y + dy) < ref)
        dark++;
    }
  }
  return total ? (float)dark / (float)total : 1.0f;
}

static void add_hypothesis(ctx_t *ctx, hypothesis_t h, float misfit) {
  frame_t f;
  if (ctx->hyp_count == MAX_HYPOTHESES || !frame_at(ctx, h.x, h.y, &f))
    return;

  if (h.value == 1) {
    // A lone pip says nothing about how the die is turned: try all angles.
    h.dark = 1.0f;
    for (int i = 0; i < 18; i++) {
      float t = PI_F * (float)i / 36.0f;
      float d = face_darkness(ctx, &f, &h, cosf(t), sinf(t));
      if (d < h.dark) {
        h.dark = d;
        h.ux = cosf(t);
        h.uy = sinf(t);
      }
    }
  } else {
    float n = hypotf(h.ux, h.uy);
    h.ux /= n;
    h.uy /= n;
    h.dark = face_darkness(ctx, &f, &h, h.ux, h.uy);
  }
  if (h.dark > FACE_MAX_DARK)
    return;

  // One squeezed pip among round ones, or one smaller than the rest, means a
  // side face was mixed in.
  float round = 1.0f, small = 1.0f, large = 0.0f;
  for (int i = 0; i < h.value; i++) {
    const pip_t *p = &ctx->pips[h.pips[i]];
    round = fminf(round, p->round);
    small = fminf(small, p->plane_radius);
    large = fmaxf(large, p->plane_radius);
  }
  misfit += fmaxf(0.0f, 0.88f - round) + fmaxf(0.0f, 0.88f - small / large);
  if (misfit > MAX_MISFIT)
    return;
  // More pips explained is better evidence, but a clean face with fewer beats a
  // blemished one with more.
  h.score = (float)h.value - 25.0f * h.dark - 8.0f * misfit;
  ctx->hyps[ctx->hyp_count++] = h;
}

static hypothesis_t make_hypothesis(const ctx_t *ctx, const int *pips, int n,
                                    float ux, float uy) {
  hypothesis_t h = {.value = (uint8_t)n, .ux = ux, .uy = uy};
  for (int i = 0; i < n; i++) {
    h.pips[i] = (int16_t)pips[i];
    h.x += ctx->pips[pips[i]].x / (float)n;
    h.y += ctx->pips[pips[i]].y / (float)n;
  }
  return h;
}

// Reads the face, if any, whose lowest-numbered corner pip is `i`.
static void try_corner(ctx_t *ctx, int i, const near_t *near, int n) {
  for (int a = 0; a < n; a++) {
    if (near[a].index < i)
      continue;
    float ux = near[a].x, uy = near[a].y;
    float lu = hypotf(ux, uy);

    // Two and three: a diagonal.
    if (lu > DIAG_MIN && lu < DIAG_MAX) {
      int mid = near_at(near, n, ux / 2, uy / 2, 0.09f);
      float ax = ux - uy, ay = ux + uy; // Turned 45 degrees
      int pips[3] = {i, near[a].index, 0};
      float off = fabsf(lu - SQUARE_PITCH * 1.41421356f);
      if (mid >= 0) {
        pips[2] = near[mid].index;
        add_hypothesis(ctx, make_hypothesis(ctx, pips, 3, ax, ay), off);
      } else {
        add_hypothesis(ctx, make_hypothesis(ctx, pips, 2, ax, ay), off);
      }
    }

    if (lu < SIX_SHORT_MIN || lu > SIX_LONG_MAX)
      continue;
    for (int b = 0; b < n; b++) {
      if (b == a || near[b].index < i)
        continue;
      float vx = near[b].x, vy = near[b].y;
      float lv = hypotf(vx, vy);
      if (lv < SIX_SHORT_MIN || lv > SIX_LONG_MAX)
        continue;
      float skew = fabsf(ux * vx + uy * vy) / (lu * lv);
      if (skew > 0.22f)
        continue;
      int r = near_at(near, n, ux + vx, uy + vy, 0.09f);
      if (r < 0 || near[r].index < i)
        continue;

      int pips[6] = {i, near[a].index, near[b].index, near[r].index, 0, 0};
      int m1 = near_at(near, n, ux / 2, uy / 2, 0.09f);
      int m2 = near_at(near, n, vx + ux / 2, vy + uy / 2, 0.09f);
      if (m1 >= 0 && m2 >= 0) {
        if (lu < SIX_LONG_MIN || lv > SIX_SHORT_MAX || lu < 0.85f * lv)
          continue;
        pips[4] = near[m1].index;
        pips[5] = near[m2].index;
        add_hypothesis(ctx, make_hypothesis(ctx, pips, 6, ux, uy), skew);
        continue;
      }
      // Each square is met twice, as (a, b) and (b, a).
      if (a > b || lu < PITCH_MIN || lu > PITCH_MAX || lv < PITCH_MIN ||
          lv > PITCH_MAX)
        continue;
      float misfit = skew + fabsf(lu - lv);
      if (misfit > 0.30f)
        continue;
      int centre = near_at(near, n, (ux + vx) / 2, (uy + vy) / 2, 0.09f);
      // Averages both edges, turned onto one another.
      float sign = ux * vy - uy * vx > 0.0f ? 1.0f : -1.0f;
      float ax = ux + sign * vy, ay = uy - sign * vx;
      if (centre >= 0)
        pips[4] = near[centre].index;
      add_hypothesis(
          ctx, make_hypothesis(ctx, pips, centre >= 0 ? 5 : 4, ax, ay), misfit);
    }
  }
}

static void find_faces(ctx_t *ctx) {
  for (int i = 0; i < ctx->pip_count; i++) {
    const pip_t *o = &ctx->pips[i];
    frame_t f;
    if (!top_pip(o) || !frame_at(ctx, o->x, o->y, &f))
      continue;
    near_t near[MAX_NEAR];
    int n = 0;
    for (int j = 0; j < ctx->pip_count && n < MAX_NEAR; j++) {
      const pip_t *p = &ctx->pips[j];
      if (j == i || !top_pip(p) || !similar_size(o, p))
        continue;
      near_t q = {.index = j};
      to_plane(&f, p->x - o->x, p->y - o->y, &q.x, &q.y);
      if (q.x * q.x + q.y * q.y < 1.0f)
        near[n++] = q;
    }
    try_corner(ctx, i, near, n);

    add_hypothesis(ctx, make_hypothesis(ctx, &i, 1, 1.0f, 0.0f), 0.0f);
  }
}

// --- Selection -----------------------------------------------------------

static int compare_hypothesis(const void *a, const void *b) {
  float x = ((const hypothesis_t *)a)->score;
  float y = ((const hypothesis_t *)b)->score;
  return (x < y) - (x > y);
}

static bool conflicts(const ctx_t *ctx, const hypothesis_t *a,
                      const hypothesis_t *b) {
  for (int i = 0; i < a->value; i++)
    for (int j = 0; j < b->value; j++)
      if (a->pips[i] == b->pips[j])
        return true;
  frame_t f;
  if (!frame_at(ctx, 0.5f * (a->x + b->x), 0.5f * (a->y + b->y), &f))
    return true;
  float x, y;
  to_plane(&f, a->x - b->x, a->y - b->y, &x, &y);
  return x * x + y * y < MIN_SEPARATION * MIN_SEPARATION;
}

// Median pip radius on the plane over the patterns of three or more, or 0 if
// there are too few to tell.
static float usual_pip_radius(ctx_t *ctx) {
  float *radii = ctx->scratch;
  int n = 0;
  for (int i = 0; i < ctx->hyp_count; i++) {
    const hypothesis_t *h = &ctx->hyps[i];
    if (h->value >= 3 && h->dark < FACE_SURE_DARK)
      radii[n++] = ctx->pips[h->pips[0]].plane_radius;
  }
  if (n < 5)
    return 0.0f;
  qsort(radii, (size_t)n, sizeof(float), compare_float);
  return radii[n / 2];
}

static void select_dice(ctx_t *ctx) {
  // Most pips first: a pattern of six cannot arise by accident, a one can.
  qsort(ctx->hyps, (size_t)ctx->hyp_count, sizeof(hypothesis_t),
        compare_hypothesis);
  float usual = usual_pip_radius(ctx);
  for (int i = 0; i < ctx->hyp_count; i++) {
    const pip_t *first = &ctx->pips[ctx->hyps[i].pips[0]];
    if (ctx->hyps[i].value == 1 && (first->round < ONE_MIN_ROUND ||
                                    first->plane_radius < ONE_MIN_SIZE * usual))
      continue;
    bool free_spot = true;
    for (int k = 0; k < ctx->kept_count && free_spot; k++)
      free_spot = !conflicts(ctx, &ctx->hyps[i], &ctx->hyps[ctx->kept[k]]);
    if (free_spot && ctx->kept_count < DICE_DETECT_MAX_DICE)
      ctx->kept[ctx->kept_count++] = (int16_t)i;
  }
}

static int compare_y(const void *a, const void *b) {
  float x = ((const dice_detect_die_t *)a)->y;
  float y = ((const dice_detect_die_t *)b)->y;
  return (x > y) - (x < y);
}

static int compare_x(const void *a, const void *b) {
  float x = ((const dice_detect_die_t *)a)->x;
  float y = ((const dice_detect_die_t *)b)->x;
  return (x > y) - (x < y);
}

static const float unit_square[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};

static float die_edge(const dice_detect_die_t *die) {
  // Square root of the outline's area, from its diagonals.
  float ax = die->corner[2][0] - die->corner[0][0];
  float ay = die->corner[2][1] - die->corner[0][1];
  float bx = die->corner[3][0] - die->corner[1][0];
  float by = die->corner[3][1] - die->corner[1][1];
  return sqrtf(0.5f * fabsf(ax * by - ay * bx));
}

void dice_detect_sort(dice_detect_result_t *result) {
  if (!result || result->count == 0)
    return;
  dice_detect_die_t *dice = result->dice;
  float edge = 0.0f;
  for (size_t i = 0; i < result->count; i++)
    edge += die_edge(&dice[i]);
  edge /= (float)result->count;

  qsort(dice, result->count, sizeof(*dice), compare_y);
  for (size_t start = 0; start < result->count;) {
    size_t end = start + 1;
    while (end < result->count && dice[end].y - dice[start].y < edge)
      end++;
    qsort(dice + start, end - start, sizeof(*dice), compare_x);
    start = end;
  }
}

int dice_detect_find(const dice_detect_result_t *result, float x, float y) {
  int best = -1;
  float best_d = 0.0f;
  for (size_t i = 0; result && i < result->count; i++) {
    const dice_detect_die_t *die = &result->dice[i];
    float dx = die->x - x, dy = die->y - y;
    float reach = 0.6f * die_edge(die);
    float d = dx * dx + dy * dy;
    if (d < reach * reach && (best < 0 || d < best_d)) {
      best_d = d;
      best = (int)i;
    }
  }
  return best;
}

int dice_detect_add(dice_detect_result_t *result, float x, float y,
                    float default_edge) {
  if (!result || result->count >= DICE_DETECT_MAX_DICE)
    return -1;
  float edge = default_edge, best_d = 0.0f;
  for (size_t i = 0; i < result->count; i++) {
    float dx = result->dice[i].x - x, dy = result->dice[i].y - y;
    float d = dx * dx + dy * dy;
    if (i == 0 || d < best_d) {
      best_d = d;
      edge = die_edge(&result->dice[i]);
    }
  }
  dice_detect_die_t *die = &result->dice[result->count];
  *die = (dice_detect_die_t){.x = x, .y = y, .uncertain = true};
  for (int i = 0; i < 4; i++) {
    die->corner[i][0] = x + 0.5f * edge * unit_square[i][0];
    die->corner[i][1] = y + 0.5f * edge * unit_square[i][1];
  }
  return (int)result->count++;
}

void dice_detect_remove(dice_detect_result_t *result, size_t index) {
  if (!result || index >= result->count)
    return;
  result->count--;
  memmove(&result->dice[index], &result->dice[index + 1],
          (result->count - index) * sizeof(result->dice[0]));
  secure_memzero(&result->dice[result->count], sizeof(result->dice[0]));
}

static void write_result(const ctx_t *ctx, dice_detect_result_t *result) {
  for (int k = 0; k < ctx->kept_count; k++) {
    const hypothesis_t *h = &ctx->hyps[ctx->kept[k]];
    frame_t f;
    if (!frame_at(ctx, h->x, h->y, &f))
      continue;
    dice_detect_die_t *die = &result->dice[result->count++];
    die->x = h->x;
    die->y = h->y;
    die->value = h->value;
    die->checked = false;
    die->uncertain =
        h->dark > FACE_SURE_DARK ||
        (h->value == 1 && ctx->pips[h->pips[0]].round < ONE_SURE_ROUND);
    for (int i = 0; i < 4; i++) {
      float a = 0.5f * unit_square[i][0], b = 0.5f * unit_square[i][1], dx, dy;
      to_image(&f, a * h->ux - b * h->uy, a * h->uy + b * h->ux, &dx, &dy);
      die->corner[i][0] = h->x + dx;
      die->corner[i][1] = h->y + dy;
    }
  }
  dice_detect_sort(result);

  sym_t s = ctx->base;
  float mean = 0.5f * (s.xx + s.yy);
  float diff = sqrtf(0.25f * (s.xx - s.yy) * (s.xx - s.yy) + s.xy * s.xy);
  result->too_oblique =
      mean - diff < OBLIQUE_RATIO * OBLIQUE_RATIO * (mean + diff);
}

bool dice_detect(const uint8_t *gray, int width, int height,
                 dice_detect_result_t *result) {
  if (!gray || !result || width < 32 || height < 32 || width > 4096 ||
      height > 4096)
    return false;
  secure_memzero(result, sizeof(*result));

  size_t comps_size = MAX_COMPONENTS * sizeof(component_t);
  size_t runs_size = ((size_t)width / 2 + 1) * sizeof(run_t);
  ctx_t *ctx = work_alloc(sizeof(*ctx));
  component_t *comps = work_alloc(comps_size);
  run_t *run0 = work_alloc(runs_size);
  run_t *run1 = work_alloc(runs_size);
  bool ok = ctx && comps && run0 && run1;
  if (ok) {
    ctx->gray = gray;
    ctx->w = width;
    ctx->h = height;
    ctx->comps = comps;
    ctx->runs[0] = run0;
    ctx->runs[1] = run1;
    find_pips(ctx);
    find_quads(ctx);
    if (find_plane(ctx)) {
      measure_pips(ctx);
      find_faces(ctx);
      select_dice(ctx);
      write_result(ctx, result);
    }
  }
  // Pip positions are the seed: leave nothing behind in PSRAM.
  SECURE_FREE_BUFFER(ctx, sizeof(*ctx));
  SECURE_FREE_BUFFER(comps, comps_size);
  SECURE_FREE_BUFFER(run0, runs_size);
  SECURE_FREE_BUFFER(run1, runs_size);
  return ok;
}
