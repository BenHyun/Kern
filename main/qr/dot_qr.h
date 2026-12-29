#ifndef DOT_QR_H
#define DOT_QR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Reads the QR codes people make by hand as one dot per module: a SeedQR marked
// with a pen, or punched. The gaps between the dots break the solid finder
// patterns that a QR decoder looks for, so the dots are located one at a time,
// fitted to a grid, and drawn again as a clean code for the decoder.
//
// A dent in metal is half dark and half shining, so it is found by how much it
// stands out from the metal, whichever way. Each call tries one way of looking;
// a code may take several frames.
//
// Covers versions 1 to 3 (21, 25 and 29 modules), which hold every SeedQR. Pure
// C with no ESP-IDF or LVGL dependency, so the host tests run exactly what the
// device runs.

typedef struct dot_qr dot_qr_t;

// For square frames of this many pixels a side. NULL if out of memory.
dot_qr_t *dot_qr_new(int size);

// Wipes and frees.
void dot_qr_free(dot_qr_t *d);

// The luma of the frame to read, size x size, for the caller to fill.
uint8_t *dot_qr_frame(dot_qr_t *d);

// Looks for a dotted code in the frame, a little differently each time: call it
// for several frames before giving up. If its three finder patterns are there,
// draws it upright into `out` (size x size, dark on light) and returns true.
// Nothing is checked beyond those patterns: error correction is the decoder's.
bool dot_qr_redraw(dot_qr_t *d, uint8_t *out);

#endif // DOT_QR_H
