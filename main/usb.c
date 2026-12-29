// A boot-protocol HID keyboard, so that BIOS and boot loaders know it too.
#include "usb.h"
#include "class/hid/hid_device.h"
#include "esp_check.h"
#include "esp_private/usb_phy.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/usb_wrap_ll.h"
#include "soc/usb_serial_jtag_struct.h"
#include "soc/usb_wrap_struct.h"
#include "tusb.h"
#include <string.h>

static const uint8_t report_desc[] = {TUD_HID_REPORT_DESC_KEYBOARD()};
static volatile uint8_t leds;
static bool on_flashing_port;

static const tusb_desc_device_t dev = {
    .bLength = sizeof(dev), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE, .idVendor = 0x303A, .idProduct = 0x4004,
    .bcdDevice = 0x0100, .iManufacturer = 1, .iProduct = 2, .bNumConfigurations = 1};
static const tusb_desc_device_qualifier_t qual = {
    .bLength = sizeof(qual), .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER, .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE, .bNumConfigurations = 1};

#define CFG_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)
// Polled every 8 ms: bInterval is in ms at full speed, 2^(n-1) x 125 us at high speed.
#define CONFIG_DESC(interval) { \
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, CFG_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 500), \
    TUD_HID_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_KEYBOARD, sizeof(report_desc), 0x81, 8, interval)}
static const uint8_t cfg_fs[] = CONFIG_DESC(8);
static const uint8_t cfg_hs[] = CONFIG_DESC(7);
static uint8_t other[CFG_LEN];

uint8_t const *tud_descriptor_device_cb(void) { return (const uint8_t *)&dev; }
uint8_t const *tud_descriptor_device_qualifier_cb(void) { return on_flashing_port ? NULL : (const uint8_t *)&qual; }
uint8_t const *tud_descriptor_configuration_cb(uint8_t i) { return tud_speed_get() == TUSB_SPEED_HIGH ? cfg_hs : cfg_fs; }
uint8_t const *tud_descriptor_other_speed_configuration_cb(uint8_t i) {
    if (on_flashing_port) return NULL;
    memcpy(other, tud_speed_get() == TUSB_SPEED_HIGH ? cfg_fs : cfg_hs, CFG_LEN);
    other[1] = TUSB_DESC_OTHER_SPEED_CONFIG;
    return other;
}
uint16_t const *tud_descriptor_string_cb(uint8_t i, uint16_t lang) {
    static uint16_t d[32];
    static const char *const str[] = {NULL, "Guition 7", "Touch Keyboard"};
    int n = 1;
    if (i == 0) d[1] = 0x0409;
    else if (i < 3) for (n = 0; str[i][n]; n++) d[1 + n] = str[i][n];
    else return NULL;
    d[0] = TUSB_DESC_STRING << 8 | (2 * n + 2);
    return d;
}
uint8_t const *tud_hid_descriptor_report_cb(uint8_t itf) { return report_desc; }
uint16_t tud_hid_get_report_cb(uint8_t itf, uint8_t id, hid_report_type_t t, uint8_t *b, uint16_t len) { return 0; }
void tud_hid_set_report_cb(uint8_t itf, uint8_t id, hid_report_type_t t, uint8_t const *b, uint16_t len) {
    if (t == HID_REPORT_TYPE_OUTPUT && len) leds = b[0];
}

static void task(void *arg) {
    const tusb_rhport_init_t init = {.role = TUSB_ROLE_DEVICE,
                                     .speed = on_flashing_port ? TUSB_SPEED_FULL : TUSB_SPEED_HIGH};
    ESP_ERROR_CHECK(tusb_rhport_init(on_flashing_port ? 0 : 1, &init) ? ESP_OK : ESP_FAIL);
    for (;;) tud_task();
}

void usb_start(bool flashing_port) {
    on_flashing_port = flashing_port;
    static usb_phy_handle_t phy;
    const usb_phy_config_t cfg = {
        .controller = USB_PHY_CTRL_OTG,
        .target = flashing_port ? USB_PHY_TARGET_INT : USB_PHY_TARGET_UTMI,
        .otg_mode = USB_OTG_MODE_DEVICE,
        .otg_speed = flashing_port ? USB_PHY_SPEED_FULL : USB_PHY_SPEED_HIGH};
    ESP_ERROR_CHECK(usb_new_phy(&cfg, &phy));
    // That connector is on GPIO24/25, PHY 0, normally the serial and JTAG port's.
    // The setting outlives a restart, so it is made either way.
    usb_wrap_ll_phy_select(&USB_WRAP, flashing_port ? 0 : 1);
    BaseType_t ok = xTaskCreatePinnedToCore(task, "usb", 4096, NULL, 6, NULL, 1);
    ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}

bool usb_mounted(void) { return tud_mounted(); }
bool usb_caps(void) { return tud_mounted() && (leds & KEYBOARD_LED_CAPSLOCK); }

void usb_pump(void) {
    kbd_report_t r;
    if (!tud_mounted()) { kbd_drop(); return; }
    if (tud_suspended()) {
        if (kbd_next(&r)) tud_remote_wakeup();
        return;
    }
    if (tud_hid_ready() && kbd_next(&r)) tud_hid_report(0, &r, sizeof(r));
}

bool usb_flashing_port_alive(void) {
    // The host's start-of-frame packets, one each ms.
    static int64_t seen = -1000000;
    if (on_flashing_port) return false;
    if (USB_SERIAL_JTAG.int_raw.serial_jtag_sof_int_raw) {
        USB_SERIAL_JTAG.int_clr.val = 1 << 1;   // SOF
        seen = esp_timer_get_time();
    }
    return esp_timer_get_time() - seen < 500000;
}
