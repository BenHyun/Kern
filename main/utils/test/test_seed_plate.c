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

/* Rows must read right after `turns` turns, with few squares in doubt. */
static void test_fixture(const char *name, int rows, int turns) {
  printf("fixture %s\n", name);
  int size;
  uint8_t *gray = load(name, &size);
  bool found = seed_plate_detect(gray, size, &plate);
  CHECK(found, "no plate found");
  stbi_image_free(gray);
  if (!found)
    return;
  CHECK(plate.rows == rows, "%d rows, not %d", plate.rows, rows);

  int around = seed_plate_turns(&plate);
  CHECK(around == (rows == 12 ? 4 : 2), "%d turns", around);
  float x, y;
  seed_plate_position(&plate, 11, 0, &x, &y);
  for (int i = 0; i < turns; i++)
    seed_plate_turn(&plate);

  char path[128];
  snprintf(path, sizeof(path), "fixtures/%s.txt", name);
  FILE *file = fopen(path, "r");
  if (!file) {
    printf("cannot open %s\n", path);
    exit(1);
  }
  int doubts = 0;
  for (int r = 0; r < plate.rows; r++) {
    unsigned number;
    if (fscanf(file, "%u", &number) != 1)
      number = 9999;
    CHECK(seed_plate_number(&plate, r) == number, "row %d reads %u, is %u",
          r + 1, seed_plate_number(&plate, r), number);
    for (int c = 0; c < SEED_PLATE_BITS; c++)
      doubts += plate.uncertain[r][c];
  }
  fclose(file);
  CHECK(doubts <= 6, "%d squares in doubt", doubts);

  /* All the way round it is back where it was. */
  for (int i = turns; i < around; i++)
    seed_plate_turn(&plate);
  float u, v;
  seed_plate_position(&plate, 11, 0, &u, &v);
  CHECK(fabsf(x - u) + fabsf(y - v) < 0.1f,
        "turned from %.1f,%.1f to %.1f,%.1f", x, y, u, v);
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
  test_fixture("plate_24", 24, 0);
  test_fixture("plate_24_turned", 24, 1);
  test_fixture("plate_12_of_24", 24, 0);
  test_fixture("plate_12_side", 12, 3);
  test_fixture("plate_13_lines", 13, 0);
  test_unmarked();
  test_no_plate();
  if (failures) {
    printf("seed_plate: %d failures\n", failures);
    return 1;
  }
  puts("seed_plate: all tests passed");
  return 0;
}
