// The 7" panel: init tables and timings from Kern (github.com/odudex/kern, MIT,
// Copyright (c) 2025 Kern Contributors) and its Guition 7" port.
#include "board.h"
#include "esp_check.h"
#include "esp_lcd_jd9165.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_ldo_regulator.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "panel";

/* Guition fits two JD9165 glasses under the same board name, each with its own
 * init sequence and timings. Both are from its JC1060P470C_I_W_Y demos, the
 * "New_Panel" and "Old_Panel" folders. */
#if CONFIG_KBD_OLD_PANEL
static const jd9165_lcd_init_cmd_t panel_init_cmds[] = {
    {0x30, (uint8_t[]){0x00}, 1, 0},
    {0xF7, (uint8_t[]){0x49, 0x61, 0x02, 0x00}, 4, 0},
    {0x30, (uint8_t[]){0x01}, 1, 0},
    {0x04, (uint8_t[]){0x0C}, 1, 0},
    {0x05, (uint8_t[]){0x00}, 1, 0},
    {0x06, (uint8_t[]){0x00}, 1, 0},
    {0x0B, (uint8_t[]){0x11}, 1, 0},
    {0x17, (uint8_t[]){0x00}, 1, 0},
    {0x20, (uint8_t[]){0x04}, 1, 0},
    {0x1F, (uint8_t[]){0x05}, 1, 0},
    {0x23, (uint8_t[]){0x00}, 1, 0},
    {0x25, (uint8_t[]){0x19}, 1, 0},
    {0x28, (uint8_t[]){0x18}, 1, 0},
    {0x29, (uint8_t[]){0x04}, 1, 0},
    {0x2A, (uint8_t[]){0x01}, 1, 0},
    {0x2B, (uint8_t[]){0x04}, 1, 0},
    {0x2C, (uint8_t[]){0x01}, 1, 0},
    {0x30, (uint8_t[]){0x02}, 1, 0},
    {0x01, (uint8_t[]){0x22}, 1, 0},
    {0x03, (uint8_t[]){0x12}, 1, 0},
    {0x04, (uint8_t[]){0x00}, 1, 0},
    {0x05, (uint8_t[]){0x64}, 1, 0},
    {0x0A, (uint8_t[]){0x08}, 1, 0},
    {0x0B,
     (uint8_t[]){0x0A, 0x1A, 0x0B, 0x0D, 0x0D, 0x11, 0x10, 0x06, 0x08, 0x1F,
                 0x1D},
     11, 0},
    {0x0C,
     (uint8_t[]){0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x0D,
     (uint8_t[]){0x16, 0x1B, 0x0B, 0x0D, 0x0D, 0x11, 0x10, 0x07, 0x09, 0x1E,
                 0x1C},
     11, 0},
    {0x0E,
     (uint8_t[]){0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x0F,
     (uint8_t[]){0x16, 0x1B, 0x0D, 0x0B, 0x0D, 0x11, 0x10, 0x1C, 0x1E, 0x09,
                 0x07},
     11, 0},
    {0x10,
     (uint8_t[]){0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x11,
     (uint8_t[]){0x0A, 0x1A, 0x0D, 0x0B, 0x0D, 0x11, 0x10, 0x1D, 0x1F, 0x08,
                 0x06},
     11, 0},
    {0x12,
     (uint8_t[]){0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x14, (uint8_t[]){0x00, 0x00, 0x11, 0x11}, 4, 0},
    {0x18, (uint8_t[]){0x99}, 1, 0},
    {0x30, (uint8_t[]){0x06}, 1, 0},
    {0x12,
     (uint8_t[]){0x36, 0x2C, 0x2E, 0x3C, 0x38, 0x35, 0x35, 0x32, 0x2E, 0x1D,
                 0x2B, 0x21, 0x16, 0x29},
     14, 0},
    {0x13,
     (uint8_t[]){0x36, 0x2C, 0x2E, 0x3C, 0x38, 0x35, 0x35, 0x32, 0x2E, 0x1D,
                 0x2B, 0x21, 0x16, 0x29},
     14, 0},
    {0x30, (uint8_t[]){0x0A}, 1, 0},
    {0x02, (uint8_t[]){0x4F}, 1, 0},
    {0x0B, (uint8_t[]){0x40}, 1, 0},
    {0x12, (uint8_t[]){0x3E}, 1, 0},
    {0x13, (uint8_t[]){0x78}, 1, 0},
    {0x30, (uint8_t[]){0x0D}, 1, 0},
    {0x0D, (uint8_t[]){0x04}, 1, 0},
    {0x10, (uint8_t[]){0x0C}, 1, 0},
    {0x11, (uint8_t[]){0x0C}, 1, 0},
    {0x12, (uint8_t[]){0x0C}, 1, 0},
    {0x13, (uint8_t[]){0x0C}, 1, 0},
    {0x30, (uint8_t[]){0x00}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0x11, (uint8_t[]){0x00}, 1, 120},
    {0x29, (uint8_t[]){0x00}, 1, 20},
};
#define PANEL_HSYNC_PULSE 20
#define PANEL_HSYNC_BACK 160
#define PANEL_VSYNC_PULSE 10
#define PANEL_VSYNC_BACK 23
#else
static const jd9165_lcd_init_cmd_t panel_init_cmds[] = {
    {0x30, (uint8_t[]){0x00}, 1, 0},
    {0xF7, (uint8_t[]){0x49, 0x61, 0x02, 0x00}, 4, 0},
    {0x30, (uint8_t[]){0x01}, 1, 0},
    {0x04, (uint8_t[]){0x0C}, 1, 0},
    {0x05, (uint8_t[]){0x08}, 1, 0},
    {0x0B, (uint8_t[]){0x11}, 1, 0},
    {0x20, (uint8_t[]){0x04}, 1, 0},
    {0x1F, (uint8_t[]){0x05}, 1, 0},
    {0x23, (uint8_t[]){0x38}, 1, 0},
    {0x28, (uint8_t[]){0x18}, 1, 0},
    {0x29, (uint8_t[]){0x29}, 1, 0},
    {0x2A, (uint8_t[]){0x01}, 1, 0},
    {0x2B, (uint8_t[]){0x29}, 1, 0},
    {0x2C, (uint8_t[]){0x01}, 1, 0},
    {0x30, (uint8_t[]){0x02}, 1, 0},
    {0x00, (uint8_t[]){0x05}, 1, 0},
    {0x01, (uint8_t[]){0x22}, 1, 0},
    {0x02, (uint8_t[]){0x08}, 1, 0},
    {0x03, (uint8_t[]){0x12}, 1, 0},
    {0x04, (uint8_t[]){0x16}, 1, 0},
    {0x05, (uint8_t[]){0x64}, 1, 0},
    {0x06, (uint8_t[]){0x00}, 1, 0},
    {0x07, (uint8_t[]){0x00}, 1, 0},
    {0x08, (uint8_t[]){0x78}, 1, 0},
    {0x09, (uint8_t[]){0x00}, 1, 0},
    {0x0A, (uint8_t[]){0x04}, 1, 0},
    {0x0B,
     (uint8_t[]){0x16, 0x17, 0x0B, 0x0D, 0x0D, 0x0D, 0x11, 0x10, 0x07, 0x07,
                 0x09},
     11, 0},
    {0x0C,
     (uint8_t[]){0x09, 0x1E, 0x1E, 0x1C, 0x1C, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x0D,
     (uint8_t[]){0x0A, 0x05, 0x0B, 0x0D, 0x0D, 0x0D, 0x11, 0x10, 0x06, 0x06,
                 0x08},
     11, 0},
    {0x0E,
     (uint8_t[]){0x08, 0x1F, 0x1F, 0x1D, 0x1D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x0F,
     (uint8_t[]){0x0A, 0x05, 0x0D, 0x0B, 0x0D, 0x0D, 0x11, 0x10, 0x1D, 0x1D,
                 0x1F},
     11, 0},
    {0x10,
     (uint8_t[]){0x1F, 0x08, 0x08, 0x06, 0x06, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x11,
     (uint8_t[]){0x16, 0x17, 0x0D, 0x0B, 0x0D, 0x0D, 0x11, 0x10, 0x1C, 0x1C,
                 0x1E},
     11, 0},
    {0x12,
     (uint8_t[]){0x1E, 0x09, 0x09, 0x07, 0x07, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
                 0x0D},
     11, 0},
    {0x13, (uint8_t[]){0x00, 0x00, 0x00, 0x00}, 4, 0},
    {0x14, (uint8_t[]){0x00, 0x00, 0x41, 0x41}, 4, 0},
    {0x15, (uint8_t[]){0x00, 0x00, 0x00, 0x00}, 4, 0},
    {0x17, (uint8_t[]){0x00}, 1, 0},
    {0x18, (uint8_t[]){0x85}, 1, 0},
    {0x19, (uint8_t[]){0x06, 0x09}, 2, 0},
    {0x1A, (uint8_t[]){0x05, 0x08}, 2, 0},
    {0x1B, (uint8_t[]){0x0A, 0x04}, 2, 0},
    {0x26, (uint8_t[]){0x00}, 1, 0},
    {0x27, (uint8_t[]){0x00}, 1, 0},
    {0x30, (uint8_t[]){0x06}, 1, 0},
    {0x12,
     (uint8_t[]){0x3F, 0x25, 0x27, 0x35, 0x1D, 0x1B, 0x1B, 0x1A, 0x18, 0x0A,
                 0x2A, 0x21, 0x19, 0x30},
     14, 0},
    {0x13,
     (uint8_t[]){0x3F, 0x26, 0x27, 0x35, 0x1E, 0x1C, 0x1C, 0x1A, 0x18, 0x0B,
                 0x2A, 0x21, 0x19, 0x30},
     14, 0},
    {0x30, (uint8_t[]){0x0A}, 1, 0},
    {0x02, (uint8_t[]){0x4F}, 1, 0},
    {0x0B, (uint8_t[]){0x40}, 1, 0},
    {0x30, (uint8_t[]){0x0D}, 1, 0},
    {0x0D, (uint8_t[]){0x04}, 1, 0},
    {0x10, (uint8_t[]){0x05}, 1, 0},
    {0x11, (uint8_t[]){0x0C}, 1, 0},
    {0x12, (uint8_t[]){0x05}, 1, 0},
    {0x13, (uint8_t[]){0x0C}, 1, 0},
    {0x30, (uint8_t[]){0x00}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0x11, (uint8_t[]){0x00}, 1, 120},
    {0x29, (uint8_t[]){0x00}, 1, 20},
};
#define PANEL_HSYNC_PULSE 24
#define PANEL_HSYNC_BACK 136
#define PANEL_VSYNC_PULSE 2
#define PANEL_VSYNC_BACK 21
#endif

static esp_lcd_panel_io_handle_t io;

// Its power stays on through a restart and in the ROM's download mode, but the
// picture's signal stops. Left lit up without one, liquid crystal takes a charge
// that shows as stains for a while. Asleep, the panel drives it no more.
void panel_sleep(void) {
  if (!io) return;
  esp_lcd_panel_io_tx_param(io, LCD_CMD_DISPOFF, NULL, 0);
  vTaskDelay(pdMS_TO_TICKS(40));
  esp_lcd_panel_io_tx_param(io, LCD_CMD_SLPIN, NULL, 0);
  vTaskDelay(pdMS_TO_TICKS(120));
}

esp_err_t panel_new(esp_lcd_panel_handle_t *panel) {
  static esp_ldo_channel_handle_t phy_power;
  const esp_ldo_channel_config_t ldo = {.chan_id = 3, .voltage_mv = 2500};
  ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo, &phy_power), TAG, "DSI PHY power");

  esp_lcd_dsi_bus_handle_t bus = NULL;
  const esp_lcd_dsi_bus_config_t bus_cfg = {
      .bus_id = 0, .num_data_lanes = 2, .lane_bit_rate_mbps = 750};
  ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &bus), TAG, "DSI bus");

  const esp_lcd_dbi_io_config_t io_cfg = {
      .virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8};
  ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(bus, &io_cfg, &io), TAG, "panel IO");

  const esp_lcd_dpi_panel_config_t dpi = {
      .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
      .dpi_clock_freq_mhz = 52,
      .virtual_channel = 0,
      .in_color_format = LCD_COLOR_FMT_RGB565,
      .num_fbs = 1,
      .video_timing = {
          .h_size = PANEL_W,
          .v_size = PANEL_H,
          .hsync_back_porch = PANEL_HSYNC_BACK,
          .hsync_pulse_width = PANEL_HSYNC_PULSE,
          .hsync_front_porch = 160,
          .vsync_back_porch = PANEL_VSYNC_BACK,
          .vsync_pulse_width = PANEL_VSYNC_PULSE,
          .vsync_front_porch = 12,
      },
  };
  jd9165_vendor_config_t vendor = {
      .init_cmds = panel_init_cmds,
      .init_cmds_size = sizeof(panel_init_cmds) / sizeof(panel_init_cmds[0]),
      .mipi_config = {.dsi_bus = bus, .dpi_config = &dpi},
  };
  const esp_lcd_panel_dev_config_t dev = {
      .bits_per_pixel = 16,
      .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
      .reset_gpio_num = PIN_PANEL_RST,
      .vendor_config = &vendor,
  };
  ESP_RETURN_ON_ERROR(esp_lcd_new_panel_jd9165(io, &dev, panel), TAG, "panel");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(*panel), TAG, "panel reset");
  return esp_lcd_panel_init(*panel);
}
