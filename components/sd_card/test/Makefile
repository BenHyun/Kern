CFLAGS = -Wall -Wextra -Werror -g -O2 -fsanitize=address,undefined \
	-fno-sanitize-recover=undefined
SIM = ../../../simulator/platform/esp_idf_stubs/include

run: test_sd_erase
	./test_sd_erase

test_sd_erase: test_sd_erase.c ../src/sd_erase.c ../src/sd_erase.h ../include/sd_card.h
	$(CC) $(CFLAGS) -I../include -I../src -I$(SIM) -o $@ test_sd_erase.c ../src/sd_erase.c

clean:
	rm -f test_sd_erase

.PHONY: run clean
