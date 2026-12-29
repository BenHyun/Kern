/* Simulator stub for core/dual_boot.h: no second app, unless a test says so. */
#include "sim_dual_boot.h"
#include <unistd.h>

bool sim_goldfish_installed;
esp_err_t sim_goldfish_check = ESP_OK;
int sim_goldfish_starts;

bool dual_boot_available(void) { return sim_goldfish_installed; }

esp_err_t dual_boot_check_goldfish(void) {
  usleep(100 * 1000); /* it takes a moment on the device */
  return sim_goldfish_check;
}

esp_err_t dual_boot_start_goldfish(void) {
  sim_goldfish_starts++; /* the device restarts here */
  return ESP_FAIL;
}
