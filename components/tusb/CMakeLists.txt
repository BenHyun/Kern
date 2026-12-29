set(t /opt/esp/tinyusb/src)   # github.com/espressif/tinyusb
idf_component_register(
    SRCS ${t}/tusb.c ${t}/common/tusb_fifo.c ${t}/device/usbd.c ${t}/class/hid/hid_device.c
         ${t}/portable/synopsys/dwc2/dcd_dwc2.c ${t}/portable/synopsys/dwc2/dwc2_common.c
    INCLUDE_DIRS "." ${t}
    PRIV_INCLUDE_DIRS ${t}/device
    REQUIRES freertos
    PRIV_REQUIRES esp_mm)
target_compile_options(${COMPONENT_LIB} PUBLIC -DCFG_TUSB_MCU=OPT_MCU_ESP32P4)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-type-limits)
