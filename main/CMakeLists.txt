idf_component_register(
    SRCS main.c kbd.c ui.c usb.c panel.c font_kr_20.c font_kr_26.c
    INCLUDE_DIRS "."
    PRIV_REQUIRES lvgl tusb esp_lcd esp_lcd_jd9165 esp_lcd_touch esp_lcd_touch_gt911 bus_timeout
                  esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_hal_usb esp_hw_support esp_mm esp_timer esp_psram)
if(NOT CONFIG_ESP_SYSTEM_PANIC_SILENT_REBOOT OR CONFIG_ESP_COREDUMP_ENABLE)
    message(FATAL_ERROR "Crash output is on.")
endif()
if(NOT CONFIG_ESP_CONSOLE_NONE OR NOT CONFIG_ESP_CONSOLE_SECONDARY_NONE)
    message(FATAL_ERROR "Log output is on.")
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter)
