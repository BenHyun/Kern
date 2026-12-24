#ifndef DICE_SCAN_H
#define DICE_SCAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DICE_SCAN_COLS 10
#define DICE_SCAN_ROWS 5
#define DICE_SCAN_COUNT (DICE_SCAN_COLS * DICE_SCAN_ROWS)

// Read row-major from the centered 10 x 5 square-cell grid on a square
// RGB565 (little-endian) preview. White dice with dark pips only. Uncertain
// cells become '?'; recognition is a suggestion, never proof of randomness.
// out must hold DICE_SCAN_COUNT + 1 chars and is always NUL terminated.
bool dice_scan_rgb565(const uint8_t *rgb565, size_t len, unsigned size,
                      char out[DICE_SCAN_COUNT + 1]);

#endif
