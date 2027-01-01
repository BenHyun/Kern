#include "xlsx.h"
#include "../utils/secure_mem.h"
#include "../utils/utf8.h"
#include <deflate_codec.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PART (16u << 20)
#define MAX_CELLS 100000
#define MAX_CELL_TEXT (32767 * 4)
#define NOT_FOUND SIZE_MAX

// --- ZIP -----------------------------------------------------------------

static uint32_t get16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) {
  return get16(p) | get16(p + 2) << 16;
}

#define DIRECTORY_ENTRY 46
#define DIRECTORY_END 22

// The directory of the file, from its end
static bool zip_directory(const uint8_t *f, size_t len, size_t *at,
                          size_t *end) {
  if (len < DIRECTORY_END)
    return false;
  size_t first = len > DIRECTORY_END + 65535 ? len - DIRECTORY_END - 65535 : 0;
  for (size_t i = len - DIRECTORY_END + 1; i-- > first;) {
    if (get32(f + i) != 0x06054B50)
      continue;
    size_t size = get32(f + i + 12), start = get32(f + i + 16);
    if (start > i || size > i - start)
      return false;
    *at = start;
    *end = start + size;
    return true;
  }
  return false;
}

static bool valid_entry(const uint8_t *f, size_t at, size_t end) {
  return end - at >= DIRECTORY_ENTRY && get32(f + at) == 0x02014B50 &&
         end - at - DIRECTORY_ENTRY >=
             get16(f + at + 28) + get16(f + at + 30) + get16(f + at + 32);
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool same_name(const char *a, const char *b, size_t len) {
  for (size_t i = 0; i < len; i++)
    if (lower(a[i]) != lower(b[i]))
      return false;
  return true;
}

static size_t find_part(const xlsx_t *x, const char *name) {
  size_t at, end, len = strlen(name);
  if (!zip_directory(x->file, x->len, &at, &end))
    return NOT_FOUND;
  while (valid_entry(x->file, at, end)) {
    size_t name_len = get16(x->file + at + 28);
    if (name_len == len &&
        same_name((const char *)x->file + at + DIRECTORY_ENTRY, name, len))
      return at;
    at += DIRECTORY_ENTRY + name_len + get16(x->file + at + 30) +
          get16(x->file + at + 32);
  }
  return NOT_FOUND;
}

// A whole part, with a 0 behind it
static stick_status_t read_part(const xlsx_t *x, size_t entry, char **out,
                                size_t *out_len) {
  const uint8_t *f = x->file, *e = f + entry;
  *out = NULL;
  *out_len = 0;
  if (entry == NOT_FOUND)
    return STICK_BAD_FILE;
  uint32_t method = get16(e + 10), packed = get32(e + 20), size = get32(e + 24);
  size_t at = get32(e + 42);
  if (get16(e + 8) & 1)
    return STICK_FILE_ENCRYPTED;
  if (size > MAX_PART)
    return STICK_TOO_BIG;
  if (at > x->len || x->len - at < 30 || get32(f + at) != 0x04034B50)
    return STICK_BAD_FILE;
  size_t head = 30 + get16(f + at + 26) + get16(f + at + 28);
  if (x->len - at < head || packed > x->len - at - head)
    return STICK_BAD_FILE;
  char *p = malloc((size_t)size + 1);
  if (!p)
    return STICK_NO_MEMORY;
  const uint8_t *from = f + at + head;
  bool ok = false;
  if (method == 0 && packed == size) {
    memcpy(p, from, size);
    ok = true;
  } else if (method == 8) {
    ok = size == 0 ||
         deflate_decompress_raw_secret(from, packed, (uint8_t *)p, size);
  }
  if (!ok) {
    secure_memzero(p, (size_t)size + 1);
    free(p);
    return STICK_BAD_FILE;
  }
  p[size] = '\0';
  *out = p;
  *out_len = size;
  return STICK_OK;
}

// --- XML -----------------------------------------------------------------

typedef struct {
  const char *at, *end;
  // The tag last read, and the text before it
  const char *name, *attributes, *tag_end, *text;
  size_t name_len, text_len;
  bool closing, empty;
} xml_t;

static const char *find_text(const char *p, const char *end, const char *what) {
  size_t len = strlen(what);
  for (; (size_t)(end - p) >= len; p++)
    if (!memcmp(p, what, len))
      return p;
  return NULL;
}

static bool next_tag(xml_t *x) {
  for (;;) {
    x->text = x->at;
    const char *p = memchr(x->at, '<', (size_t)(x->end - x->at));
    if (!p)
      return false;
    x->text_len = (size_t)(p - x->at);
    p++;
    if (x->end - p >= 3 && !memcmp(p, "!--", 3)) {
      const char *stop = find_text(p, x->end, "-->");
      if (!stop)
        return false;
      x->at = stop + 3;
      continue;
    }
    const char *stop = p;
    char quote = 0;
    for (; stop < x->end && (quote || *stop != '>'); stop++) {
      if (quote)
        quote = *stop == quote ? 0 : quote;
      else if (*stop == '"' || *stop == '\'')
        quote = *stop;
    }
    if (stop == x->end)
      return false;
    x->at = stop + 1;
    if (*p == '?' || *p == '!')
      continue;
    x->closing = *p == '/';
    p += x->closing;
    x->empty = stop > p && stop[-1] == '/';
    x->tag_end = x->empty ? stop - 1 : stop;
    x->name = p;
    while (p < x->tag_end && !strchr(" \t\r\n", *p)) {
      if (*p++ == ':')
        x->name = p; // Without its namespace
    }
    x->name_len = (size_t)(p - x->name);
    x->attributes = p;
    return true;
  }
}

static bool is_tag(const xml_t *x, const char *name) {
  return x->name_len == strlen(name) && !memcmp(x->name, name, x->name_len);
}

// The value of an attribute, still with its entities. name as in the file.
static const char *attribute(const xml_t *x, const char *name, size_t *len) {
  size_t name_len = strlen(name);
  const char *p = x->attributes;
  while (p < x->tag_end) {
    while (p < x->tag_end && strchr(" \t\r\n", *p))
      p++;
    const char *key = p;
    while (p < x->tag_end && *p != '=')
      p++;
    size_t key_len = (size_t)(p - key);
    while (p < x->tag_end && *p != '"' && *p != '\'')
      p++;
    if (p >= x->tag_end)
      break;
    const char *value = p + 1;
    const char *stop = memchr(value, *p, (size_t)(x->tag_end - value));
    if (!stop)
      break;
    while (key_len && strchr(" \t\r\n", key[key_len - 1]))
      key_len--;
    // Prefixes are up to the program that wrote the file.
    const char *colon = memchr(key, ':', key_len);
    bool any_prefix = name[0] == ':';
    if (any_prefix && colon) {
      key_len -= (size_t)(colon - key);
      key = colon;
    }
    if (key_len == name_len && !memcmp(key, name, name_len)) {
      *len = (size_t)(stop - value);
      return value;
    }
    p = stop + 1;
  }
  return NULL;
}

// Text without its entities, never longer than it was
static size_t plain_text(const char *in, size_t len, char *out) {
  static const struct {
    const char *name;
    char c;
  } named[] = {
      {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}};
  size_t n = 0;
  for (size_t i = 0; i < len;) {
    const char *stop =
        in[i] == '&' ? memchr(in + i, ';', len - i < 12 ? len - i : 12) : NULL;
    if (!stop) {
      out[n++] = in[i++];
      continue;
    }
    const char *p = in + i + 1;
    size_t size = (size_t)(stop - p);
    uint32_t c = 0;
    if (size > 1 && p[0] == '#') {
      bool hex = p[1] == 'x' || p[1] == 'X';
      for (const char *d = p + (hex ? 2 : 1); d < stop && c < 0x110000; d++) {
        uint32_t digit = *d >= '0' && *d <= '9' ? (uint32_t)(*d - '0')
                         : lower(*d) >= 'a' && lower(*d) <= 'f'
                             ? (uint32_t)(lower(*d) - 'a' + 10)
                             : 99;
        c = digit < (hex ? 16u : 10u) ? c * (hex ? 16 : 10) + digit : 0x110000;
      }
    }
    for (size_t k = 0; k < sizeof(named) / sizeof(named[0]); k++)
      if (size == strlen(named[k].name) && !memcmp(p, named[k].name, size))
        c = (uint8_t)named[k].c;
    if (!c || c >= 0x110000 || c >> 11 == 0x1B) {
      out[n++] = in[i++];
      continue;
    }
    n += utf8_put(c, out + n); // At least "&#1;" became up to 4 bytes
    i += size + 2;
  }
  return n;
}

// --- Workbook ------------------------------------------------------------

static bool keep_string(xlsx_t *x, size_t at) {
  if (x->string_count == x->string_room) {
    size_t room = x->string_room ? 2 * x->string_room : 256;
    size_t *grown = realloc(x->string_at, room * sizeof(*grown));
    if (!grown)
      return false;
    x->string_at = grown;
    x->string_room = room;
  }
  x->string_at[x->string_count++] = at;
  return true;
}

// The texts shared by the cells. Parts with other formats are joined, and how
// to read them aloud (rPh) is left out.
static stick_status_t read_strings(xlsx_t *x) {
  char *part;
  size_t len, at = 0;
  size_t entry = find_part(x, "xl/sharedStrings.xml");
  if (entry == NOT_FOUND)
    return STICK_OK; // Only numbers
  stick_status_t status = read_part(x, entry, &part, &len);
  if (status != STICK_OK)
    return status;
  x->strings_room = len + 1;
  x->strings = malloc(x->strings_room);
  if (!x->strings)
    status = STICK_NO_MEMORY;
  xml_t xml = {.at = part, .end = part + len};
  bool in_text = false, aloud = false;
  size_t start = 0;
  while (status == STICK_OK && next_tag(&xml)) {
    if (in_text && is_tag(&xml, "t") && xml.closing && !aloud)
      at += plain_text(xml.text, xml.text_len, x->strings + at);
    in_text = is_tag(&xml, "t") && !xml.closing && !xml.empty;
    if (is_tag(&xml, "rPh"))
      aloud = !xml.closing && !xml.empty;
    if (!is_tag(&xml, "si"))
      continue;
    if (!xml.closing)
      start = at;
    if (xml.closing || xml.empty) {
      x->strings[at++] = '\0'; // In the room of "<si>"
      if (!keep_string(x, start))
        status = STICK_NO_MEMORY;
    }
  }
  secure_memzero(part, len + 1);
  free(part);
  return status;
}

// Where a sheet is: its id leads to a name in another part.
static size_t find_sheet(const xlsx_t *x, const char *links, size_t len,
                         const char *id, size_t id_len) {
  xml_t xml = {.at = links, .end = links + len};
  while (next_tag(&xml)) {
    size_t n, target_len;
    const char *link = is_tag(&xml, "Relationship") && !xml.closing
                           ? attribute(&xml, "Id", &n)
                           : NULL;
    if (!link || n != id_len || memcmp(link, id, n))
      continue;
    const char *target = attribute(&xml, "Target", &target_len);
    char name[256] = "xl/";
    if (!target || target_len > sizeof(name) - 4)
      return NOT_FOUND;
    size_t skip = target_len && target[0] == '/' ? 1 : 0;
    size_t head = skip ? 0 : 3;
    memcpy(name + head, target + skip, target_len - skip);
    name[head + target_len - skip] = '\0';
    return find_part(x, name);
  }
  return NOT_FOUND;
}

static stick_status_t read_sheets(xlsx_t *x) {
  char *part = NULL, *links = NULL;
  size_t len = 0, links_len = 0;
  stick_status_t status =
      read_part(x, find_part(x, "xl/workbook.xml"), &part, &len);
  if (status == STICK_OK)
    status = read_part(x, find_part(x, "xl/_rels/workbook.xml.rels"), &links,
                       &links_len);
  if (status == STICK_OK &&
      !(x->sheets = calloc(XLSX_MAX_SHEETS, sizeof(*x->sheets))))
    status = STICK_NO_MEMORY;
  xml_t xml = {.at = part, .end = part + len};
  while (status == STICK_OK && next_tag(&xml) &&
         x->sheet_count < XLSX_MAX_SHEETS) {
    size_t name_len, id_len;
    if (!is_tag(&xml, "sheet") || xml.closing)
      continue;
    const char *name = attribute(&xml, "name", &name_len);
    const char *id = attribute(&xml, ":id", &id_len);
    size_t entry =
        name && id ? find_sheet(x, links, links_len, id, id_len) : NOT_FOUND;
    if (entry == NOT_FOUND)
      continue;
    char text[XLSX_MAX_NAME * 6];
    if (name_len > sizeof(text))
      name_len = sizeof(text);
    size_t n = plain_text(name, name_len, text);
    if (n >= XLSX_MAX_NAME) {
      n = XLSX_MAX_NAME - 1;
      while (n && (text[n] & 0xC0) == 0x80)
        n--;
    }
    memcpy(x->sheets[x->sheet_count].name, text, n);
    x->sheets[x->sheet_count++].part = entry;
    secure_memzero(text, sizeof(text));
  }
  SECURE_FREE_BUFFER(part, len + 1);
  SECURE_FREE_BUFFER(links, links_len + 1);
  return status == STICK_OK && !x->sheet_count ? STICK_BAD_FILE : status;
}

stick_status_t xlsx_open(xlsx_t *x, const uint8_t *file, size_t len) {
  // What Excel makes of a workbook with a password, and of the old .xls
  static const uint8_t ole[8] = {0xD0, 0xCF, 0x11, 0xE0,
                                 0xA1, 0xB1, 0x1A, 0xE1};
  memset(x, 0, sizeof(*x));
  if (len >= sizeof(ole) && !memcmp(file, ole, sizeof(ole)))
    return STICK_FILE_ENCRYPTED;
  x->file = file;
  x->len = len;
  stick_status_t status = read_sheets(x);
  if (status == STICK_OK)
    status = read_strings(x);
  if (status != STICK_OK)
    xlsx_close(x);
  return status;
}

void xlsx_close(xlsx_t *x) {
  SECURE_FREE_BUFFER(x->strings, x->strings_room);
  free(x->string_at);
  SECURE_FREE_BUFFER(x->sheets, XLSX_MAX_SHEETS * sizeof(*x->sheets));
  memset(x, 0, sizeof(*x));
}

// --- Cells ---------------------------------------------------------------

// "BC12" to column 54 and row 11
static bool read_place(const char *p, size_t len, uint32_t *row,
                       uint32_t *column) {
  size_t i = 0;
  uint32_t c = 0, r = 0;
  for (; i < len && p[i] >= 'A' && p[i] <= 'Z' && i < 4; i++)
    c = c * 26 + (uint32_t)(p[i] - 'A' + 1);
  for (; i < len && p[i] >= '0' && p[i] <= '9' && r < 10000000; i++)
    r = r * 10 + (uint32_t)(p[i] - '0');
  if (i != len || !c || !r)
    return false;
  *row = r - 1;
  *column = c - 1;
  return true;
}

static bool add_value(const xlsx_t *x, sheet_t *s, uint32_t row,
                      uint32_t column, bool shared, const char *value,
                      size_t len) {
  if (!shared)
    return !len || sheet_add(s, row, column, value, len);
  size_t index = 0;
  for (size_t i = 0; i < len; i++) {
    if (value[i] < '0' || value[i] > '9' || index > x->string_count)
      return true;
    index = index * 10 + (size_t)(value[i] - '0');
  }
  if (!len || index >= x->string_count)
    return true;
  const char *text = x->strings + x->string_at[index];
  return !*text || sheet_add(s, row, column, text, strlen(text));
}

stick_status_t xlsx_sheet(const xlsx_t *x, size_t index, sheet_t *s) {
  char *part;
  size_t len;
  memset(s, 0, sizeof(*s));
  if (index >= x->sheet_count)
    return STICK_NOT_FOUND;
  stick_status_t status = read_part(x, x->sheets[index].part, &part, &len);
  if (status != STICK_OK)
    return status;
  char *value = malloc(MAX_CELL_TEXT);
  if (!value)
    status = STICK_NO_MEMORY;
  xml_t xml = {.at = part, .end = part + len};
  uint32_t row = 0, column = 0, last_row = 0;
  size_t value_len = 0;
  bool in_cell = false, shared = false, aloud = false;
  while (status == STICK_OK && next_tag(&xml)) {
    if (is_tag(&xml, "c") && !xml.closing) {
      // Without a place, it is the one after the last.
      size_t n;
      const char *place = attribute(&xml, "r", &n);
      uint32_t r, c;
      if (place && read_place(place, n, &r, &c) && r >= last_row) {
        row = r;
        column = c;
      }
      const char *type = attribute(&xml, "t", &n);
      shared = type && n == 1 && type[0] == 's';
      in_cell = !xml.empty;
      value_len = 0;
      column += xml.empty;
    } else if (in_cell && xml.closing && !aloud &&
               (is_tag(&xml, "v") || is_tag(&xml, "t"))) {
      if (xml.text_len <= MAX_CELL_TEXT - value_len)
        value_len += plain_text(xml.text, xml.text_len, value + value_len);
    } else if (is_tag(&xml, "rPh")) {
      aloud = !xml.closing && !xml.empty;
    } else if (in_cell && is_tag(&xml, "c")) {
      if (s->count >= MAX_CELLS)
        status = STICK_TOO_BIG;
      else if (!add_value(x, s, row, column, shared, value, value_len))
        status = STICK_NO_MEMORY;
      last_row = row;
      column++;
      in_cell = false;
    } else if (is_tag(&xml, "row")) {
      size_t n;
      const char *number = xml.closing ? NULL : attribute(&xml, "r", &n);
      char place[12] = "A";
      uint32_t c;
      if (number && n < sizeof(place) - 1) {
        memcpy(place + 1, number, n);
        if (read_place(place, n + 1, &row, &c))
          last_row = row;
      }
      if (xml.closing || xml.empty)
        row++;
      column = 0;
    }
  }
  SECURE_FREE_BUFFER(value, MAX_CELL_TEXT);
  secure_memzero(part, len + 1);
  free(part);
  if (status == STICK_OK && s->text_len &&
      !utf8_is_valid((const uint8_t *)s->text, s->text_len, NULL))
    status = STICK_BAD_FILE;
  if (status != STICK_OK)
    sheet_wipe(s);
  return status;
}
