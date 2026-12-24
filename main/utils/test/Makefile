CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror
.PHONY: run clean
test_dice_scan: test_dice_scan.c ../dice_scan.c ../dice_scan.h ../secure_mem.h
	$(CC) $(CFLAGS) -o $@ test_dice_scan.c ../dice_scan.c
run: test_dice_scan
	./test_dice_scan
clean:
	rm -f test_dice_scan
