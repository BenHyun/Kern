#pragma once
// Guition JC1060P470C_I_W_Y, from its schematic.
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#define PANEL_W 1024
#define PANEL_H 600
#define PIN_PANEL_RST 0
#define PIN_PANEL_BL 23
#define PIN_I2C_SDA 7
#define PIN_I2C_SCL 8
#define PIN_C6_EN 54
esp_err_t panel_new(esp_lcd_panel_handle_t *panel);
void panel_sleep(void);
