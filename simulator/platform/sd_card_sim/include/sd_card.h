#ifndef SD_CARD_H
#define SD_CARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SD_CARD_MOUNT_POINT "/sdcard"

esp_err_t sd_card_init(void);
esp_err_t sd_card_deinit(void);
esp_err_t sd_card_remount(void);
bool      sd_card_is_mounted(void);

esp_err_t sd_card_write_file(const char *path, const uint8_t *data, size_t len);
esp_err_t sd_card_read_file(const char *path, uint8_t **data_out, size_t *len_out);
esp_err_t sd_card_file_size(const char *path, size_t *size_out);
esp_err_t sd_card_file_exists(const char *path, bool *exists);
esp_err_t sd_card_delete_file(const char *path);

esp_err_t sd_card_list_files(const char *dir_path, char ***files_out, int *count_out);
esp_err_t sd_card_list_entries(const char *dir_path, char ***names_out,
                               bool **is_dir_out, int *count_out);
void      sd_card_free_file_list(char **files, int count);

/* The size of the card in the slot, whether or not its file system can be
 * read. Unmounts it. ESP_ERR_NOT_FOUND without a card. */
esp_err_t sd_card_capacity(uint64_t *bytes_out);

typedef enum {
  SD_CARD_ERASE_ERASING,
  SD_CARD_ERASE_CHECKING,
  SD_CARD_ERASE_OVERWRITING,
  SD_CARD_ERASE_FORMATTING,
} sd_card_erase_stage_t;

/* Written by the erase, but for cancel, and read by another task. */
typedef struct {
  volatile sd_card_erase_stage_t stage;
  volatile uint32_t done;
  volatile uint32_t total;
  volatile bool cancel;
  volatile bool erased; /* the card is blank, whatever came after */
} sd_card_erase_progress_t;

/* Erases every sector of the card, whatever is on it, and formats it with
 * FAT32. Takes seconds if the card's erase command works, and up to hours if
 * the card has to be overwritten. A cancelled erase returns
 * ESP_ERR_NOT_FINISHED and leaves the card partly erased. */
esp_err_t sd_card_erase_all(sd_card_erase_progress_t *progress);

#ifdef __cplusplus
}
#endif

#endif /* SD_CARD_H */
