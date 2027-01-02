/*
 * What a text file or a sheet of an Excel file says, as cells of text.
 */
#ifndef STICK_SHEET_H
#define STICK_SHEET_H

#include "../utils/attributes.h"
#include "stick_status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint32_t row, column; // From 0, in rising order, row by row
  size_t text;          // Its place in the text of the sheet, ending with 0
} sheet_cell_t;

typedef struct {
  char *text; // UTF-8
  size_t text_len, text_room;
  sheet_cell_t *cells;
  size_t count, room;
} sheet_t;

/* Adds a cell of len bytes of UTF-8. Control characters become spaces. */
KERN_WARN_UNUSED_RESULT bool sheet_add(sheet_t *sheet, uint32_t row,
                                       uint32_t column, const char *text,
                                       size_t len);

/* A text file: UTF-8, UTF-16 or Korean Windows text. Each line is a row, and
 * tabs separate cells. */
KERN_WARN_UNUSED_RESULT stick_status_t sheet_from_text(sheet_t *sheet,
                                                       const uint8_t *data,
                                                       size_t len);

/* The sheet as lines to show, with " | " between cells and without empty rows.
 * Wipe and free it with sheet_free_text(). */
KERN_WARN_UNUSED_RESULT char *sheet_print(const sheet_t *sheet);
void sheet_free_text(char *text);

void sheet_wipe(sheet_t *sheet);

/* Like realloc(), without leaving a copy behind. Frees nothing on failure. */
KERN_WARN_UNUSED_RESULT void *wiping_realloc(void *old, size_t old_size,
                                             size_t size);

/* Writes a character as UTF-8, up to 4 bytes, and returns their number. */
size_t utf8_put(uint32_t c, char out[4]);

#endif // STICK_SHEET_H
