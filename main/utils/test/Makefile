CC ?= gcc
CFLAGS ?= -Wall -Wextra -Werror -std=gnu11 -O1 -g
ROOT := ../../..
INCLUDES := -I$(ROOT)/main -I$(ROOT)/simulator/platform/video_sim
STB := $(ROOT)/simulator/platform/video_sim/stb_image_impl.c
TARGET := test_dice_detect

ifeq ($(SANITIZE),1)
  CFLAGS += -fno-omit-frame-pointer -fsanitize=address,undefined \
	-fno-sanitize-recover=undefined
endif

all: $(TARGET)

stb_image.o: $(STB)
	$(CC) -w -O1 $(INCLUDES) -c -o $@ $<

$(TARGET): test_dice_detect.c ../dice_detect.c ../dice_detect.h ../secure_mem.h stb_image.o
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ test_dice_detect.c ../dice_detect.c stb_image.o -lm

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET) stb_image.o

.PHONY: all run clean
