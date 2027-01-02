/* Erases pretend cards: good ones, ones that lie and ones that fail. */
#include "sd_erase.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint8_t *data;
  uint32_t sectors;
  uint8_t erased_as;
  bool refuses_erase, ignores_erase, skips_erase_of_one, ignores_writes;
  uint32_t fails_write_at, cancel_after;
  uint32_t erases, writes, written;
  sd_card_erase_progress_t *progress;
} card_t;

static void count_down(card_t *card) {
  if (card->cancel_after && --card->cancel_after == 0)
    card->progress->cancel = true;
}

static esp_err_t card_read(void *ctx, void *data, uint32_t at, uint32_t n) {
  card_t *card = ctx;
  assert(n && at < card->sectors && n <= card->sectors - at);
  memcpy(data, card->data + (size_t)at * 512, (size_t)n * 512);
  return ESP_OK;
}

static esp_err_t card_write(void *ctx, const void *data, uint32_t at,
                            uint32_t n) {
  card_t *card = ctx;
  assert(n && at < card->sectors && n <= card->sectors - at);
  card->writes++;
  count_down(card);
  if (card->fails_write_at && at + n > card->fails_write_at)
    return ESP_FAIL;
  card->written += n;
  if (!card->ignores_writes)
    memcpy(card->data + (size_t)at * 512, data, (size_t)n * 512);
  return ESP_OK;
}

static esp_err_t card_erase(void *ctx, uint32_t at, uint32_t n) {
  card_t *card = ctx;
  assert(n && at < card->sectors && n <= card->sectors - at);
  card->erases++;
  count_down(card);
  if (card->refuses_erase)
    return ESP_ERR_NOT_SUPPORTED;
  if (card->ignores_erase || (card->skips_erase_of_one && card->erases == 2))
    return ESP_OK;
  memset(card->data + (size_t)at * 512, card->erased_as, (size_t)n * 512);
  return ESP_OK;
}

static esp_err_t run(card_t *card, uint32_t sectors) {
  static uint8_t buffer[256 * 512];
  static sd_card_erase_progress_t progress;
  memset(&progress, 0, sizeof(progress));
  card->sectors = sectors;
  card->data = malloc((size_t)sectors * 512);
  assert(card->data);
  for (size_t i = 0; i < (size_t)sectors * 512; i++)
    card->data[i] = (uint8_t)(i * 31 + i / 512);
  card->progress = &progress;
  sd_erase_card_t erase = {card_read, card_write, card_erase, card,
                           sectors,   buffer,     256,        12345};
  esp_err_t err = sd_erase_run(&erase, &progress);
  assert(progress.done <= progress.total);
  return err;
}

static bool blank(const card_t *card) {
  return !memcmp(card->data, card->data + 1, (size_t)card->sectors * 512 - 1);
}

#define CARD(...)                                                              \
  card_t card = {__VA_ARGS__};                                                 \
  (void)card

int main(void) {
  static const uint32_t sizes[] = {1, 255, 257, 5000, 100003, 700001};
  for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
    for (int ones = 0; ones < 2; ones++) {
      CARD(.erased_as = ones ? 0xFF : 0);
      assert(run(&card, sizes[i]) == ESP_OK && blank(&card) && !card.writes);
      free(card.data);
    }
    /* Overwritten instead, down to the last sector */
    for (int how = 0; how < 2; how++) {
      CARD(.refuses_erase = how == 0, .ignores_erase = how == 1);
      assert(run(&card, sizes[i]) == ESP_OK && blank(&card));
      assert(card.written == sizes[i] && card.data[0] == 0);
      free(card.data);
    }
  }
  {
    CARD(.skips_erase_of_one = true);
    assert(run(&card, 700001) == ESP_OK && blank(&card) && card.writes);
    free(card.data);
  }
  {
    CARD(.ignores_erase = true, .ignores_writes = true);
    assert(run(&card, 100003) == ESP_ERR_INVALID_RESPONSE);
    free(card.data);
  }
  {
    CARD(.refuses_erase = true, .fails_write_at = 60000);
    assert(run(&card, 100003) == ESP_FAIL);
    free(card.data);
  }
  {
    CARD(.cancel_after = 1);
    assert(run(&card, 700001) == ESP_ERR_NOT_FINISHED && card.erases == 1);
    free(card.data);
  }
  {
    CARD(.refuses_erase = true, .cancel_after = 10);
    assert(run(&card, 700001) == ESP_ERR_NOT_FINISHED && card.writes == 9);
    free(card.data);
  }
  puts("SD card erase: OK");
  return 0;
}
