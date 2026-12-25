// Word Grid - Words as a metal seed plate shows them: a row a word, a column a
// power of two from 2048 to 1, dots that add up to the word's number (1-2048)

#ifndef WORD_GRID_H
#define WORD_GRID_H

#include <lvgl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WORD_GRID_BITS 12
#define WORD_GRID_MAX_WORDS 24
#define WORD_GRID_PLATE_WORDS 12

typedef struct {
  uint16_t number; // The dots: 2048 is the highest bit
  uint16_t doubt;  // Squares to point out, as bits too
} word_grid_row_t;

/**
 * @brief Create the grid, in as many blocks side by side as suit its shape.
 *
 * @param rows Must outlive the grid. Call word_grid_refresh() after changes.
 * @param tapped_cb Called with the row that was tapped. May be NULL.
 */
lv_obj_t *word_grid_create(lv_obj_t *parent, const word_grid_row_t *rows,
                           size_t count, int32_t width, int32_t height,
                           void (*tapped_cb)(size_t row));
void word_grid_refresh(lv_obj_t *grid, size_t count);
// Shows the columns from 1 to 2048, as some plates have them.
void word_grid_set_reversed(lv_obj_t *grid, bool reversed);
// Shows the words of one plate of WORD_GRID_PLATE_WORDS, from row `first`, the
// way they go on a blank one: square, with dots above every column and beside
// every row that are always marked, as guides to read the others by.
void word_grid_show_blank_plate(lv_obj_t *grid, size_t first);
// Highlights a row, or none if negative.
void word_grid_select(lv_obj_t *grid, int row);

// The word with this number, or NULL if it is not from 1 to 2048.
const char *word_grid_word(uint16_t number);
// "20\n48" and so on, as embossed on the plates. `column` counts from 2048.
const char *word_grid_weight(size_t column);

#endif // WORD_GRID_H
