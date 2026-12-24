#include "../dice_scan.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Public synthetic fixtures only: never use the fixture values as entropy.
static void pixel(uint8_t *image, unsigned side, unsigned x, unsigned y,
                  uint16_t rgb) {
  size_t p = 2 * ((size_t)y * side + x);
  image[p] = (uint8_t)rgb;
  image[p + 1] = (uint8_t)(rgb >> 8);
}

static const unsigned pip_masks[7] = {
    0, 1u << 4, (1u << 0) | (1u << 8),
    (1u << 0) | (1u << 4) | (1u << 8),
    (1u << 0) | (1u << 2) | (1u << 6) | (1u << 8),
    (1u << 0) | (1u << 2) | (1u << 4) | (1u << 6) | (1u << 8),
    (1u << 0) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 6) | (1u << 8)};

static void die(uint8_t *image, unsigned side, unsigned index, unsigned value) {
  unsigned cell = side / DICE_SCAN_COLS;
  unsigned left = (side - cell * DICE_SCAN_COLS) / 2 +
                  (index % DICE_SCAN_COLS) * cell;
  unsigned top = (side - cell * DICE_SCAN_ROWS) / 2 +
                 (index / DICE_SCAN_COLS) * cell;
  for (unsigned y = 1; y + 1 < cell; ++y)
    for (unsigned x = 1; x + 1 < cell; ++x)
      pixel(image, side, left + x, top + y, 0xffff);
  for (unsigned p = 0; p < 9; ++p) {
    if (!(pip_masks[value] & (1u << p)))
      continue;
    int cx = (int)(cell * (1 + p % 3) / 4);
    int cy = (int)(cell * (1 + p / 3) / 4);
    int r = (int)(cell * 8 / 100);
    for (int dy = -r; dy <= r; ++dy)
      for (int dx = -r; dx <= r; ++dx)
        if (dx * dx + dy * dy <= r * r)
          pixel(image, side, left + (unsigned)(cx + dx),
                top + (unsigned)(cy + dy), 0);
  }
}

static void test_size(unsigned side) {
  size_t len = 2 * (size_t)side * side;
  uint8_t *image = calloc(1, len);
  assert(image);
  char output[DICE_SCAN_COUNT + 1], expected[DICE_SCAN_COUNT + 1];
  for (unsigned i = 0; i < DICE_SCAN_COUNT; ++i) {
    unsigned val = 1 + i % 6;
    expected[i] = (char)('0' + val);
    die(image, side, i, val);
  }
  expected[DICE_SCAN_COUNT] = '\0';
  assert(dice_scan_rgb565(image, len, side, output));
  if (strcmp(output, expected))
    fprintf(stderr, "%u: expected %s got %s\n", side, expected, output);
  assert(!strcmp(output, expected));

  // One blank face should be unknown, with neighboring results unchanged.
  die(image, side, 7, 0);
  expected[7] = '?';
  assert(dice_scan_rgb565(image, len, side, output));
  assert(!strcmp(output, expected));

  // Empty (dark) cell and a clipped dark stripe are not accepted as rolls.
  unsigned cell = side / DICE_SCAN_COLS, y0 = (side - cell * DICE_SCAN_ROWS) / 2;
  unsigned left = (side - cell * DICE_SCAN_COLS) / 2;
  for (unsigned y = 0; y < cell; ++y) {
    for (unsigned x = 0; x < cell; ++x)
      pixel(image, side, left + x, y0 + y, 0);
    for (unsigned x = 0; x <= cell / 4; ++x)
      pixel(image, side, left + cell + x, y0 + y, 0);
  }
  expected[0] = expected[1] = '?';
  assert(dice_scan_rgb565(image, len, side, output));
  assert(!strcmp(output, expected));

  assert(!dice_scan_rgb565(image, len - 1, side, output));
  for (unsigned i = 0; i < DICE_SCAN_COUNT; ++i)
    assert(output[i] == '?');
  assert(!dice_scan_rgb565(NULL, len, side, output));
  assert(!dice_scan_rgb565(image, len, 0, output));
  assert(!dice_scan_rgb565(image, len, side, NULL));
  free(image);
}

int main(void) {
  test_size(320);
  test_size(480);
  test_size(600);
  test_size(720);
  test_size(800);
  puts("dice_scan: all tests passed");
  return 0;
}
