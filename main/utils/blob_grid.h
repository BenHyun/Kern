#ifndef BLOB_GRID_H
#define BLOB_GRID_H

#include <stdbool.h>
#include <stdint.h>

// Finds blobs in a square grayscale frame and the grid they lie on: the dots of
// a QR code made by hand, the squares of a metal seed plate. The grid may be
// turned and seen at an angle. Pure C with no ESP-IDF or LVGL dependency.

#define BLOB_GRID_MAX_BLOBS 900
#define BLOB_GRID_QUEUE 8192

typedef struct {
  float x, y;
  float mass; // Pixels
  int x0, y0, x1, y1;
} blob_t;

// ((a x + b y + c) / (g x + h y + 1), (d x + e y + f) / (g x + h y + 1))
typedef struct {
  float m[8];
} grid_map_t;

typedef struct {
  float x, y;
} grid_point_t;

typedef struct {
  int size;      // Pixels a side
  uint8_t *gray; // The frame, for the caller to fill
  uint8_t *mask;
  uint32_t queue[BLOB_GRID_QUEUE];
  blob_t blobs[BLOB_GRID_MAX_BLOBS]; // For the caller to fill
  int count;
} blob_grid_t;

bool blob_grid_init(blob_grid_t *g, int size);
void blob_grid_free(blob_grid_t *g); // Wipes too

// Masks what is darker, or brighter, than `ratio` of its surroundings.
void blob_grid_threshold(blob_grid_t *g, float ratio, bool bright);

// Takes `frame` with what is darker and what is brighter than its surroundings,
// up to `radius` pixels away, both made dark and smoothed, so that the shaded
// and the shining side of a dent become one. With `dark`, only what is darker
// stays, less what shines right beside it. Uses the mask.
void blob_grid_fold(blob_grid_t *g, const uint8_t *frame, int radius,
                    bool dark);

// Dents and holes that a blurred or dull photo leaves without an outline are
// still the places that differ most from what is around them. Takes the peaks
// of a folded frame, `radius` pixels apart or more, for blobs, with how much
// they stand out, up to 255, for a mass. No more than the `most` strongest, and
// with `to_grid` only those that it puts between -1.5 and `end`.
void blob_grid_find_peaks(blob_grid_t *g, int radius, int most,
                          const grid_map_t *to_grid, float end);

// Masks holes in what is masked, up to BLOB_GRID_QUEUE pixels large. Comes
// before the first erosion.
void blob_grid_fill_holes(blob_grid_t *g);

// Takes a pixel off every outline, which cuts blobs loose from each other and
// from thin lines. At least once is needed before collecting blobs.
void blob_grid_erode(blob_grid_t *g);

// Collects the connected piece of the mask at pixel `start`, which must be 1,
// and marks its pixels 2.
blob_t blob_grid_collect(blob_grid_t *g, int start);

// The mass that half of all the mass is in blobs below, so that specks, however
// many, do not count.
float blob_grid_typical_mass(const blob_grid_t *g);

// Grows a grid outwards from one blob. On success `map` takes frame positions
// relative to that blob to grid positions, where it is at the origin. Fails if
// fewer than `min_blobs` lie on the grid.
bool blob_grid_fit(const blob_grid_t *g, const blob_t *seed, int min_blobs,
                   grid_map_t *map);

void grid_map_apply(const grid_map_t *map, float x, float y, float *u,
                    float *v);
// Fits a map that takes each of `from`, grid positions, close to its place in
// `to`. It needs 5 or more, not all in a line.
bool grid_map_fit(const grid_point_t *from, const grid_point_t *to, int count,
                  grid_map_t *map);
bool grid_map_invert(const grid_map_t *map, grid_map_t *inverse);

#endif // BLOB_GRID_H
