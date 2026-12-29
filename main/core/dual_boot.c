#include "dual_boot.h"

#include <sdkconfig.h>

#if CONFIG_KERN_DUAL_BOOT

#include "settings.h"
#include <esp_app_format.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <soc/lp_system_reg.h>
#include <soc/soc.h>

/* Also in Goldfish, firmware/esp32p4/main/cover.cpp. ESP-IDF and the ROM use
 * the scratch registers up to 11 (rom/rtc.h). */
#define COVER_CODE_REG LP_SYSTEM_REG_LP_STORE14_REG
#define COVER_CHECK_REG LP_SYSTEM_REG_LP_STORE15_REG
#define COVER_CHECK 0x4B474631u /* "KGF1" */

static const esp_partition_t *goldfish_slot(void) {
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                                  ESP_PARTITION_SUBTYPE_APP_OTA_2, NULL);
}

bool dual_boot_available(void) {
  const esp_partition_t *slot = goldfish_slot();
  uint8_t magic = 0;
  return slot && esp_partition_read(slot, 0, &magic, 1) == ESP_OK &&
         magic == ESP_IMAGE_HEADER_MAGIC;
}

esp_err_t dual_boot_check_goldfish(void) {
  const esp_partition_t *slot = goldfish_slot();
  if (!slot)
    return ESP_ERR_NOT_FOUND;
  esp_image_metadata_t data;
  const esp_partition_pos_t pos = {.offset = slot->address, .size = slot->size};
  return esp_image_verify(ESP_IMAGE_VERIFY, &pos, &data);
}

esp_err_t dual_boot_start_goldfish(void) {
  /* Named only now, so that a session that locks during the check doesn't leave
   * Goldfish to start without the calculator and the PIN before it. */
  esp_err_t err = esp_ota_set_boot_partition_skip_validate(goldfish_slot());
  if (err != ESP_OK)
    return err;
  uint32_t code = settings_get_cover_code();
  REG_WRITE(COVER_CODE_REG, code);
  REG_WRITE(COVER_CHECK_REG, code ^ COVER_CHECK);
  esp_restart();
}

#else

bool dual_boot_available(void) { return false; }
esp_err_t dual_boot_check_goldfish(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t dual_boot_start_goldfish(void) { return ESP_ERR_NOT_SUPPORTED; }

#endif
