#include "seed_find.h"
#include "../utils/secure_mem.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wally_bip39.h>

#define MAX_WORD 8
#define MAX_WORDS 24
#define MAX_MNEMONIC (MAX_WORDS * (MAX_WORD + 1))

// What lies between a word and the one before it
enum { NOTHING, CELL, LINE, OTHER_TEXT };

typedef struct {
  size_t at; // Its place in the text of the sheet
  uint16_t index;
  uint16_t number; // Right before it, or 0
  uint8_t gap;
} word_t;

typedef struct {
  word_t *words;
  size_t count;
  uint16_t number;
  uint8_t gap;
  const char *text;
  struct words *list;
  bool *used; // By place in the text
  seed_find_t *found;
} finder_t;

// The ways to tell which words belong together, the surest first. Words that
// one of them has used are left out by the next ones: a checksum of 4 bits
// alone fits too many wrong choices.
typedef enum { NUMBERED, WHOLE, LINES, CELLS, WAYS } way_t;

static const size_t lengths[] = {24, 21, 18, 15, 12};

static int index_of(const struct words *list, const char *text, size_t len) {
  char word[MAX_WORD + 1];
  if (len < 3 || len > MAX_WORD)
    return -1;
  for (size_t i = 0; i < len; i++)
    word[i] = (char)(text[i] | 0x20);
  word[len] = '\0';
  size_t low = 0, high = BIP39_WORDLIST_LEN;
  int index = -1;
  while (low < high && index < 0) {
    size_t middle = (low + high) / 2;
    int order = strcmp(word, bip39_get_word_by_index(list, middle));
    if (!order)
      index = (int)middle;
    else if (order < 0)
      high = middle;
    else
      low = middle + 1;
  }
  secure_memzero(word, sizeof(word));
  return index;
}

// Keeps these words if they are a mnemonic. False if they are none.
static bool keep(finder_t *f, const word_t *words, size_t count) {
  char text[MAX_MNEMONIC];
  size_t at = 0;
  for (size_t i = 0; i < count; i++) {
    const char *word = bip39_get_word_by_index(f->list, words[i].index);
    size_t len = strlen(word);
    memcpy(text + at, word, len);
    at += len;
    text[at++] = i + 1 < count ? ' ' : '\0';
  }
  bool good = bip39_mnemonic_validate(f->list, text) == WALLY_OK;
  for (size_t i = 0; i < count && good; i++)
    f->used[words[i].at] = true;
  bool have = f->found->count == SEED_FIND_MAX;
  for (size_t i = 0; i < f->found->count; i++)
    have = have || !strcmp(f->found->mnemonics[i], text);
  if (good && !have) {
    char *copy = malloc(at);
    if (copy) {
      memcpy(copy, text, at);
      f->found->mnemonics[f->found->count++] = copy;
    }
  }
  secure_memzero(text, sizeof(text));
  return good;
}

static bool is_numbered(const finder_t *f, size_t at, size_t len) {
  const word_t *w = f->words + at;
  uint32_t seen = 0;
  for (size_t i = 0; i < len; i++)
    if (w[i].number >= 1 && w[i].number <= len)
      seen |= 1u << (w[i].number - 1);
  bool goes_on = at + len < f->count && w[len].gap != OTHER_TEXT &&
                 w[len].number == len + 1;
  return seen == (1u << len) - 1 && !goes_on;
}

static bool belongs(const finder_t *f, way_t way, size_t at, size_t len) {
  const word_t *w = f->words + at;
  uint8_t before = w[0].gap, inside = NOTHING;
  uint8_t after = at + len < f->count ? w[len].gap : OTHER_TEXT;
  for (size_t i = 0; i < len; i++) {
    if (i && w[i].gap > inside)
      inside = w[i].gap;
    if (f->used[w[i].at])
      return false;
  }
  uint8_t ends = before < after ? before : after;
  if (inside == OTHER_TEXT)
    return false;
  switch (way) {
  case NUMBERED:
    return is_numbered(f, at, len);
  case WHOLE: // All of a cell, a line or a block
    return inside < ends;
  case LINES:
    return ends >= LINE;
  default:
    return ends >= CELL;
  }
}

static void look(finder_t *f, way_t way) {
  size_t taken_from = 0, taken_to = 0;
  for (size_t k = 0; k < sizeof(lengths) / sizeof(lengths[0]); k++) {
    size_t len = lengths[k];
    for (size_t at = 0; at + len <= f->count; at++) {
      if ((at >= taken_from && at + len <= taken_to) ||
          !belongs(f, way, at, len))
        continue;
      word_t sorted[MAX_WORDS];
      for (size_t i = 0; i < len; i++) {
        const word_t *w = &f->words[at + i];
        sorted[way == NUMBERED ? w->number - 1u : i] = *w;
      }
      if (keep(f, sorted, len)) {
        taken_from = at;
        taken_to = at + len;
      }
      secure_memzero(sorted, sizeof(sorted));
    }
  }
}

static int hex_len(const char *p) {
  int n = 0;
  while ((p[n] >= '0' && p[n] <= '9') ||
         ((p[n] | 0x20) >= 'a' && (p[n] | 0x20) <= 'f'))
    n++;
  return n;
}

static bool is_letter(char c) { return (c | 0x20) >= 'a' && (c | 0x20) <= 'z'; }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

static void keep_fingerprint(seed_find_t *found, const char *p) {
  char text[9];
  for (int i = 0; i < 8; i++)
    text[i] = (char)(is_digit(p[i]) ? p[i] : p[i] | 0x20);
  text[8] = '\0';
  if (found->fingerprint_count < SEED_FIND_MAX &&
      !seed_find_has_fingerprint(found, text))
    memcpy(found->fingerprints[found->fingerprint_count++], text, 9);
}

static void gap(finder_t *f, uint8_t kind) {
  if (f->gap < kind)
    f->gap = kind;
}

static void read_cell(finder_t *f, const char *p) {
  while (*p) {
    int hex = hex_len(p);
    if (hex == 8 && !is_letter(p[hex]) && !is_digit(p[hex])) {
      keep_fingerprint(f->found, p);
      gap(f, OTHER_TEXT);
      p += hex;
    } else if (is_letter(*p)) {
      size_t len = 1;
      while (is_letter(p[len]))
        len++;
      int index = index_of(f->list, p, len);
      if (index < 0) {
        gap(f, OTHER_TEXT);
      } else {
        f->words[f->count++] = (word_t){.at = (size_t)(p - f->text),
                                        .index = (uint16_t)index,
                                        .number = f->number,
                                        .gap = f->gap};
        f->gap = NOTHING;
      }
      f->number = 0;
      p += len;
    } else if (is_digit(*p)) {
      uint32_t n = 0;
      for (; is_digit(*p); p++)
        n = n < 1000 ? n * 10 + (uint32_t)(*p - '0') : n;
      f->number = (uint16_t)n;
    } else {
      if ((*p == ':' || *p == '=') && !f->number)
        gap(f, OTHER_TEXT); // What came before was a heading.
      if (*p & 0x80)
        gap(f, OTHER_TEXT); // Words of another language
      p++;
    }
  }
}

static void read_cells(finder_t *f, const sheet_cell_t *cells, size_t count,
                       bool by_column) {
  f->count = 0;
  f->number = 0;
  f->gap = OTHER_TEXT;
  for (size_t i = 0; i < count; i++) {
    const sheet_cell_t *c = &cells[i];
    if (i)
      gap(f, (by_column ? c->column != c[-1].column : c->row != c[-1].row)
                 ? LINE
                 : CELL);
    read_cell(f, f->text + c->text);
  }
}

static int by_column(const void *a, const void *b) {
  const sheet_cell_t *x = a, *y = b;
  if (x->column != y->column)
    return x->column < y->column ? -1 : 1;
  return x->row < y->row ? -1 : x->row > y->row;
}

bool seed_find(const sheet_t *sheet, seed_find_t *found) {
  memset(found, 0, sizeof(*found));
  if (!sheet->count)
    return true;
  // A word has at least 3 letters, and something behind it.
  size_t room = sheet->text_len / 4 + 1;
  size_t cells_size = sheet->count * sizeof(sheet_cell_t);
  sheet_cell_t *cells = malloc(cells_size);
  finder_t f = {.found = found, .text = sheet->text};
  word_t *words = malloc(2 * room * sizeof(*words));
  f.used = calloc(sheet->text_len + 1, sizeof(*f.used));
  bool ok =
      cells && words && f.used && bip39_get_wordlist(NULL, &f.list) == WALLY_OK;
  if (ok) {
    memcpy(cells, sheet->cells, cells_size);
    qsort(cells, sheet->count, sizeof(*cells), by_column);
    f.words = words;
    read_cells(&f, sheet->cells, sheet->count, false);
    size_t count = f.count; // The same words either way
    f.words = words + room;
    read_cells(&f, cells, sheet->count, true);
    f.count = count;
    for (way_t way = NUMBERED; way < WAYS; way++) {
      for (int i = 0; i < 2; i++) {
        f.words = i ? words : words + room;
        look(&f, way);
      }
    }
  }
  free(cells);
  free(f.used);
  SECURE_FREE_BUFFER(words, 2 * room * sizeof(*words));
  return ok;
}

bool seed_find_has_fingerprint(const seed_find_t *found,
                               const char *fingerprint) {
  for (size_t i = 0; i < found->fingerprint_count; i++)
    if (!strcasecmp(found->fingerprints[i], fingerprint))
      return true;
  return false;
}

void seed_find_wipe(seed_find_t *found) {
  for (size_t i = 0; i < found->count; i++)
    SECURE_FREE_STRING(found->mnemonics[i]);
  secure_memzero(found, sizeof(*found));
}
