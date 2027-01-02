#include "sheet.h"
#include "../utils/secure_mem.h"
#include "../utils/utf8.h"
#include <stdlib.h>
#include <stick_fat.h>
#include <string.h>

#define MAX_TEXT (4u << 20)

void *wiping_realloc(void *old, size_t old_size, size_t size) {
  void *p = malloc(size);
  if (p && old) {
    memcpy(p, old, old_size < size ? old_size : size);
    secure_memzero(old, old_size);
    free(old);
  }
  return p;
}

size_t utf8_put(uint32_t c, char out[4]) {
  if (c < 0x80) {
    out[0] = (char)c;
    return 1;
  }
  size_t more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
  static const uint8_t first[] = {0, 0xC0, 0xE0, 0xF0};
  out[0] = (char)(first[more] | c >> (6 * more));
  for (size_t i = 1; i <= more; i++)
    out[i] = (char)(0x80 | (c >> (6 * (more - i)) & 0x3F));
  return more + 1;
}

bool sheet_add(sheet_t *s, uint32_t row, uint32_t column, const char *text,
               size_t len) {
  if (s->count == s->room) {
    size_t room = s->room ? 2 * s->room : 64;
    sheet_cell_t *grown = wiping_realloc(s->cells, s->room * sizeof(*grown),
                                         room * sizeof(*grown));
    if (!grown)
      return false;
    s->cells = grown;
    s->room = room;
  }
  if (s->text_len + len + 1 > s->text_room) {
    size_t room = 2 * s->text_room + len + 256;
    char *grown = wiping_realloc(s->text, s->text_room, room);
    if (!grown)
      return false;
    s->text = grown;
    s->text_room = room;
  }
  char *to = s->text + s->text_len;
  for (size_t i = 0; i < len; i++)
    to[i] = (uint8_t)text[i] < ' ' || text[i] == 0x7F ? ' ' : text[i];
  to[len] = '\0';
  s->cells[s->count++] =
      (sheet_cell_t){.row = row, .column = column, .text = s->text_len};
  s->text_len += len + 1;
  return true;
}

void sheet_wipe(sheet_t *s) {
  SECURE_FREE_BUFFER(s->text, s->text_room);
  SECURE_FREE_BUFFER(s->cells, s->room * sizeof(*s->cells));
  secure_memzero(s, sizeof(*s));
}

// --- Text files ----------------------------------------------------------

typedef enum { UTF8, UTF16_LE, UTF16_BE, CP949 } encoding_t;

static encoding_t encoding_of(const uint8_t *p, size_t len, size_t *skip) {
  *skip = 0;
  if (len >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
    *skip = 3;
    return UTF8;
  }
  if (len >= 2 &&
      ((p[0] == 0xFF && p[1] == 0xFE) || (p[0] == 0xFE && p[1] == 0xFF))) {
    *skip = 2;
    return p[0] == 0xFF ? UTF16_LE : UTF16_BE;
  }
  // Without the mark, UTF-16 shows by the zeros beside plain letters.
  size_t zeros[2] = {0};
  for (size_t i = 0; i < len; i++)
    zeros[i & 1] += !p[i];
  if (zeros[1] > len / 8)
    return UTF16_LE;
  if (zeros[0] > len / 8)
    return UTF16_BE;
  return utf8_is_valid(p, len, NULL) ? UTF8 : CP949;
}

// The next character, or 0xFFFD for what is none
static uint32_t next_char(encoding_t encoding, const uint8_t *p, size_t len,
                          size_t *at) {
  const uint8_t *q = p + *at;
  size_t left = len - *at;
  if (encoding == CP949) {
    size_t size = q[0] < 0x80 || left < 2 ? 1 : 2;
    uint16_t c = size == 1 ? (q[0] < 0x80 ? q[0] : 0)
                           : stick_fat_from_cp949((uint16_t)(q[0] << 8 | q[1]));
    if (size == 2 && !c)
      size = 1;
    *at += size;
    return c ? c : 0xFFFD;
  }
  if (left < 2) {
    *at = len;
    return 0xFFFD;
  }
  int low = encoding == UTF16_LE ? 0 : 1;
  uint32_t c = q[low] | (uint32_t)q[1 - low] << 8;
  *at += 2;
  if (c >> 10 == 0x36 && left >= 4) {
    uint32_t d = q[2 + low] | (uint32_t)q[3 - low] << 8;
    if (d >> 10 == 0x37) {
      *at += 2;
      return 0x10000 + ((c & 0x3FF) << 10 | (d & 0x3FF));
    }
  }
  return c >> 11 == 0x1B ? 0xFFFD : c;
}

// All of it in UTF-8. *size is what to wipe.
static char *to_utf8(const uint8_t *data, size_t len, size_t *out_len,
                     size_t *size) {
  size_t at;
  encoding_t encoding = encoding_of(data, len, &at);
  *size = encoding == UTF8 ? len + 1 : 2 * len + 4;
  char *out = malloc(*size);
  if (!out)
    return NULL;
  *out_len = 0;
  if (encoding == UTF8) {
    *out_len = len - at;
    memcpy(out, data + at, *out_len);
    if (!utf8_is_valid((uint8_t *)out, *out_len, NULL))
      for (size_t i = 0; i < *out_len; i++)
        if (out[i] & 0x80)
          out[i] = '?';
  } else {
    while (at < len)
      *out_len += utf8_put(next_char(encoding, data, len, &at), out + *out_len);
  }
  return out;
}

stick_status_t sheet_from_text(sheet_t *s, const uint8_t *data, size_t len) {
  memset(s, 0, sizeof(*s));
  size_t text_len = 0, size = 0;
  if (len > MAX_TEXT)
    return STICK_TOO_BIG;
  char *text = to_utf8(data, len, &text_len, &size);
  if (!text)
    return STICK_NO_MEMORY;
  stick_status_t status = STICK_OK;
  uint32_t row = 0, column = 0;
  for (size_t at = 0, from = 0; at <= text_len && status == STICK_OK; at++) {
    char c = at < text_len ? text[at] : '\n';
    if (c != '\n' && c != '\r' && c != '\t')
      continue;
    if (at > from && !sheet_add(s, row, column, text + from, at - from))
      status = STICK_NO_MEMORY;
    from = at + 1;
    column = c == '\t' ? column + 1 : 0;
    row += c != '\t';
  }
  SECURE_FREE_BUFFER(text, size);
  if (status != STICK_OK)
    sheet_wipe(s);
  return status;
}

char *sheet_print(const sheet_t *s) {
  // A cell is never longer shown than kept, but for what separates it.
  char *out = malloc(s->text_len + 3 * s->count + 1);
  if (!out)
    return NULL;
  size_t at = 0;
  for (size_t i = 0; i < s->count; i++) {
    const char *text = s->text + s->cells[i].text;
    if (i && s->cells[i].row != s->cells[i - 1].row) {
      out[at++] = '\n';
    } else if (i) {
      memcpy(out + at, " | ", 3);
      at += 3;
    }
    size_t len = strlen(text);
    memcpy(out + at, text, len);
    at += len;
  }
  out[at] = '\0';
  return out;
}

void sheet_free_text(char *text) { SECURE_FREE_STRING(text); }
