CC ?= gcc
CFLAGS ?= -Wall -Wextra -Werror -std=gnu11 -O1 -g
ROOT := ../../..
INCLUDES := -I$(ROOT)/main -I$(ROOT)/simulator/platform/video_sim
STB := $(ROOT)/simulator/platform/video_sim/stb_image_impl.c
TARGETS := test_calc test_dice_detect test_seed_plate

ifeq ($(SANITIZE),1)
  CFLAGS += -fno-omit-frame-pointer -fsanitize=address,undefined \
	-fno-sanitize-recover=undefined
endif

all: $(TARGETS)

stb_image.o: $(STB)
	$(CC) -w -O1 $(INCLUDES) -c -o $@ $<

test_calc: test_calc.c ../calc.c ../calc.h
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ test_calc.c ../calc.c -lm

test_dice_detect: test_dice_detect.c ../dice_detect.c ../dice_detect.h ../secure_mem.h stb_image.o
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ test_dice_detect.c ../dice_detect.c stb_image.o -lm

test_seed_plate: test_seed_plate.c ../seed_plate.c ../seed_plate.h ../blob_grid.c ../blob_grid.h ../guide_dots.c ../guide_dots.h ../secure_mem.h stb_image.o
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ test_seed_plate.c ../seed_plate.c ../blob_grid.c ../guide_dots.c stb_image.o -lm

run: $(TARGETS)
	./test_calc
	./test_dice_detect
	./test_seed_plate

clean:
	rm -f $(TARGETS) stb_image.o

.PHONY: all run clean
