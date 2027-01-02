/*
 * The sheets of an Excel file (.xlsx), as far as text and numbers go. Dates
 * are shown as the numbers they are kept as; formulas as their last result.
 */
#ifndef STICK_XLSX_H
#define STICK_XLSX_H

#include "sheet.h"

#define XLSX_MAX_SHEETS 64
#define XLSX_MAX_NAME 128 // 31 characters, in UTF-8

typedef struct {
  const uint8_t *file; // The caller's, kept until xlsx_close()
  size_t len;
  char *strings; // The texts that the cells refer to, each ending with 0
  size_t strings_room;
  size_t *string_at;
  size_t string_count, string_room;
  struct {
    char name[XLSX_MAX_NAME];
    size_t part; // Place of its entry in the directory of the file
  } *sheets;
  size_t sheet_count;
} xlsx_t;

KERN_WARN_UNUSED_RESULT stick_status_t xlsx_open(xlsx_t *book,
                                                 const uint8_t *file,
                                                 size_t len);

KERN_WARN_UNUSED_RESULT stick_status_t xlsx_sheet(const xlsx_t *book,
                                                  size_t index, sheet_t *sheet);

void xlsx_close(xlsx_t *book);

#endif // STICK_XLSX_H
