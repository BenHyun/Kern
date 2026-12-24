/* The fixtures are rendered, not photographed: 50 dice each, some touching,
 * with side faces, shadows, uneven light, blur and noise. Each .txt lists "x y
 * value" per die. They are public, so never a seed. */
#include "stb_image.h"
#include "utils/dice_detect.h"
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

static dice_detect_result_t result, turned;

static uint8_t *load(const char *name, int *w, int *h) {
  char path[128];
  int channels;
  snprintf(path, sizeof(path), "fixtures/dice_%s.jpg", name);
  uint8_t *gray = stbi_load(path, w, h, &channels, 1);
  if (!gray) {
    printf("cannot load %s\n", path);
    exit(1);
  }
  return gray;
}

/* Every die must be found once, with its value, and nothing else. */
static void test_fixture(const char *name) {
  printf("fixture %s\n", name);
  int w, h;
  uint8_t *gray = load(name, &w, &h);
  CHECK(dice_detect(gray, w, h, &result), "detection failed");

  char path[128];
  snprintf(path, sizeof(path), "fixtures/dice_%s.txt", name);
  FILE *file = fopen(path, "r");
  if (!file) {
    printf("cannot open %s\n", path);
    exit(1);
  }
  float x, y;
  unsigned value, expected = 0;
  while (fscanf(file, "%f %f %u", &x, &y, &value) == 3) {
    expected++;
    int i = dice_detect_find(&result, x, y);
    CHECK(i >= 0, "die at %.0f,%.0f missed", x, y);
    if (i >= 0)
      CHECK(result.dice[i].value == value, "die at %.0f,%.0f reads %u, is %u",
            x, y, result.dice[i].value, value);
  }
  fclose(file);
  CHECK(expected == 50, "fixture lists %u dice", expected);
  CHECK(result.count == expected, "%zu dice found", result.count);

  /* The same photo upside down is the same dice. */
  for (size_t i = 0, j = (size_t)w * h - 1; i < j; i++, j--) {
    uint8_t swap = gray[i];
    gray[i] = gray[j];
    gray[j] = swap;
  }
  CHECK(dice_detect(gray, w, h, &turned), "detection failed");
  CHECK(turned.count == result.count, "%zu dice upside down", turned.count);
  for (size_t i = 0; i < result.count; i++) {
    int j = dice_detect_find(&turned, (float)(w - 1) - result.dice[i].x,
                             (float)(h - 1) - result.dice[i].y);
    CHECK(j >= 0 && turned.dice[j].value == result.dice[i].value,
          "die %zu differs upside down", i);
  }
  stbi_image_free(gray);
}

static void test_no_dice(void) {
  printf("no dice\n");
  enum { SIZE = 400 };
  uint8_t *gray = malloc(SIZE * SIZE);
  if (!gray)
    exit(1);
  memset(gray, 128, SIZE * SIZE);
  CHECK(dice_detect(gray, SIZE, SIZE, &result) && result.count == 0,
        "dice in a flat image");
  srand(1);
  for (int i = 0; i < SIZE * SIZE; i++)
    gray[i] = (uint8_t)rand();
  CHECK(dice_detect(gray, SIZE, SIZE, &result) && result.count == 0,
        "%zu dice in noise", result.count);
  CHECK(!dice_detect(NULL, SIZE, SIZE, &result), "accepted no image");
  CHECK(!dice_detect(gray, 8, SIZE, &result), "accepted a sliver");
  free(gray);
}

/* Order follows position alone: values must not move a die. */
static void test_order(void) {
  printf("reading order\n");
  int w, h;
  uint8_t *gray = load("overhead", &w, &h);
  CHECK(dice_detect(gray, w, h, &result), "detection failed");
  stbi_image_free(gray);
  turned = result;
  for (size_t i = 0; i < turned.count; i++)
    turned.dice[i].value = (uint8_t)(1 + (i * 5) % 6);
  /* Shuffle, then sort again. */
  for (size_t i = turned.count - 1; i > 0; i--) {
    size_t j = (size_t)rand() % (i + 1);
    dice_detect_die_t swap = turned.dice[i];
    turned.dice[i] = turned.dice[j];
    turned.dice[j] = swap;
  }
  dice_detect_sort(&turned);
  for (size_t i = 0; i < turned.count; i++)
    CHECK(turned.dice[i].x == result.dice[i].x &&
              turned.dice[i].y == result.dice[i].y,
          "die %zu moved", i);
}

static void test_editing(void) {
  printf("editing\n");
  memset(&result, 0, sizeof(result));
  CHECK(dice_detect_find(&result, 5, 5) == -1, "found a die in nothing");
  CHECK(dice_detect_add(&result, 100, 100, 40) == 0, "first die");
  CHECK(result.dice[0].value == 0 && result.dice[0].uncertain,
        "a new die must be open");
  CHECK(dice_detect_add(&result, 160, 100, 999) == 1, "second die");
  CHECK(fabsf(result.dice[1].corner[1][0] - 180) < 0.5f,
        "a new die takes its neighbour's size");
  CHECK(dice_detect_find(&result, 110, 95) == 0, "find the first");
  CHECK(dice_detect_find(&result, 130, 160) == -1, "between dice");
  dice_detect_remove(&result, 0);
  CHECK(result.count == 1 && result.dice[0].x == 160, "remove the first");
  dice_detect_remove(&result, 7);
  CHECK(result.count == 1, "remove out of range");
  for (int i = 1; i < DICE_DETECT_MAX_DICE; i++)
    CHECK(dice_detect_add(&result, 0, 0, 10) == i, "fill up");
  CHECK(dice_detect_add(&result, 0, 0, 10) == -1, "add past the end");
}

int main(void) {
  test_fixture("overhead");
  test_fixture("touching");
  test_fixture("tilted");
  test_no_dice();
  test_order();
  test_editing();
  if (failures) {
    printf("%d checks failed\n", failures);
    return 1;
  }
  printf("All dice detection tests passed\n");
  return 0;
}
