#include "board.h"
#include "bus_timeout.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kbd.h"
#include "lvgl.h"
#include "ui.h"
#include "usb.h"

#define USE_FLASHING_PORT 0x4B424431
static RTC_NOINIT_ATTR uint32_t port_choice;   // for the next start only by a restart, not by a power-on
static esp_lcd_panel_handle_t panel;
static esp_lcd_touch_handle_t tp;
static int res_x = PANEL_W, res_y = PANEL_H;

static uint32_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void backlight(int percent) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 1023 * percent / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}
static void backlight_init(void) {
    const ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
                                   .timer_num = LEDC_TIMER_1, .freq_hz = 20000, .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    const ledc_channel_config_t c = {.gpio_num = PIN_PANEL_BL, .speed_mode = LEDC_LOW_SPEED_MODE,
                                     .channel = LEDC_CHANNEL_1, .timer_sel = LEDC_TIMER_1};
    ESP_ERROR_CHECK(ledc_channel_config(&c));
}
static void screen_off(void) { backlight(0); panel_sleep(); }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    esp_lcd_panel_draw_bitmap(panel, a->x1, a->y1, a->x2 + 1, a->y2 + 1, px);
    lv_display_flush_ready(d);
}

static void touch_init(void) {
    i2c_master_bus_handle_t i2c;
    const i2c_master_bus_config_t bus = {.i2c_port = 1, .sda_io_num = PIN_I2C_SDA, .scl_io_num = PIN_I2C_SCL,
                                         .clk_source = I2C_CLK_SRC_DEFAULT};
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus, &i2c));
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    if (i2c_master_probe(i2c, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS, 100) != ESP_OK)
        io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
    io_cfg.scl_speed_hz = 400000;
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(i2c, &io_cfg, &io));
    const esp_lcd_touch_config_t cfg = {.x_max = PANEL_W, .y_max = PANEL_H,
                                        .rst_gpio_num = GPIO_NUM_NC, .int_gpio_num = GPIO_NUM_NC};
    if (esp_lcd_touch_new_i2c_gt911(io, &cfg, &tp) != ESP_OK) { tp = NULL; return; }
    uint8_t r[4];
    if (esp_lcd_panel_io_rx_param(io, 0x8048, r, sizeof(r)) == ESP_OK) {
        int x = r[0] | r[1] << 8, y = r[2] | r[3] << 8;
        if (x && y) { res_x = x; res_y = y; }
    }
}

static int touch_read(kbd_point_t *p) {
    esp_lcd_touch_point_data_t d[KBD_MAX_TOUCH];
    uint8_t n = 0;
    if (!tp || esp_lcd_touch_read_data(tp) != ESP_OK || esp_lcd_touch_get_data(tp, d, &n, KBD_MAX_TOUCH) != ESP_OK) return 0;
    for (int i = 0; i < n; i++) p[i] = (kbd_point_t){d[i].track_id, d[i].x * PANEL_W / res_x, d[i].y * PANEL_H / res_y};
    return n;
}

static uint32_t tick(void) { return now_ms(); }

static void ui_task(void *arg) {
    bool fs = arg != NULL;
    lv_init();
    lv_tick_set_cb(tick);
    backlight_init();
    ESP_ERROR_CHECK(panel_new(&panel));
    ESP_ERROR_CHECK(esp_register_shutdown_handler(screen_off));
    size_t bytes = PANEL_W * 40 * 2;
    void *buf = heap_caps_aligned_calloc(128, 1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    ESP_ERROR_CHECK(buf ? ESP_OK : ESP_ERR_NO_MEM);
    lv_display_t *d = lv_display_create(PANEL_W, PANEL_H);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(d, flush);
    lv_display_set_buffers(d, buf, NULL, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    kbd_init();
    ui_build();
    ui_refresh(fs ? ST_WAIT_FS : ST_WAIT, false);
    lv_refr_now(d);
    backlight(70);
    touch_init();

    uint32_t bar_seen = 0, last_touch = 0;
    bool bar_down = false;
    for (;;) {
        uint32_t now = now_ms();
        ui_state_t st = usb_mounted() ? (fs ? ST_WAIT_FS : ST_READY) : fs ? ST_WAIT_FS
                      : usb_flashing_port_alive() ? ST_WRONG_PORT : ST_WAIT;
        if (now - last_touch >= 8) {
            last_touch = now;
            kbd_point_t p[KBD_MAX_TOUCH];
            int n = touch_read(p);
            for (int i = 0; i < n; i++)
                if (p[i].y < KBD_BAR) {
                    if (!bar_down && ui_bar_touch(p[i].x, p[i].y, st, now) == UI_SWITCH_PORT) {
                        port_choice = fs ? 0 : USE_FLASHING_PORT;
                        esp_restart();
                    }
                    bar_down = true;
                    bar_seen = now;
                }
            if (bar_down && now - bar_seen >= 60) bar_down = false;
            kbd_update(p, n, now);
        }
        usb_pump();
        ui_refresh(st, usb_caps());
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

void app_main(void) {
    bus_timeout_disable();
    // No Wi-Fi or Bluetooth: the ESP32-C6 is held in reset.
    const gpio_config_t c = {.pin_bit_mask = 1ULL << PIN_C6_EN, .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&c));
    gpio_set_level(PIN_C6_EN, 0);
    bool fs = esp_reset_reason() == ESP_RST_SW && port_choice == USE_FLASHING_PORT;
    port_choice = 0;
    usb_start(fs);   // before the screen: a BIOS looks for keyboards early
    BaseType_t ok = xTaskCreatePinnedToCore(ui_task, "ui", 16 * 1024, fs ? (void *)1 : NULL, 4, NULL, 0);
    ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
