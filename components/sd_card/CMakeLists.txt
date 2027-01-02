idf_component_register(
    SRCS "src/sd_card.c" "src/sd_erase.c"
    INCLUDE_DIRS "include"
    REQUIRES driver
    PRIV_REQUIRES esp_hw_support fatfs sdmmc vfs
)
