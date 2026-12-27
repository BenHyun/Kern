# The library and stubs of the core tests, whose Makefile builds libwally.
CORE_TEST = ../../core/test
ROOT = ../../..
SIM = $(ROOT)/simulator/platform
CARD ?= $(SIM)/ccid_sim/fake_card.c

CFLAGS = -Wall -Wextra -Werror -g -DWALLY_ABI_NO_ELEMENTS
ifeq ($(SANITIZE),1)
  CFLAGS += -O1 -fno-omit-frame-pointer -fsanitize=address,undefined \
	-fno-sanitize-recover=undefined
endif
INCLUDES = -I$(ROOT)/main -I$(SIM)/ccid_sim \
	-I$(ROOT)/components/libwally-core/upstream/include \
	-I$(ROOT)/components/libwally-core \
	-I$(ROOT)/components/secure_memory/include \
	-I$(SIM)/esp_idf_stubs/include -I$(SIM) -include mbedtls_compat.h
SRCS = test_smartcard.c ../ccid.c ../seedkeeper.c ../des.c ../card_keys.c \
	../globalplatform.c ../seedkeeper_install.c $(SIM)/ccid_sim/fake_manager.c \
	$(SIM)/ccid_sim/ccid_link_sim.c $(CARD) \
	../../core/crypto_utils.c ../../core/entropy_pool.c \
	$(SIM)/esp_idf_stubs/pbkdf2_sim.c $(CORE_TEST)/stubs/esp_hw_stub.c

all: test_smartcard

$(CORE_TEST)/libwally.a: FORCE
	$(MAKE) -C $(CORE_TEST) libwally.a

test_smartcard: $(SRCS) $(wildcard ../*.h $(SIM)/ccid_sim/*.h) $(CORE_TEST)/libwally.a
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ $(SRCS) $(CORE_TEST)/libwally.a -lmbedcrypto

run: test_smartcard
	./test_smartcard

clean:
	rm -f test_smartcard

FORCE:
.PHONY: all run clean FORCE
