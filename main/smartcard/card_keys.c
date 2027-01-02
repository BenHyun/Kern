// Reads the keys of a card from text

#include "card_keys.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

#define USUAL                                                                  \
  {0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,                             \
   0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F}

const card_keys_t card_keys_usual = {.enc = USUAL, .mac = USUAL};

static bool parse_key(const uint8_t *word, uint8_t key[CARD_KEY_SIZE]) {
  for (size_t i = 0; i < 2 * CARD_KEY_SIZE; i++) {
    int c = toupper(word[i]);
    if (!isxdigit(c))
      return false;
    uint8_t digit = (uint8_t)(c <= '9' ? c - '0' : c - 'A' + 10);
    key[i / 2] = (uint8_t)(key[i / 2] << 4 | digit);
  }
  return true;
}

static bool mentions(const uint8_t *text, size_t len, const char *what) {
  for (size_t i = 0; i + 3 <= len; i++)
    if (!strncasecmp((const char *)text + i, what, 3))
      return true;
  return false;
}

bool card_keys_read(const uint8_t *text, size_t len, card_keys_t *keys) {
  int encs = 0, macs = 0;
  size_t line = 0;
  for (size_t at = 0; at < len;) {
    if (text[at] == '\n' || text[at] == '\r') {
      line = ++at;
      continue;
    }
    size_t end = at;
    while (end < len && isalnum(text[end]))
      end++;
    uint8_t key[CARD_KEY_SIZE] = {0};
    if (end - at == 2 * CARD_KEY_SIZE && parse_key(text + at, key)) {
      bool enc = mentions(text + line, at - line, "enc");
      bool mac = mentions(text + line, at - line, "mac");
      if (enc && mac)
        return false;
      if (enc && ++encs)
        memcpy(keys->enc, key, sizeof(key));
      if (mac && ++macs)
        memcpy(keys->mac, key, sizeof(key));
      line = end; // Another key may follow on the same line
    }
    at = end > at ? end : at + 1;
  }
  return encs == 1 && macs == 1;
}
