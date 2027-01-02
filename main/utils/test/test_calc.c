/* Keys in, display out. */
#include "utils/calc.h"
#include <stdio.h>
#include <string.h>

static int checks, failures;

static void expect(const char *keys, const char *text, const char *line,
                   uint32_t plain) {
  calc_t calc;
  calc_reset(&calc);
  for (const char *k = keys; *k; k++)
    calc_key(&calc, *k);
  char got[CALC_TEXT_SIZE], got_line[CALC_LINE_SIZE];
  calc_text(&calc, got, sizeof(got));
  calc_line(&calc, got_line, sizeof(got_line));
  checks++;
  if (strcmp(got, text) || strcmp(got_line, line) ||
      calc_plain_number(&calc) != plain) {
    failures++;
    printf("FAIL %s: \"%s\" \"%s\" %u\n", keys, got, got_line,
           (unsigned)calc_plain_number(&calc));
  }
}

int main(void) {
  expect("", "0", "", 0);
  expect("1234567", "1,234,567", "", 1234567);
  expect("2+3*4=", "14", "", 0);
  expect("2*3+4*5=", "26", "", 0);
  expect("20/4/5=", "1", "", 0);
  expect("10-2-3=", "5", "", 0);
  expect("10-6/2=", "7", "", 0);
  expect(".1+.2=", "0.3", "", 0);
  expect("0.50", "0.50", "", 0);
  expect("1..5=", "1.5", "", 0);
  expect("007", "7", "", 7);
  expect("12+3*", "3", "12 + 3 ×", 0);
  expect("12+*", "12", "12 ×", 0);
  expect("12+=", "12", "", 0);
  expect("5=", "5", "", 0);
  expect("5=+1=", "6", "", 0);
  expect("5=1234", "1,234", "", 1234);
  expect("5n", "−5", "", 0);
  expect("5nn", "5", "", 5);
  expect("5n*3=", "−15", "", 0);
  expect("n5", "5", "", 5);
  expect("12B", "1", "", 1);
  expect("1B", "0", "", 0);
  expect("5nB", "0", "", 0);
  expect("50%", "0.5", "", 0);
  expect("200*10%=", "20", "", 0);
  expect("1/0=", "Error", "", 0);
  expect("1/0=7", "7", "", 7);
  expect("1/0=+", "0", "0 +", 0);
  expect("7C", "0", "", 0);
  expect("1234.", "1,234.", "", 0);
  expect("1+1234", "1,234", "1 +", 0);
  expect("123456789", "123,456,789", "", 123456789);
  expect("1234567890", "1,234,567,890", "", 0);
  expect("1234567890123456", "123,456,789,012", "", 0);
  expect("1+1+1+1+1+1+1+1+1+1+1+1+1+1+1=", "15", "", 0);
  expect("999999999999*999999999999=", "1e+24", "", 0);

  /* Any keys at all: nothing overflows. For the sanitizer build. */
  static const char KEYS[] = "0123456789.+-*/=%nCB";
  calc_t calc;
  calc_reset(&calc);
  unsigned seed = 1;
  for (int i = 0; i < 300000; i++) {
    seed = seed * 1103515245u + 12345u;
    calc_key(&calc, KEYS[(seed >> 16) % (sizeof(KEYS) - 1)]);
    char text[CALC_TEXT_SIZE], line[CALC_LINE_SIZE];
    calc_text(&calc, text, sizeof(text));
    calc_line(&calc, line, sizeof(line));
  }
  printf("calc: %d checks, %d failures\n", checks, failures);
  return failures != 0;
}
