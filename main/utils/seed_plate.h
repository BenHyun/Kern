#ifndef SEED_PLATE_H
#define SEED_PLATE_H

#include <stdbool.h>
#include <stdint.h>

// Reads the metal plates that keep a mnemonic as numbers: one row a word, one
// column a power of two from 2048 to 1 or back, and a mark in each square that
// adds to the word's number, 1 to 2048. The squares have a small dot to begin
// with, and a mark is a clearly larger one, so marks are told by comparing all
// squares.
//
// Pure C with no ESP-IDF or LVGL dependency, so the host tests run exactly what
// the device runs.

#define SEED_PLATE_BITS 12
#define SEED_PLATE_MAX_ROWS 25 // 24 words, and one for the owner's use

typedef struct {
  // Of the current reading
  int rows;      // 12 or 24 words, plus one on plates that have a spare row
  bool reversed; // Columns go from 1 to 2048

  // As found in the frame, upright or on its left side
  int height, width; // Squares, some of which may hold labels
  bool marked[SEED_PLATE_MAX_ROWS][SEED_PLATE_BITS + 1];
  bool uncertain[SEED_PLATE_MAX_ROWS][SEED_PLATE_BITS + 1];
  float to_frame[9];                  // From (column, row) to frame pixels
  bool blank;                         // No squares, but guide dots
  uint8_t guided_turns;               // Of a blank plate, as bits
  bool mirrored;                      // Seen from the back, through its holes
  int first_turns;                    // To be most upright
  int turns, label_row, label_column; // Of the current reading
} seed_plate_t;

// Finds the plate in a square grayscale frame. Its squares must be in view, all
// of them. The frame may be turned any way. Returns false if there is no plate
// or memory.
bool seed_plate_detect(const uint8_t *gray, int size, seed_plate_t *plate);

// The same for a plate that has no squares, only dots: 13 along the top and 13
// along the left side, which all plates have, and the marks of 12 words within.
// All of the 25 must be in view. If it returns false, plate->blank says whether
// there is a guess of where the plate is, for seed_plate_position() to tell.
bool seed_plate_detect_blank(const uint8_t *gray, int size,
                             seed_plate_t *plate);

// The same once a person has shown where the plate is. `corners` are where the
// row and the column of guide dots meet, then the places at
// the other corners, along that row first, in pixels. Places that are hard to
// call are uncertain. Returns false without memory or for corners that make no
// plate.
bool seed_plate_read_blank_at(const uint8_t *gray, int size,
                              const float corners[4][2], seed_plate_t *plate);

// Which end is up, whether the columns go from 2048 to 1 or back, and whether
// the first row and column hold labels cannot be told from the squares. These
// are the ways to read them, likely ones first: the caller finds the one in
// which the words make sense. Detecting selects the first.
int seed_plate_readings(const seed_plate_t *plate);
void seed_plate_read(seed_plate_t *plate, int reading);

// 0 to 4095. A word has 1 to 2048.
uint16_t seed_plate_number(const seed_plate_t *plate, int row);
// The squares of a row that are hard to call, as the bits of its number.
uint16_t seed_plate_doubt(const seed_plate_t *plate, int row);

// Where a square's centre is in the frame, with columns from left to right.
// Fractions give the places between.
void seed_plate_position(const seed_plate_t *plate, float column, float row,
                         float *x, float *y);

// Whether a guide dot of a blank plate, in column or row -1, was not seen.
bool seed_plate_guide_missing(const seed_plate_t *plate, int column, int row);

#endif // SEED_PLATE_H
