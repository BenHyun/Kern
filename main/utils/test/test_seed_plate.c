/* The fixtures are rendered, not photographed: plates whose squares all have a
 * small dot, with larger ones as marks, seen at an angle in uneven light. Each
 * .txt lists the number of every row. They hold published test mnemonics. */
#include "stb_image.h"
#include "utils/seed_plate.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(ok, ...)                                                         \
  do {                                                                         \
    if (!(ok)) {                                                               \
      printf("  FAIL line %d: ", __LINE__);                                    \
      printf(__VA_ARGS__);                                                     \
      printf("\n");                                                            \
      failures++;                                                              \
    }                                                                          \
  } while (0)

static seed_plate_t plate;

static uint8_t *load(const char *name, int *size) {
  char path[128];
  int w, h, channels;
  snprintf(path, sizeof(path), "fixtures/%s.jpg", name);
  uint8_t *gray = stbi_load(path, &w, &h, &channels, 1);
  if (!gray || w != h) {
    printf("cannot load %s\n", path);
    exit(1);
  }
  *size = w;
  return gray;
}

static bool matches(const unsigned *numbers, int rows) {
  if (plate.rows != rows)
    return false;
  for (int r = 0; r < rows; r++)
    if (seed_plate_number(&plate, r) != numbers[r])
      return false;
  return true;
}

/* The rows must read right in just one of the readings, `turned` or not from
 * how the plate was held, with few squares in doubt. */
static void test_fixture(const char *name, bool turned, bool reversed) {
  printf("fixture %s\n", name);
  char path[128];
  snprintf(path, sizeof(path), "fixtures/%s.txt", name);
  FILE *file = fopen(path, "r");
  if (!file) {
    printf("cannot open %s\n", path);
    exit(1);
  }
  unsigned numbers[SEED_PLATE_MAX_ROWS];
  int rows = 0;
  while (rows < SEED_PLATE_MAX_ROWS && fscanf(file, "%u", &numbers[rows]) == 1)
    rows++;
  fclose(file);

  int size;
  uint8_t *gray = load(name, &size);
  bool found = seed_plate_detect(gray, size, &plate);
  CHECK(found, "no plate found");
  stbi_image_free(gray);
  if (!found)
    return;

  int right = 0;
  for (int i = 0; i < seed_plate_readings(&plate); i++) {
    seed_plate_read(&plate, i);
    if (!matches(numbers, rows))
      continue;
    right++;
    CHECK(plate.reversed == reversed, "columns the wrong way round");
    int doubts = 0;
    for (int r = 0; r < rows; r++)
      doubts += __builtin_popcount(seed_plate_doubt(&plate, r));
    CHECK(doubts <= 6, "%d squares in doubt", doubts);
    float x0, y0, x1, y1;
    seed_plate_position(&plate, 0, 0, &x0, &y0);
    seed_plate_position(&plate, 0, (float)(rows - 1), &x1, &y1);
    CHECK((y1 - y0 > fabsf(x1 - x0)) != turned, "held the wrong way up");
  }
  CHECK(right == 1, "right in %d readings", right);
}

static void test_unmarked(void) {
  puts("unmarked");
  int size;
  uint8_t *gray = load("plate_unmarked", &size);
  CHECK(seed_plate_detect(gray, size, &plate), "no plate found");
  for (int r = 0; r < plate.rows; r++)
    CHECK(seed_plate_number(&plate, r) == 0, "row %d has marks", r + 1);
  stbi_image_free(gray);
}

static void test_no_plate(void) {
  puts("no plate");
  int size;
  uint8_t *gray = load("dice_overhead", &size);
  CHECK(!seed_plate_detect(gray, size, &plate), "found among dice");
  memset(gray, 128, (size_t)size * (size_t)size);
  CHECK(!seed_plate_detect(gray, size, &plate), "found in plain gray");
  stbi_image_free(gray);

  /* Part of the plate out of view: refused, not read wrong. */
  gray = load("plate_24", &size);
  uint8_t *part = malloc((size_t)size * (size_t)size);
  memset(part, 110, (size_t)size * (size_t)size);
  memcpy(part, gray + size * size / 4, (size_t)size * (size_t)size * 3 / 4);
  CHECK(!seed_plate_detect(part, size, &plate), "found a plate cut off");
  free(part);
  stbi_image_free(gray);

  uint8_t tiny[64] = {0};
  CHECK(!seed_plate_detect(tiny, 8, &plate), "found in 8 pixels");
  CHECK(!seed_plate_detect(NULL, 800, &plate), "accepted no frame");
}

int main(void) {
  test_fixture("plate_24", false, false);
  test_fixture("plate_24_turned", true, false);
  test_fixture("plate_12_of_24", false, false);
  test_fixture("plate_12_side", true, false);
  test_fixture("plate_13_lines", false, false);
  test_fixture("plate_12_boxed", false, true);
  test_fixture("plate_12_boxed_side", true, true);
  test_fixture("plate_12_header", false, true);
  test_unmarked();
  test_no_plate();
  if (failures) {
    printf("seed_plate: %d failures\n", failures);
    return 1;
  }
  puts("seed_plate: all tests passed");
  return 0;
}
