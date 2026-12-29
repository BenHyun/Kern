/*
 * SPDX-FileCopyrightText: 2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * JD9165 MIPI-DSI panel driver, for the Guition JC1060P470C_I_W_Y.
 *
 * Adapted from the esp_lcd_jd9165 copy in Guition's demos
 * (github.com/guitionofficial/P4-series):
 *   - `rgb_ele_order` in place of `color_space`, for ESP-IDF >= 6.0
 *   - no built-in init sequence: the BSP passes the one for its glass
 *   - the panel ID, which was read and not used, is not read
 */

#include "soc/soc_caps.h"

#if SOC_MIPI_DSI_SUPPORTED
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_lcd_jd9165.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

typedef struct {
  esp_lcd_panel_io_handle_t io;
  int reset_gpio_num;
  uint8_t madctl_val;
  const jd9165_lcd_init_cmd_t *init_cmds;
  uint16_t init_cmds_size;
  struct {
    unsigned int reset_level : 1;
  } flags;
  esp_err_t (*del)(esp_lcd_panel_t *panel);
  esp_err_t (*init)(esp_lcd_panel_t *panel);
} jd9165_panel_t;

static const char *TAG = "jd9165";

static esp_err_t panel_jd9165_del(esp_lcd_panel_t *panel);
static esp_err_t panel_jd9165_init(esp_lcd_panel_t *panel);
static esp_err_t panel_jd9165_reset(esp_lcd_panel_t *panel);
static esp_err_t panel_jd9165_invert_color(esp_lcd_panel_t *panel,
                                           bool invert_color_data);
static esp_err_t panel_jd9165_disp_on_off(esp_lcd_panel_t *panel, bool on_off);

esp_err_t
esp_lcd_new_panel_jd9165(const esp_lcd_panel_io_handle_t io,
                         const esp_lcd_panel_dev_config_t *panel_dev_config,
                         esp_lcd_panel_handle_t *ret_panel) {
  ESP_RETURN_ON_FALSE(io && panel_dev_config && ret_panel, ESP_ERR_INVALID_ARG,
                      TAG, "invalid arguments");
  jd9165_vendor_config_t *vendor_config =
      (jd9165_vendor_config_t *)panel_dev_config->vendor_config;
  ESP_RETURN_ON_FALSE(vendor_config && vendor_config->init_cmds &&
                          vendor_config->mipi_config.dpi_config &&
                          vendor_config->mipi_config.dsi_bus,
                      ESP_ERR_INVALID_ARG, TAG, "invalid vendor config");

  esp_err_t ret = ESP_OK;
  jd9165_panel_t *jd9165 = (jd9165_panel_t *)calloc(1, sizeof(jd9165_panel_t));
  ESP_RETURN_ON_FALSE(jd9165, ESP_ERR_NO_MEM, TAG, "no mem for jd9165 panel");

  if (panel_dev_config->reset_gpio_num >= 0) {
    gpio_config_t io_conf = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << panel_dev_config->reset_gpio_num,
    };
    ESP_GOTO_ON_ERROR(gpio_config(&io_conf), err, TAG,
                      "configure GPIO for RST line failed");
  }

  switch (panel_dev_config->rgb_ele_order) {
  case LCD_RGB_ELEMENT_ORDER_RGB:
    jd9165->madctl_val = 0;
    break;
  case LCD_RGB_ELEMENT_ORDER_BGR:
    jd9165->madctl_val |= LCD_CMD_BGR_BIT;
    break;
  default:
    ESP_GOTO_ON_FALSE(false, ESP_ERR_NOT_SUPPORTED, err, TAG,
                      "unsupported color space");
    break;
  }

  jd9165->io = io;
  jd9165->init_cmds = vendor_config->init_cmds;
  jd9165->init_cmds_size = vendor_config->init_cmds_size;
  jd9165->reset_gpio_num = panel_dev_config->reset_gpio_num;
  jd9165->flags.reset_level = panel_dev_config->flags.reset_active_high;

  esp_lcd_panel_handle_t panel_handle = NULL;
  ESP_GOTO_ON_ERROR(esp_lcd_new_panel_dpi(vendor_config->mipi_config.dsi_bus,
                                          vendor_config->mipi_config.dpi_config,
                                          &panel_handle),
                    err, TAG, "create MIPI DPI panel failed");

  jd9165->del = panel_handle->del;
  jd9165->init = panel_handle->init;
  panel_handle->del = panel_jd9165_del;
  panel_handle->init = panel_jd9165_init;
  panel_handle->reset = panel_jd9165_reset;
  panel_handle->invert_color = panel_jd9165_invert_color;
  panel_handle->disp_on_off = panel_jd9165_disp_on_off;
  panel_handle->user_data = jd9165;
  *ret_panel = panel_handle;

  return ESP_OK;

err:
  if (jd9165) {
    if (panel_dev_config->reset_gpio_num >= 0) {
      gpio_reset_pin(panel_dev_config->reset_gpio_num);
    }
    free(jd9165);
  }
  return ret;
}

static esp_err_t panel_jd9165_del(esp_lcd_panel_t *panel) {
  jd9165_panel_t *jd9165 = (jd9165_panel_t *)panel->user_data;
  if (jd9165->reset_gpio_num >= 0) {
    gpio_reset_pin(jd9165->reset_gpio_num);
  }
  jd9165->del(panel);
  free(jd9165);
  return ESP_OK;
}

static esp_err_t panel_jd9165_init(esp_lcd_panel_t *panel) {
  jd9165_panel_t *jd9165 = (jd9165_panel_t *)panel->user_data;
  esp_lcd_panel_io_handle_t io = jd9165->io;

  ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_MADCTL,
                                                (uint8_t[]){jd9165->madctl_val},
                                                1),
                      TAG, "MADCTL failed");

  for (int i = 0; i < jd9165->init_cmds_size; i++) {
    const jd9165_lcd_init_cmd_t *cmd = &jd9165->init_cmds[i];
    ESP_RETURN_ON_ERROR(
        esp_lcd_panel_io_tx_param(io, cmd->cmd, cmd->data, cmd->data_bytes),
        TAG, "send init command failed");
    vTaskDelay(pdMS_TO_TICKS(cmd->delay_ms));
  }

  ESP_RETURN_ON_ERROR(jd9165->init(panel), TAG, "init MIPI DPI panel failed");
  return ESP_OK;
}

static esp_err_t panel_jd9165_reset(esp_lcd_panel_t *panel) {
  jd9165_panel_t *jd9165 = (jd9165_panel_t *)panel->user_data;
  esp_lcd_panel_io_handle_t io = jd9165->io;

  if (jd9165->reset_gpio_num >= 0) {
    gpio_set_level(jd9165->reset_gpio_num, !jd9165->flags.reset_level);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(jd9165->reset_gpio_num, jd9165->flags.reset_level);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(jd9165->reset_gpio_num, !jd9165->flags.reset_level);
    vTaskDelay(pdMS_TO_TICKS(120));
  } else if (io) {
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_SWRESET, NULL, 0),
                        TAG, "SWRESET failed");
    vTaskDelay(pdMS_TO_TICKS(120));
  }
  return ESP_OK;
}

static esp_err_t panel_jd9165_invert_color(esp_lcd_panel_t *panel,
                                           bool invert_color_data) {
  jd9165_panel_t *jd9165 = (jd9165_panel_t *)panel->user_data;
  ESP_RETURN_ON_FALSE(jd9165->io, ESP_ERR_INVALID_STATE, TAG,
                      "invalid panel IO");
  uint8_t command = invert_color_data ? LCD_CMD_INVON : LCD_CMD_INVOFF;
  ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(jd9165->io, command, NULL, 0),
                      TAG, "send command failed");
  return ESP_OK;
}

static esp_err_t panel_jd9165_disp_on_off(esp_lcd_panel_t *panel, bool on_off) {
  jd9165_panel_t *jd9165 = (jd9165_panel_t *)panel->user_data;
  int command = on_off ? LCD_CMD_DISPON : LCD_CMD_DISPOFF;
  ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(jd9165->io, command, NULL, 0),
                      TAG, "send command failed");
  return ESP_OK;
}

#endif /* SOC_MIPI_DSI_SUPPORTED */
