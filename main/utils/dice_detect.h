#ifndef DICE_DETECT_H
#define DICE_DETECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Reads the top faces of loose six-sided dice (light dice, dark pips) in one
// grayscale frame. Pure C with no ESP-IDF or LVGL dependency, so the host tests
// run exactly what the device runs.
//
// Pip counting alone is wrong for a camera that is not perfectly overhead: side
// faces show pips too, and dice touch. The detector relies on every top face
// lying in one plane instead. The fours and fives vote for how that plane is
// foreshortened, and only pip patterns that are square in it are read.

#define DICE_DETECT_MAX_DICE 128

typedef struct {
  float x, y;         // Centre of the top face, in frame pixels
  float corner[4][2]; // Top face outline, in frame pixels
  uint8_t value;      // 1..6, or 0 when added by hand and not yet set
  bool uncertain;     // Weak evidence: ask the user to look at this one
  bool checked;       // The user has compared it with the photo
} dice_detect_die_t;

typedef struct {
  dice_detect_die_t dice[DICE_DETECT_MAX_DICE];
  size_t count;
  bool too_oblique; // Top faces are foreshortened enough to confuse with sides
} dice_detect_result_t;

/**
 * Detect dice in a tightly packed 8-bit grayscale image.
 *
 * Dice come back in reading order (rows of roughly one die height, then left to
 * right). The order depends on position only, never on value, so it does not
 * reduce the entropy of the rolls.
 *
 * Allocates its working memory from the heap and wipes it before returning.
 * Returns false on bad arguments or allocation failure; finding no dice is
 * success with a count of zero.
 */
bool dice_detect(const uint8_t *gray, int width, int height,
                 dice_detect_result_t *result);

// Editing, for the review screen. Coordinates are frame pixels.

// Puts the dice back in reading order. Call after adding any.
void dice_detect_sort(dice_detect_result_t *result);

// Index of the die at a point, or -1.
int dice_detect_find(const dice_detect_result_t *result, float x, float y);

// Adds a die the detector missed, with no value, sized like its nearest
// neighbour (or default_edge pixels when it is the first). Returns its index,
// or -1 when full.
int dice_detect_add(dice_detect_result_t *result, float x, float y,
                    float default_edge);

void dice_detect_remove(dice_detect_result_t *result, size_t index);

#endif // DICE_DETECT_H
