#include "sd_erase.h"

#include <string.h>

/* One erase command covers at most this much, so that progress is seen and
 * a cancel is soon heeded: 256 MB, or 1/256 of a larger card. */
#define ERASE_STEP_SECTORS (256u * 2048u)
#define ERASE_STEPS 256u

/* Read back whole: where the partition table and the file system's tables
 * are. Then one buffer in each of this many equal parts of the card. */
#define HEAD_SECTORS (4u * 2048u)
#define PLACES 1024u

static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }

static void start(sd_card_erase_progress_t *progress,
                  sd_card_erase_stage_t stage, uint32_t total) {
  progress->done = 0;
  progress->total = total;
  progress->stage = stage;
}

/* Erased flash reads as all zeros or all ones, by the card's choice. */
static bool is_blank(const uint8_t *data, size_t len) {
  return (data[0] == 0x00 || data[0] == 0xFF) &&
         memcmp(data, data + 1, len - 1) == 0;
}

static esp_err_t check_at(const sd_erase_card_t *card, uint32_t sector,
                          uint32_t count, bool *blank) {
  /* A read that quietly does nothing must not pass for a blank sector */
  memset(card->buffer, 0xA5, count * SD_ERASE_SECTOR);
  esp_err_t err = card->read(card->ctx, card->buffer, sector, count);
  if (err == ESP_OK)
    *blank = is_blank(card->buffer, count * SD_ERASE_SECTOR);
  memset(card->buffer, 0, count * SD_ERASE_SECTOR);
  return err;
}

static esp_err_t check(const sd_erase_card_t *card,
                       sd_card_erase_progress_t *progress, bool *blank) {
  uint32_t head = least(HEAD_SECTORS, card->sectors);
  uint32_t part = card->sectors / PLACES;
  uint32_t random = card->seed | 1;
  *blank = true;
  start(progress, SD_CARD_ERASE_CHECKING, PLACES);

  for (uint32_t at = 0; at < head && *blank; at += card->buffer_sectors) {
    if (progress->cancel)
      return ESP_ERR_NOT_FINISHED;
    esp_err_t err =
        check_at(card, at, least(card->buffer_sectors, head - at), blank);
    if (err != ESP_OK)
      return err;
  }
  for (uint32_t i = 0; i < PLACES && *blank; i++) {
    if (progress->cancel)
      return ESP_ERR_NOT_FINISHED;
    random ^= random << 13;
    random ^= random >> 17;
    random ^= random << 5;
    uint32_t at = part * i + (part ? random % part : 0);
    /* The last place is the card's end, where a backup table may be */
    if (i == PLACES - 1 || card->sectors - at < card->buffer_sectors)
      at = card->sectors - least(card->buffer_sectors, card->sectors);
    esp_err_t err = check_at(
        card, at, least(card->buffer_sectors, card->sectors - at), blank);
    if (err != ESP_OK)
      return err;
    progress->done = i + 1;
  }
  return ESP_OK;
}

static esp_err_t erase(const sd_erase_card_t *card,
                       sd_card_erase_progress_t *progress) {
  uint32_t step = card->sectors / ERASE_STEPS;
  if (step < ERASE_STEP_SECTORS)
    step = ERASE_STEP_SECTORS;
  start(progress, SD_CARD_ERASE_ERASING, card->sectors);
  for (uint32_t at = 0, count; at < card->sectors; at += count) {
    if (progress->cancel)
      return ESP_ERR_NOT_FINISHED;
    count = least(step, card->sectors - at);
    esp_err_t err = card->erase(card->ctx, at, count);
    if (err != ESP_OK)
      return err;
    progress->done = at + count;
  }
  return ESP_OK;
}

static esp_err_t overwrite(const sd_erase_card_t *card,
                           sd_card_erase_progress_t *progress) {
  memset(card->buffer, 0, card->buffer_sectors * SD_ERASE_SECTOR);
  start(progress, SD_CARD_ERASE_OVERWRITING, card->sectors);
  for (uint32_t at = 0, count; at < card->sectors; at += count) {
    if (progress->cancel)
      return ESP_ERR_NOT_FINISHED;
    count = least(card->buffer_sectors, card->sectors - at);
    esp_err_t err = card->write(card->ctx, card->buffer, at, count);
    if (err != ESP_OK)
      return err;
    progress->done = at + count;
  }
  return ESP_OK;
}

esp_err_t sd_erase_run(const sd_erase_card_t *card,
                       sd_card_erase_progress_t *progress) {
  if (!card->sectors || !card->buffer || !card->buffer_sectors)
    return ESP_ERR_INVALID_ARG;

  bool blank = false;
  esp_err_t err = erase(card, progress);
  if (err == ESP_OK)
    err = check(card, progress, &blank);
  if (err == ESP_ERR_NOT_FINISHED || (err == ESP_OK && blank))
    return err;

  err = overwrite(card, progress);
  if (err == ESP_OK)
    err = check(card, progress, &blank);
  if (err == ESP_OK && !blank)
    err = ESP_ERR_INVALID_RESPONSE;
  return err;
}
