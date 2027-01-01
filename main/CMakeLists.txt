# IDF also runs this file in script mode, which rejects CONFIGURE_DEPENDS.
if(CMAKE_SCRIPT_MODE_FILE)
  file(GLOB_RECURSE SOURCES "*.c")
else()
  file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "*.c")
endif()
list(FILTER SOURCES EXCLUDE REGEX ".*/test/.*")

include(${CMAKE_CURRENT_LIST_DIR}/../cmake/boards.cmake)
kern_board_detect_from_kconfig()

idf_component_register(
    SRCS ${SOURCES}
    INCLUDE_DIRS .
    # Pictures of tools/guide_photos, for pages/shared/photo_guide.c, and
    # the letters of tools/fonts/korean.py, for ui/korean_font.c
    EMBED_FILES ui/assets/guide_dice.z ui/assets/guide_metal_plate.z
                ui/assets/guide_blank_plate.z ui/assets/korean_font.z
    PRIV_REQUIRES lvgl ${KERN_BOARD_TOUCH} k_quirc esp_timer ${KERN_BOARD_REQUIRES}
                  libwally-core cUR sd_card bbqr deflate_codec video spiffs
                  nvs_flash efuse esp_hw_support esp_app_format mbedtls bip138 bip377
                  esp_driver_ppa app_update bootloader_support secure_memory bsp_common
                  bus_timeout spi_flash espressif__usb stick_fat
)

# A crash must never print or store RAM: it can hold seed or signing buffers.
# Checked here so that no board, overlay or old local sdkconfig can bring it back.
if(NOT CONFIG_ESP_SYSTEM_PANIC_SILENT_REBOOT OR CONFIG_ESP_COREDUMP_ENABLE)
    message(FATAL_ERROR
        "Crash output is on. Set CONFIG_ESP_SYSTEM_PANIC_SILENT_REBOOT=y and "
        "CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=y, or delete the old sdkconfig.")
endif()

# Ignoring a warn_unused_result return is a build error, not a warning. The
# k_quirc and cUR entry points carry the attribute and report failure that way
# and nothing else.
target_compile_options(${COMPONENT_LIB} PRIVATE -Werror=unused-result
                                              -Werror=vla)

include(${CMAKE_CURRENT_LIST_DIR}/core/sb_digests.cmake)
kern_generate_sb_digests(${CMAKE_CURRENT_BINARY_DIR}/generated)
target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

if(DEFINED KERN_BOARD_WIDTH AND DEFINED KERN_BOARD_HEIGHT)
    find_program(PYTHON3_EXECUTABLE python3 REQUIRED)
    execute_process(
        COMMAND ${PYTHON3_EXECUTABLE}
                ${CMAKE_CURRENT_LIST_DIR}/../tools/ui_font_policy.py
                --width ${KERN_BOARD_WIDTH}
                --height ${KERN_BOARD_HEIGHT}
                --emit cmake-icon-defs
        OUTPUT_VARIABLE ICON_FONT_DEFINITIONS
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )
    if(ICON_FONT_DEFINITIONS)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE ${ICON_FONT_DEFINITIONS})
    endif()
endif()
