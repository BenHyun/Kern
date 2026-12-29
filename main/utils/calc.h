/*
 * Calculator
 *
 * The arithmetic of the calculator page: one key at a time, with
 * multiplication and division before addition and subtraction.
 */

#ifndef CALC_H
#define CALC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CALC_MAX_TERMS 12
#define CALC_MAX_DIGITS 12
#define CALC_ENTRY_SIZE 24
#define CALC_TEXT_SIZE 40
#define CALC_LINE_SIZE 400

typedef struct {
  double values[CALC_MAX_TERMS]; // each followed by its operator
  char ops[CALC_MAX_TERMS];
  int count;
  char entry[CALC_ENTRY_SIZE]; // digits as typed, '-' first when negative
  bool typing;                 // entry holds something typed
  double result;               // what is shown while nothing is typed
  bool error;                  // divided by zero, or too large
} calc_t;

void calc_reset(calc_t *calc);

/* Keys: '0' to '9', '.', '+', '-', '*', '/', '=', '%', 'n' (change the sign),
 * 'C' (clear) and 'B' (backspace). Others are ignored. */
void calc_key(calc_t *calc, char key);

/* The number on the display, with thousands separators. */
void calc_text(const calc_t *calc, char *out, size_t size);

/* What is waiting for the rest of the calculation, such as "12 + 3 ×". */
void calc_line(const calc_t *calc, char *out, size_t size);

/* A whole number typed on its own, before any operator. 0 if there is none. */
uint32_t calc_plain_number(const calc_t *calc);

#endif // CALC_H
