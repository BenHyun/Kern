if(CONFIG_KERN_BOARD_GUITION_7)
    idf_component_register(
        SRCS "guition_7.c"
        INCLUDE_DIRS "include"
        REQUIRES driver esp_lcd esp_driver_ledc bsp_common
        PRIV_REQUIRES esp_lcd_touch_gt911 esp_lcd_jd9165
    )
else()
    idf_component_register(
        REQUIRES driver esp_lcd esp_driver_ledc bsp_common
        PRIV_REQUIRES esp_lcd_jd9165
    )
endif()
