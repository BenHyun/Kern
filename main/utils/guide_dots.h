#ifndef GUIDE_DOTS_H
#define GUIDE_DOTS_H

#include "blob_grid.h"
#include <stdbool.h>

// Finds the guide dots of a plate that has no squares: GUIDE_DOTS_SIDE evenly
// spaced ones along the top, and as many along the left side, with the corner
// in common. The other dots of the plate lie on the grid that these two rows
// span, but only where a mark is needed, so they are no help in finding it.
// Made by hand, all of them are somewhat off their places.
//
// Pure C with no ESP-IDF or LVGL dependency.

#define GUIDE_DOTS_SIDE 13

// Looks among the blobs of `g`. On success `to_frame` takes (column, row),
// from (0, 0) at the corner to (12, 12), to frame pixels as a homogeneous
// matrix. Which of the two rows is the top one cannot be told: columns go
// right and rows down once the corner is held at the top left.
bool guide_dots_find(const blob_grid_t *g, float to_frame[9]);

#endif // GUIDE_DOTS_H
