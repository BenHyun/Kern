/*
 * Erases every sector of a card, apart from the driver so that it can be
 * tested against pretend cards.
 *
 * The card's own erase command is fast, but a card may refuse it or report
 * success without doing it. So what it left is read back at places all over
 * the card, and unless all of them are blank, the whole card is overwritten.
 */
#ifndef SD_ERASE_H
#define SD_ERASE_H

#include "sd_card.h"

#define SD_ERASE_SECTOR 512u

typedef struct {
  esp_err_t (*read)(void *ctx, void *data, uint32_t sector, uint32_t count);
  esp_err_t (*write)(void *ctx, const void *data, uint32_t sector,
                     uint32_t count);
  esp_err_t (*erase)(void *ctx, uint32_t sector, uint32_t count);
  void *ctx;
  uint32_t sectors;
  uint8_t *buffer;
  uint32_t buffer_sectors;
  uint32_t seed; /* picks the places read back */
} sd_erase_card_t;

/* ESP_OK when the card is blank, ESP_ERR_NOT_FINISHED when it was cancelled,
 * ESP_ERR_INVALID_RESPONSE when it took every write and still is not blank. */
esp_err_t sd_erase_run(const sd_erase_card_t *card,
                       sd_card_erase_progress_t *progress);

#endif
