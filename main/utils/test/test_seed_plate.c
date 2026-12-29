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

/* The first reading is of the front, held upright; the second is of the back.
 */
static void test_blank(const char *name, bool back) {
  printf("blank plate %s\n", name);
  char path[128];
  snprintf(path, sizeof(path), "fixtures/%s.txt", name);
  FILE *file = fopen(path, "r");
  unsigned numbers[12];
  for (int r = 0; r < 12; r++)
    if (!file || fscanf(file, "%u", &numbers[r]) != 1) {
      printf("cannot read %s\n", path);
      exit(1);
    }
  fclose(file);
  int size;
  uint8_t *gray = load(name, &size);
  bool found = seed_plate_detect_blank(gray, size, &plate);
  CHECK(found, "no plate found");
  if (found) {
    CHECK(seed_plate_readings(&plate) == 2, "%d readings",
          seed_plate_readings(&plate));
    seed_plate_read(&plate, back);
    CHECK(plate.mirrored == back && !plate.reversed, "wrong side");
    CHECK(matches(numbers, 12), "read wrong");
    for (int r = 0; r < 12; r++)
      CHECK(seed_plate_doubt(&plate, r) == 0, "doubts in row %d", r + 1);
  }
  stbi_image_free(gray);
}

/* Neither kind of plate is taken for the other, and nor are dice for one. */
static void test_not_blank(void) {
  puts("not blank");
  static const char *const names[] = {"plate_24", "plate_12_boxed",
                                      "plate_unmarked", "plate_13_lines",
                                      "dice_overhead"};
  int size;
  uint8_t *gray;
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    gray = load(names[i], &size);
    CHECK(!seed_plate_detect_blank(gray, size, &plate), "found in %s",
          names[i]);
    stbi_image_free(gray);
  }
  gray = load("blank_12", &size);
  CHECK(!seed_plate_detect(gray, size, &plate), "squares on a blank plate");
  /* Without its top row of guide dots */
  memset(gray, 60, (size_t)size * (size_t)size / 4);
  CHECK(!seed_plate_detect_blank(gray, size, &plate), "found a plate cut off");
  memset(gray, 128, (size_t)size * (size_t)size);
  CHECK(!seed_plate_detect_blank(gray, size, &plate), "found in plain gray");
  stbi_image_free(gray);
  uint8_t tiny[64] = {0};
  CHECK(!seed_plate_detect_blank(tiny, 8, &plate), "found in 8 pixels");
  CHECK(!seed_plate_detect_blank(NULL, 800, &plate), "accepted no frame");
}

/* Guide dots are missing: refused, until the corners are shown. */
static void test_placed(void) {
  puts("blank plate with gaps");
  static const float corners[4][2] = {
      {155, 190}, {627, 152}, {682, 626}, {190, 675}};
  static const float line[4][2] = {{100, 100}, {200, 200}, {300, 300}, {9, 9}};
  static const int top_gaps[] = {1, 4, 5, 8}, left_gaps[] = {2, 6, 7};
  FILE *file = fopen("fixtures/blank_12_gaps.txt", "r");
  unsigned numbers[12];
  for (int r = 0; r < 12; r++)
    if (!file || fscanf(file, "%u", &numbers[r]) != 1)
      exit(1);
  fclose(file);
  int size;
  uint8_t *gray = load("blank_12_gaps", &size);
  CHECK(!seed_plate_detect_blank(gray, size, &plate), "found with gaps");
  for (int off = -8; off <= 8; off += 8) {
    float near[4][2];
    for (int i = 0; i < 4; i++) {
      near[i][0] = corners[i][0] + (float)off;
      near[i][1] = corners[i][1] - (float)(i % 2 ? off : -off);
    }
    CHECK(
        seed_plate_read_blank_at(gray, size, (const float (*)[2])near, &plate),
        "not read %d pixels off", off);
    CHECK(matches(numbers, 12), "read wrong %d pixels off", off);
  }
  int missing = 0;
  for (int i = 0; i < 12; i++)
    missing += seed_plate_guide_missing(&plate, i, -1) +
               seed_plate_guide_missing(&plate, -1, i);
  CHECK(missing == 7, "%d guide dots missing", missing);
  for (int i = 0; i < 4; i++)
    CHECK(seed_plate_guide_missing(&plate, top_gaps[i], -1), "gap in the top");
  for (int i = 0; i < 3; i++)
    CHECK(seed_plate_guide_missing(&plate, -1, left_gaps[i]), "gap at left");
  CHECK(!seed_plate_read_blank_at(gray, size, line, &plate), "read a line");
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
  test_blank("blank_12", false);
  test_blank("blank_12_back", true);
  test_blank("blank_12_blurred", false);
  test_blank("blank_24_first", false);
  test_blank("blank_24_second", false);
  test_blank("blank_unmarked", false);
  test_not_blank();
  test_placed();
  if (failures) {
    printf("seed_plate: %d failures\n", failures);
    return 1;
  }
  puts("seed_plate: all tests passed");
  return 0;
}
