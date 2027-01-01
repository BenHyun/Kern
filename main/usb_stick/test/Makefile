# The library and stubs of the core tests, whose Makefile builds libwally.
CORE_TEST = ../../core/test
ROOT = ../../..
SIM = $(ROOT)/simulator/platform
FAT = $(ROOT)/components/stick_fat
DEFLATE = $(ROOT)/components/deflate_codec/src

CFLAGS = -Wall -Wextra -Werror -g -O2 -DWALLY_ABI_NO_ELEMENTS -DFF_USE_MKFS=1 -fno-builtin-free
ifeq ($(SANITIZE),1)
  CFLAGS += -fno-omit-frame-pointer -fsanitize=address,undefined \
	-fno-sanitize-recover=undefined
endif
INCLUDES = -I$(ROOT)/main -I$(FAT)/include -I$(DEFLATE) -I$(SIM)/stick_sim \
	-I$(ROOT)/components/libwally-core/upstream/include \
	-I$(ROOT)/components/libwally-core \
	-I$(ROOT)/components/secure_memory/include \
	-I$(SIM)/esp_idf_stubs/include -I$(SIM) -include mbedtls_compat.h
SRCS = test_usb_stick.c ../usb_stick.c ../bitlocker.c ../key_stretch.c \
	../sheet.c ../xlsx.c ../seed_find.c $(SIM)/stick_sim/stick_sim.c \
	$(DEFLATE)/deflate_codec.c ../../utils/utf8.c \
	../../core/crypto_utils.c ../../core/entropy_pool.c \
	$(SIM)/esp_idf_stubs/pbkdf2_sim.c $(CORE_TEST)/stubs/esp_hw_stub.c
# FatFs, as it is but for the warnings
FAT_SRCS = $(FAT)/stick_fat.c $(FAT)/fatfs/ff.c $(FAT)/fatfs/ffunicode.c
FAT_OBJS = stick_fat.o ff.o ffunicode.o
# Sees to it that no secret is left in memory that is given back
WRAP = -Wl,--wrap=free -Wl,--wrap=realloc

all: test_usb_stick

$(CORE_TEST)/libwally.a: FORCE
	$(MAKE) -C $(CORE_TEST) libwally.a

test_usb_stick: $(SRCS) $(FAT_SRCS) $(wildcard ../*.h $(SIM)/stick_sim/*.h $(FAT)/fatfs/*.h) $(CORE_TEST)/libwally.a
	$(CC) $(CFLAGS) -Wno-error -w -I$(FAT)/include -I$(FAT)/fatfs -c $(FAT_SRCS)
	$(CC) $(CFLAGS) $(INCLUDES) $(WRAP) -o $@ $(SRCS) $(FAT_OBJS) $(CORE_TEST)/libwally.a -lmbedcrypto -lz

run: test_usb_stick
	./test_usb_stick

clean:
	rm -f test_usb_stick $(FAT_OBJS)

FORCE:
.PHONY: all run clean FORCE
