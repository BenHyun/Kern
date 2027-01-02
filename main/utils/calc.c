#include "calc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_VALUE 1e100

void calc_reset(calc_t *calc) { memset(calc, 0, sizeof(*calc)); }

static double entry_value(const calc_t *calc) {
  return calc->typing ? strtod(calc->entry, NULL) : calc->result;
}

static double evaluate(const calc_t *calc, double last) {
  double sum = 0;
  double term = 0;
  char op = '+';
  for (int i = 0; i <= calc->count; i++) {
    double value = i < calc->count ? calc->values[i] : last;
    if (op == '*') {
      term *= value;
    } else if (op == '/') {
      term = value != 0 ? term / value : NAN;
    } else {
      sum += term;
      term = op == '-' ? -value : value;
    }
    op = i < calc->count ? calc->ops[i] : 0;
  }
  return sum + term;
}

static void show_result(calc_t *calc, double value) {
  calc->typing = false;
  calc->entry[0] = '\0';
  calc->count = 0;
  calc->error = !isfinite(value) || fabs(value) > MAX_VALUE;
  calc->result = calc->error ? 0 : value;
}

static int digits_typed(const calc_t *calc) {
  int digits = 0;
  for (const char *c = calc->entry; *c; c++)
    digits += *c >= '0' && *c <= '9';
  return digits;
}

static void type_key(calc_t *calc, char key) {
  if (!calc->typing) {
    calc->typing = true;
    strcpy(calc->entry, "0");
  }
  size_t len = strlen(calc->entry);
  if (key == '.') {
    if (strchr(calc->entry, '.'))
      return;
  } else {
    if (digits_typed(calc) >= CALC_MAX_DIGITS)
      return;
    // The digit takes the place of a lone 0
    if (!strcmp(calc->entry, "0") || !strcmp(calc->entry, "-0"))
      len--;
  }
  calc->entry[len] = key;
  calc->entry[len + 1] = '\0';
}

static void operator_key(calc_t *calc, char key) {
  // A second operator in a row replaces the first
  if (!calc->typing && calc->count > 0) {
    calc->ops[calc->count - 1] = key;
    return;
  }
  double value = entry_value(calc);
  if (calc->count == CALC_MAX_TERMS) {
    show_result(calc, evaluate(calc, value));
    if (calc->error)
      return;
    value = calc->result;
  }
  calc->values[calc->count] = value;
  calc->ops[calc->count++] = key;
  calc->typing = false;
  calc->entry[0] = '\0';
  calc->result = value;
}

static void equals_key(calc_t *calc) {
  double last = entry_value(calc);
  if (!calc->typing && calc->count > 0) // nothing after the last operator
    last = calc->values[--calc->count];
  show_result(calc, evaluate(calc, last));
}

static void sign_key(calc_t *calc) {
  if (!calc->typing) {
    if (calc->count == 0)
      calc->result = -calc->result;
    return;
  }
  size_t len = strlen(calc->entry);
  if (calc->entry[0] == '-') {
    memmove(calc->entry, calc->entry + 1, len);
  } else {
    memmove(calc->entry + 1, calc->entry, len + 1);
    calc->entry[0] = '-';
  }
}

static void backspace_key(calc_t *calc) {
  if (!calc->typing)
    return;
  size_t len = strlen(calc->entry);
  calc->entry[--len] = '\0';
  if (len == 0 || !strcmp(calc->entry, "-"))
    strcpy(calc->entry, "0");
}

static void percent_key(calc_t *calc) {
  if (!calc->typing && calc->count > 0)
    return;
  double value = entry_value(calc) / 100;
  snprintf(calc->entry, sizeof(calc->entry), "%.12g", value);
  calc->typing = true;
}

void calc_key(calc_t *calc, char key) {
  if (key == 'C' || calc->error)
    calc_reset(calc);
  if ((key >= '0' && key <= '9') || key == '.')
    type_key(calc, key);
  else if (key == '+' || key == '-' || key == '*' || key == '/')
    operator_key(calc, key);
  else if (key == '=')
    equals_key(calc);
  else if (key == 'n')
    sign_key(calc);
  else if (key == 'B')
    backspace_key(calc);
  else if (key == '%')
    percent_key(calc);
}

/* "-1234.50" to "−1,234.50": separators, and a real minus sign. */
static void group_digits(const char *number, char *out, size_t size) {
  size_t used = 0;
  out[0] = '\0';
  if (*number == '-') {
    used = (size_t)snprintf(out, size, "\u2212");
    number++;
  }
  size_t whole = strspn(number, "0123456789");
  for (size_t i = 0; number[i] && used + 2 < size; i++) {
    if (i > 0 && i < whole && (whole - i) % 3 == 0)
      out[used++] = ',';
    out[used++] = number[i];
  }
  out[used < size ? used : size - 1] = '\0';
}

static void format_value(double value, char *out, size_t size) {
  char number[CALC_TEXT_SIZE];
  // Whatever adding decimals such as 0.1 leaves behind is not shown
  snprintf(number, sizeof(number), "%.10g", value == 0 ? 0 : value);
  group_digits(number, out, size);
}

void calc_text(const calc_t *calc, char *out, size_t size) {
  if (calc->error)
    snprintf(out, size, "Error");
  else if (calc->typing)
    group_digits(calc->entry, out, size);
  else
    format_value(calc->result, out, size);
}

void calc_line(const calc_t *calc, char *out, size_t size) {
  size_t used = 0;
  out[0] = '\0';
  for (int i = 0; i < calc->count && used < size; i++) {
    char number[CALC_TEXT_SIZE];
    format_value(calc->values[i], number, sizeof(number));
    const char *op = calc->ops[i] == '*'   ? "\u00d7"
                     : calc->ops[i] == '/' ? "\u00f7"
                     : calc->ops[i] == '-' ? "\u2212"
                                           : "+";
    used += (size_t)snprintf(out + used, size - used, "%s%s %s", i ? " " : "",
                             number, op);
  }
}

uint32_t calc_plain_number(const calc_t *calc) {
  if (!calc->typing || calc->count > 0 || strlen(calc->entry) > 9 ||
      calc->entry[strspn(calc->entry, "0123456789")])
    return 0;
  return (uint32_t)strtoul(calc->entry, NULL, 10);
}
