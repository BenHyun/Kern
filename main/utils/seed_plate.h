#ifndef SEED_PLATE_H
#define SEED_PLATE_H

#include <stdbool.h>
#include <stdint.h>

// Reads the metal plates that keep a mnemonic as numbers: one row a word, one
// column a power of two from 2048 to 1, and a mark in each square that adds to
// the word's number, 1 to 2048. The squares have a small dot to begin with, and
// a mark is a clearly larger one, so marks are told by comparing all squares.
//
// Pure C with no ESP-IDF or LVGL dependency, so the host tests run exactly what
// the device runs.

#define SEED_PLATE_BITS 12
#define SEED_PLATE_MAX_ROWS 25 // 24 words, and one for the owner's use

typedef struct {
  int rows; // 12 or 24 words, plus one on plates that have a spare row
  bool marked[SEED_PLATE_MAX_ROWS][SEED_PLATE_BITS];
  bool uncertain[SEED_PLATE_MAX_ROWS][SEED_PLATE_BITS];
  // From (column, row) to frame pixels
  float to_frame[9];
} seed_plate_t;

// Finds the plate in a square grayscale frame. Its squares must be in view, all
// of them. The frame may be turned any way. Which end is up cannot be seen from
// the squares: the plate is read the way it is most upright in the frame, and
// the caller tries seed_plate_turn() until the words make sense. Returns false
// if there is no plate or memory.
bool seed_plate_detect(const uint8_t *gray, int size, seed_plate_t *plate);

// Reads the plate the other way up. After two turns, or four for a plate as
// wide as it is high, it is back as it was.
void seed_plate_turn(seed_plate_t *plate);
int seed_plate_turns(const seed_plate_t *plate);

// 0 to 4095. A word has 1 to 2048.
uint16_t seed_plate_number(const seed_plate_t *plate, int row);

// Where a square's centre is in the frame. Fractions give the places between.
void seed_plate_position(const seed_plate_t *plate, float column, float row,
                         float *x, float *y);

#endif // SEED_PLATE_H
