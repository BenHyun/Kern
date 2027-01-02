idf_component_register(
    SRCS "stick_fat.c" "fatfs/ff.c" "fatfs/ffunicode.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "fatfs"
)
