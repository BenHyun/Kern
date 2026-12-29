# USB keyboard for the Guition JC1060P470C_I_W_Y

A separate program, not part of Kern: it turns the 7" board (ESP32-P4 v3.x) into
a USB touch keyboard, for setting up a computer that has none.

![Screen](keyboard-screen.png)

Not tried on a board yet. Install `usb-keyboard-guition-7.zip` with the
[Kern web flasher](https://odudex.github.io/Kern/flash/), Custom ZIP Bundle, then
plug the computer into the other USB-C port (the high-speed one).

## Build

ESP-IDF v6.1.1. In `components/`, add `lvgl` 9.2.2, and `esp_lcd_touch` 1.2.1 and
`esp_lcd_touch_gt911` 1.2.2 from espressif/esp-bsp. `components/tusb` expects
espressif/tinyusb in `/opt/esp/tinyusb`. Then `idf.py build`.

Panel tables and drivers come from Kern (MIT, `LICENSE-kern`). The Korean font is
made from Nanum Gothic (SIL Open Font License).
