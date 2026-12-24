CC ?= gcc
CFLAGS ?= -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter -std=gnu11 -g
ROOT := ../../..
UR_DIR := $(ROOT)/components/cUR
UR_LIB := $(UR_DIR)/src/libur.a
INCLUDES := -I.. -I$(ROOT)/main -I$(ROOT)/components/bbqr/src \
	-I$(ROOT)/components/deflate_codec/src -I$(UR_DIR)/src
SOURCES := test_parser.c ../parser.c \
	$(ROOT)/components/bbqr/src/bbqr.c \
	$(ROOT)/components/bbqr/src/base32.c \
	$(ROOT)/components/deflate_codec/src/deflate_codec.c
TARGET := test_parser
PROGRESS_TARGET := test_progress
YUV420_TARGET := test_yuv420
FRAME_POOL_TARGET := test_frame_pool
DOT_QR_TARGET := test_dot_qr
K_QUIRC_DIR := $(ROOT)/components/k_quirc
SIM_STUBS := $(ROOT)/simulator/platform/esp_idf_stubs
# Wrapped so the tests can force an allocation failure on demand.
LDFLAGS := -Wl,--wrap=malloc

all: $(TARGET) $(PROGRESS_TARGET) $(YUV420_TARGET) $(FRAME_POOL_TARGET) $(DOT_QR_TARGET)

$(UR_LIB): $(shell find $(UR_DIR)/src -name '*.[ch]' 2>/dev/null)
	$(MAKE) -C $(UR_DIR) all

$(TARGET): $(SOURCES) ../parser.h ../../utils/attributes.h \
	$(ROOT)/components/bbqr/src/bbqr.h $(ROOT)/components/bbqr/src/base32.h \
	$(ROOT)/components/deflate_codec/src/deflate_codec.h $(UR_LIB)
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ $(SOURCES) $(UR_LIB) $(LDFLAGS) -lz -lm

$(PROGRESS_TARGET): test_progress.c ../progress.h ../parser.h ../../utils/attributes.h \
	$(SIM_STUBS)/freertos_sim.c $(shell find $(SIM_STUBS)/include -name '*.h')
	$(CC) $(CFLAGS) -I$(SIM_STUBS)/include -o $@ test_progress.c $(SIM_STUBS)/freertos_sim.c -pthread

$(YUV420_TARGET): test_yuv420.c ../yuv420.h
	$(CC) $(CFLAGS) -o $@ test_yuv420.c

$(FRAME_POOL_TARGET): test_frame_pool.c ../frame_pool.h
	$(CC) $(CFLAGS) -o $@ test_frame_pool.c

$(DOT_QR_TARGET): test_dot_qr.c dot_codes.h ../dot_qr.c ../dot_qr.h ../../utils/blob_grid.c ../../utils/blob_grid.h \
	$(wildcard $(K_QUIRC_DIR)/src/*.[ch]) $(K_QUIRC_DIR)/include/k_quirc.h
	$(CC) $(CFLAGS) -O2 -Wno-missing-field-initializers -DK_QUIRC_ADAPTIVE_THRESHOLD -DK_QUIRC_BILINEAR_THRESHOLD \
		-I.. -I$(K_QUIRC_DIR)/include -o $@ test_dot_qr.c ../dot_qr.c ../../utils/blob_grid.c $(wildcard $(K_QUIRC_DIR)/src/*.c) -lm

run: $(TARGET) $(PROGRESS_TARGET) $(YUV420_TARGET) $(FRAME_POOL_TARGET) $(DOT_QR_TARGET)
	./$(TARGET)
	./$(PROGRESS_TARGET)
	./$(YUV420_TARGET)
	./$(FRAME_POOL_TARGET)
	./$(DOT_QR_TARGET)

clean:
	rm -f $(TARGET) $(PROGRESS_TARGET) $(YUV420_TARGET) $(FRAME_POOL_TARGET) $(DOT_QR_TARGET)

.PHONY: all run clean
