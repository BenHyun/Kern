/* BitLocker, FAT, exFAT, Excel and text files on a pretend USB stick. Every
 * mnemonic in here is a published BIP39 test vector. */
#include "stick_sim.h"
#include "usb_stick/bitlocker.h"
#include "usb_stick/seed_find.h"
#include "usb_stick/stick_link.h"
#include "usb_stick/usb_stick.h"
#include "usb_stick/xlsx.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x)                                                               \
  do {                                                                         \
    if (!(x)) {                                                                \
      printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x);                    \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)

#define A                                                                      \
  "legal winner thank year wave sausage worth useful legal winner "            \
  "thank yellow"
#define B                                                                      \
  "letter advice cage absurd amount doctor acoustic avoid letter "             \
  "advice cage above"
#define ZOO "zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo wrong"
#define LONG_ONE                                                               \
  "hamster diagram private dutch cause delay private meat slide toddler "      \
  "razor book happy fancy gospel tennis maple dilemma loan word shrug "        \
  "inflict delay length"

#define MB (1u << 20)

// --- Nothing left behind -------------------------------------------------

static struct {
  const char *text;
  size_t len;
} watched[4];
static volatile int left_behind; // free() is known to change nothing
static int last_left;

void __real_free(void *p);
void *__real_realloc(void *p, size_t size);

static void look_for_secrets(const void *p) {
  size_t size = p ? malloc_usable_size((void *)p) : 0;
  for (int i = 0; i < 4 && watched[i].text; i++)
    if (size && memmem(p, size, watched[i].text, watched[i].len)) {
      left_behind++;
      last_left = i;
    }
}

void __wrap_free(void *p) {
  look_for_secrets(p);
  __real_free(p);
}

void *__wrap_realloc(void *p, size_t size) {
  look_for_secrets(p); // It may be moved
  return __real_realloc(p, size);
}

// --- Keys ----------------------------------------------------------------

static bool stop_at_10(uint8_t percent, void *arg) {
  *(int *)arg = percent;
  return percent < 10;
}

static void test_stretch(void) {
  uint8_t start[32] = {1, 2, 3}, salt[16] = {4, 5}, key[32], none[32] = {0};
  int percent = 0;
  CHECK(key_stretch(start, salt, 1, NULL, NULL, key));
  // SHA-256 of 32 zeros, start, salt and 8 zeros, by sha256sum
  static const uint8_t once[4] = {0x1A, 0x6D, 0x4B, 0x2B};
  CHECK(!memcmp(key, once, sizeof(once)));
  CHECK(!key_stretch(start, salt, 100 * 1024, stop_at_10, &percent, key));
  CHECK(percent == 10 && !memcmp(key, none, 32));
}

// --- Sticks --------------------------------------------------------------

static const char hangul[] = "지갑/복구 문구.txt";

static void fill(void) {
  static uint8_t big[300000];
  for (size_t i = 0; i < sizeof(big); i++)
    big[i] = (uint8_t)(i * 31 >> 3);
  stick_sim_add_file("/note.txt", "hello", 5);
  stick_sim_add_file("/지갑/복구 문구.txt", A, strlen(A));
  stick_sim_add_file("/a/b/c/big.bin", big, sizeof(big));
}

static void check_files(void) {
  stick_fat_entry_t *list;
  size_t count, len;
  bool more;
  uint8_t *data;
  CHECK(usb_stick_list("/", 50, &list, &count, &more) == STICK_OK);
  CHECK(count == 3 && !more && !strcmp(list[0].name, "note.txt"));
  CHECK(!list[0].is_dir && list[0].size == 5);
  CHECK(list[1].is_dir && !strcmp(list[1].name, "지갑"));
  stick_fat_free_list(list, count);
  CHECK(usb_stick_list("/", 2, &list, &count, &more) == STICK_OK);
  CHECK(count == 2 && more);
  stick_fat_free_list(list, count);
  char path[64];
  snprintf(path, sizeof(path), "/%s", hangul);
  CHECK(usb_stick_read(path, 1000, &data, &len) == STICK_OK);
  CHECK(len == strlen(A) && !strcmp((char *)data, A));
  memset(data, 0, len);
  free(data);
  CHECK(usb_stick_read("/a/b/c/big.bin", MB, &data, &len) == STICK_OK);
  CHECK(len == 300000);
  for (size_t i = 0; i < len; i++)
    CHECK(data[i] == (uint8_t)(i * 31 >> 3));
  free(data);
  CHECK(usb_stick_read("/a/b/c/big.bin", 299999, &data, &len) == STICK_TOO_BIG);
  CHECK(!data);
  CHECK(usb_stick_read("/nothing", 9, &data, &len) == STICK_NOT_FOUND);
  CHECK(usb_stick_list("/nothing", 9, &list, &count, &more) == STICK_NOT_FOUND);
}

static void test_plain(void) {
  static const struct {
    bool exfat, gpt;
    uint32_t first;
    size_t size;
  } kinds[] = {{false, false, 0, 40 * MB},
               {false, false, 2048, 64 * MB},
               {true, false, 63, 16 * MB},
               {true, true, 2048, 16 * MB},
               {false, true, 40, 8 * MB}};
  bool locked;
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    stick_sim_format(kinds[i].size, kinds[i].exfat, kinds[i].first,
                     kinds[i].gpt);
    fill();
    CHECK(usb_stick_open(0, &locked) == STICK_OK && !locked);
    check_files();
    // Writes, in folders that are not there yet, and over what is
    CHECK(usb_stick_exists("/kern/mnemonics/x.kef") == STICK_NOT_FOUND);
    CHECK(usb_stick_write("/kern/mnemonics/x.kef", (uint8_t *)"abcdef", 6) ==
          STICK_OK);
    CHECK(usb_stick_exists("/kern/mnemonics/x.kef") == STICK_OK);
    CHECK(usb_stick_write("/kern/mnemonics/x.kef", (uint8_t *)"xyz", 3) ==
          STICK_OK);
    usb_stick_close();
    CHECK(usb_stick_open(0, &locked) == STICK_OK);
    uint8_t *data;
    size_t len;
    CHECK(usb_stick_read("/kern/mnemonics/x.kef", 9, &data, &len) == STICK_OK);
    CHECK(len == 3 && !memcmp(data, "xyz", 3));
    free(data);
    // What goes wrong
    stick_sim.fail_after = 1;
    CHECK(usb_stick_write("/y", (uint8_t *)"1", 1) == STICK_IO);
    stick_sim.protect = true;
    CHECK(usb_stick_write("/z", (uint8_t *)"1", 1) == STICK_PROTECTED);
    usb_stick_close();
    stick_sim.protect = false;
  }
}

static void test_no_volume(void) {
  bool locked;
  stick_sim_format(40 * MB, false, 0, false);
  stick_sim.absent = true;
  CHECK(usb_stick_open(30, &locked) == STICK_NO_DEVICE);
  stick_sim.absent = false;
  stick_sim.other = true;
  CHECK(usb_stick_open(0, &locked) == STICK_NOT_A_STICK);
  stick_sim.other = false;
  memset(stick_sim.image, 0, 2 * MB);
  CHECK(usb_stick_open(0, &locked) == STICK_NO_FILESYSTEM);
  stick_sim.image[510] = 0x55;
  stick_sim.image[511] = 0xAA;
  memcpy(stick_sim.image + 3, "NTFS    ", 8);
  CHECK(usb_stick_open(0, &locked) == STICK_NTFS);
  usb_stick_close();
}

static void test_locked(void) {
  static const struct {
    stick_sim_method_t method;
    bool to_go, exfat;
    uint32_t first;
  } kinds[] = {{STICK_SIM_CBC_128, true, true, 2048},
               {STICK_SIM_CBC_256, true, false, 0},
               {STICK_SIM_XTS_128, true, true, 0},
               {STICK_SIM_XTS_256, false, false, 63}};
  bool locked;
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    stick_sim_format(40 * MB, kinds[i].exfat, kinds[i].first, false);
    fill();
    stick_sim_lock("Made up 12!", kinds[i].method, kinds[i].to_go);
    stick_sim.writes = 0;
    CHECK(usb_stick_open(0, &locked) == STICK_OK && locked);
    if (!i) {
      int percent = 0;
      CHECK(usb_stick_unlock("Made up 12", NULL, NULL) == STICK_WRONG_PASSWORD);
      CHECK(usb_stick_unlock("", NULL, NULL) == STICK_WRONG_PASSWORD);
      CHECK(usb_stick_unlock("x", stop_at_10, &percent) == STICK_CANCELLED);
      CHECK(usb_stick_exists("/note.txt") == STICK_IO);
    }
    CHECK(usb_stick_unlock("Made up 12!", NULL, NULL) == STICK_OK);
    check_files();
    // Never written to
    CHECK(usb_stick_write("/note.txt", (uint8_t *)"1", 1) == STICK_PROTECTED);
    CHECK(!stick_sim.writes);
    stick_sim.unplug_after = 1;
    uint8_t *data;
    size_t len;
    CHECK(usb_stick_read("/a/b/c/big.bin", MB, &data, &len) == STICK_NO_DEVICE);
    CHECK(usb_stick_check() == STICK_NO_DEVICE);
    usb_stick_close();
    stick_sim.absent = false;
  }
}

static stick_status_t read_image(void *arg, uint64_t offset, uint8_t *data,
                                 size_t len) {
  (void)arg;
  CHECK(offset % 512 == 0 && len % 512 == 0);
  CHECK(offset <= stick_sim.size && len <= stick_sim.size - offset);
  memcpy(data, stick_sim.image + offset, len);
  return STICK_OK;
}

// Bad headers must never make Kern read outside of the stick.
static void test_damaged(void) {
  stick_sim_format(4 * MB, true, 0, false);
  stick_sim_lock("a", STICK_SIM_XTS_128, true);
  bitlocker_t v;
  uint8_t *image = stick_sim.image, *copy = image + 4 * MB - 4 * 0x10000;
  CHECK(bitlocker_find(&v, read_image, NULL, stick_sim.size, 512) == STICK_OK);
  copy[200] ^= 1; // The checksum leads to the second copy
  CHECK(bitlocker_find(&v, read_image, NULL, stick_sim.size, 512) == STICK_OK);
  copy[0x10000 + 200] ^= 1;
  copy[0x20000 + 200] ^= 1;
  CHECK(bitlocker_find(&v, read_image, NULL, stick_sim.size, 512) ==
        STICK_BL_DAMAGED);
  copy[0x20000 + 200] ^= 1;

  srand(1);
  uint8_t *good = malloc(1024), *last = copy + 0x20000;
  memcpy(good, last, 1024);
  size_t len = (size_t)(good[8] | good[9] << 8) * 16;
  for (int i = 0; i < 20000; i++) {
    memcpy(last, good, 1024);
    for (int k = rand() % 4; k >= 0; k--)
      last[rand() % len] = (uint8_t)rand();
    size_t new_len = (size_t)(last[8] | last[9] << 8) * 16;
    if (new_len <= 1000) {
      uint32_t crc = ~0u;
      for (size_t b = 0; b < new_len * 8; b++) {
        crc ^= b % 8 ? 0 : last[b / 8];
        crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
      }
      crc = ~crc;
      memcpy(last + new_len + 4, &crc, 4);
      last[new_len] = 96;
    }
    if (bitlocker_find(&v, read_image, NULL, stick_sim.size, 512) == STICK_OK) {
      static uint8_t data[4 * MB];
      v.open = true; // As if the password were right
      if (i % 50 == 0 && v.size <= sizeof(data))
        CHECK(bitlocker_read(&v, 0, data, v.size) <= STICK_FILE_ENCRYPTED);
    }
  }
  free(good);
}

// --- Texts ---------------------------------------------------------------

static void expect_text(const void *data, size_t len, const char *shown) {
  sheet_t sheet;
  CHECK(sheet_from_text(&sheet, data, len) == STICK_OK);
  char *text = sheet_print(&sheet);
  if (strcmp(text, shown))
    printf("got \"%s\"\n", text);
  CHECK(!strcmp(text, shown));
  sheet_free_text(text);
  sheet_wipe(&sheet);
}

static void test_text(void) {
  expect_text("", 0, "");
  expect_text("a\r\n\r\n\tb\tc\n", 10, "a\nb | c");
  expect_text("\xEF\xBB\xBF지갑 1", 11, "지갑 1");
  expect_text("\xC1\xF6\xB0\xA9 1", 6, "지갑 1"); // CP949
  expect_text("\xFF\xFE\xC0\xC9\x11\xAC\n\0a\0", 10, "지갑\na");
  expect_text("\xFE\xFF\xC9\xC0\xAC\x11\0\n\0a", 10, "지갑\na");
  expect_text("a\0b\0c", 5, "ab\xEF\xBF\xBD");
  expect_text("a\x01\x7F"
              "b\xFF",
              5, "a  b\xEF\xBF\xBD");
}

static void expect_seeds(const char *text, const char *first,
                         const char *second, size_t fingerprints) {
  sheet_t sheet;
  seed_find_t found;
  CHECK(sheet_from_text(&sheet, (const uint8_t *)text, strlen(text)) ==
        STICK_OK);
  CHECK(seed_find(&sheet, &found));
  size_t want = first ? second ? 2 : 1 : 0;
  if (found.count != want)
    for (size_t i = 0; i < found.count; i++)
      printf("found \"%s\"\n", found.mnemonics[i]);
  CHECK(found.count == want);
  CHECK(!first || !strcmp(found.mnemonics[0], first));
  CHECK(!second || !strcmp(found.mnemonics[1], second));
  CHECK(found.fingerprint_count == fingerprints);
  seed_find_wipe(&found);
  sheet_wipe(&sheet);
}

static void test_seeds(void) {
  expect_seeds(A, A, NULL, 0);
  expect_seeds("MFP: 73C5DA0A\nSeed: " LONG_ONE "\nkeep it safe", LONG_ONE,
               NULL, 1);
  expect_seeds("Legal Winner THANK year wave sausage\nworth useful legal "
               "winner thank yellow.",
               A, NULL, 0);
  // One word a line, numbered, under a heading that is a word itself
  expect_seeds("seed\t73c5da0a\n1. legal\n2. winner\n3. thank\n4. year\n"
               "5. wave\n6. sausage\n7. worth\n8. useful\n9. legal\n"
               "10. winner\n11. thank\n12. yellow",
               A, NULL, 1);
  // Numbers and words in cells of their own, two wallets side by side
  expect_seeds("1\tlegal\t1\tletter\n2\twinner\t2\tadvice\n3\tthank\t3\tcage\n"
               "4\tyear\t4\tabsurd\n5\twave\t5\tamount\n6\tsausage\t6\tdoctor\n"
               "7\tworth\t7\tacoustic\n8\tuseful\t8\tavoid\n9\tlegal\t9\tletter"
               "\n10\twinner\t10\tadvice\n11\tthank\t11\tcage\n12\tyellow\t12\t"
               "above",
               A, B, 0);
  // Three columns, numbered down and not along
  expect_seeds("1 legal\t5 wave\t9 legal\n2 winner\t6 sausage\t10 winner\n"
               "3 thank\t7 worth\t11 thank\n4 year\t8 useful\t12 yellow",
               A, NULL, 0);
  // Two columns without numbers, and two cells side by side
  expect_seeds("legal\tletter\nwinner\tadvice\nthank\tcage\nyear\tabsurd\n"
               "wave\tamount\nsausage\tdoctor\nworth\tacoustic\n"
               "useful\tavoid\nlegal\tletter\nwinner\tadvice\nthank\tcage\n"
               "yellow\tabove",
               A, B, 0);
  expect_seeds(A "\t" B, A, B, 0);
  // A row of numbers above a row of words
  expect_seeds("1\t2\t3\t4\t5\t6\t7\t8\t9\t10\t11\t12\nlegal\twinner\tthank\t"
               "year\twave\tsausage\tworth\tuseful\tlegal\twinner\tthank\t"
               "yellow",
               A, NULL, 0);
  // Two on lines of their own, and one whose checksum is wrong
  expect_seeds(A "\n" B, A, B, 0);
  expect_seeds("zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo", NULL, NULL,
               0);
  expect_seeds(ZOO, ZOO, NULL, 0);
  expect_seeds("", NULL, NULL, 0);
}

// --- Excel ---------------------------------------------------------------

static const char shared[] =
    "<si><t>MFP</t></si><si><r><t>73c5</t></r><r><rPr><b/></rPr><t>da0a</t></r>"
    "</si><si><t xml:space=\"preserve\">" A "</t><rPh sb=\"0\"><t>no</t></rPh>"
    "</si><si/><si><t>a &amp; &lt;b&gt; &#xC9C0;&#44049;</t></si>";

static const stick_sim_sheet_t sheets[] = {
    {"지갑 1 &amp; 2",
     "<row r=\"1\"><c r=\"A1\" t=\"s\"><v>0</v></c><c r=\"B1\" t=\"s\"><v>1</v>"
     "</c></row><row r=\"3\" spans=\"1:2\"><c r=\"B3\" s=\"4\" t=\"s\"><v>2</v>"
     "</c></row>"},
    {"Hidden",
     "<row><c><v>12.5</v></c><c t=\"str\"><f>A1&amp;\"x\"</f><v>12.5x</v></c>"
     "<c t=\"inlineStr\"><is><t>in</t><r><t>line</t></r></is></c><c/></row>"
     "<row><c t=\"s\"><v>4</v></c><c t=\"s\"><v>3</v></c><c t=\"s\"><v>99</v>"
     "</c></row>"},
    {"Empty", ""},
};

static void test_xlsx(void) {
  size_t len;
  uint8_t *file = stick_sim_xlsx(sheets, 3, shared, &len);
  xlsx_t book;
  sheet_t sheet;
  seed_find_t found;
  CHECK(xlsx_open(&book, file, len) == STICK_OK);
  CHECK(book.sheet_count == 3);
  CHECK(!strcmp(book.sheets[0].name, "지갑 1 & 2"));
  CHECK(!strcmp(book.sheets[1].name, "Hidden"));
  CHECK(xlsx_sheet(&book, 0, &sheet) == STICK_OK);
  CHECK(sheet.count == 3 && sheet.cells[2].row == 2 &&
        sheet.cells[2].column == 1);
  char *text = sheet_print(&sheet);
  CHECK(!strcmp(text, "MFP | 73c5da0a\n" A));
  sheet_free_text(text);
  CHECK(seed_find(&sheet, &found));
  CHECK(found.count == 1 && !strcmp(found.mnemonics[0], A));
  CHECK(seed_find_has_fingerprint(&found, "73C5DA0A"));
  CHECK(!seed_find_has_fingerprint(&found, "73C5DA0B"));
  seed_find_wipe(&found);
  sheet_wipe(&sheet);
  CHECK(xlsx_sheet(&book, 1, &sheet) == STICK_OK);
  text = sheet_print(&sheet);
  CHECK(!strcmp(text, "12.5 | 12.5x | inline\na & <b> 지갑"));
  sheet_free_text(text);
  sheet_wipe(&sheet);
  CHECK(xlsx_sheet(&book, 2, &sheet) == STICK_OK && !sheet.count);
  CHECK(xlsx_sheet(&book, 3, &sheet) == STICK_NOT_FOUND);
  xlsx_close(&book);

  CHECK(xlsx_open(&book, (const uint8_t *)"\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1",
                  8) == STICK_FILE_ENCRYPTED);
  CHECK(xlsx_open(&book, (const uint8_t *)"hello", 5) == STICK_BAD_FILE);

  // Damage of any kind is an error or other text, never a crash.
  uint8_t *bad = malloc(len);
  srand(2);
  for (int i = 0; i < 20000; i++) {
    memcpy(bad, file, len);
    size_t cut = i % 4 ? len : (size_t)rand() % len;
    for (int k = rand() % 6; k >= 0; k--)
      bad[(size_t)rand() % len] = (uint8_t)rand();
    uint8_t *exact = malloc(cut + 1); // For the sanitizer
    memcpy(exact, bad, cut);
    if (xlsx_open(&book, exact, cut) == STICK_OK) {
      for (size_t k = 0; k < book.sheet_count; k++)
        if (xlsx_sheet(&book, k, &sheet) == STICK_OK)
          sheet_wipe(&sheet);
      xlsx_close(&book);
    }
    memset(exact, 0, cut);
    __real_free(exact);
  }
  __real_free(bad);

  // The same with the XML, which the checksums of ZIP would not show
  char rows[2048];
  for (int i = 0; i < 1500; i++) {
    snprintf(rows, sizeof(rows), "%s%s", sheets[0].rows, sheets[1].rows);
    for (int k = rand() % 6; k >= 0; k--)
      rows[(size_t)rand() % strlen(rows)] = "<>&;\"'/=: 9a"[rand() % 12];
    stick_sim_sheet_t one = {"x", rows};
    size_t n;
    uint8_t *f = stick_sim_xlsx(&one, 1, i % 2 ? shared : rows, &n);
    if (xlsx_open(&book, f, n) == STICK_OK) {
      if (xlsx_sheet(&book, 0, &sheet) == STICK_OK)
        sheet_wipe(&sheet);
      xlsx_close(&book);
    }
    memset(f, 0, n);
    __real_free(f);
  }
  __real_free(file);
}

/* From the locked stick to the seed: what was given back held none of it. */
static void test_nothing_left(void) {
  size_t len;
  uint8_t *file = stick_sim_xlsx(sheets, 3, shared, &len);
  stick_sim_format(40 * MB, true, 2048, false);
  stick_sim_add_file("/Wallets.xlsx", file, len);
  stick_sim_add_file("/plain.txt", A, strlen(A));
  stick_sim_lock("Secret pass", STICK_SIM_CBC_128, true);
  watched[0].text = "winner thank";
  watched[1].text = "73c5da0a";
  watched[2].text = "Secret pass";
  for (int i = 0; i < 3; i++)
    watched[i].len = strlen(watched[i].text);
  watched[3].text = "S\0e\0c\0r"; // As BitLocker spells it
  watched[3].len = 7;
  left_behind = 0;
  for (int i = 0; i < 2; i++) {
    bool locked;
    uint8_t *data;
    xlsx_t book;
    sheet_t sheet;
    seed_find_t found;
    CHECK(usb_stick_open(0, &locked) == STICK_OK && locked);
    CHECK(usb_stick_unlock("Secret pass", NULL, NULL) == STICK_OK);
    CHECK(usb_stick_read(i ? "/plain.txt" : "/Wallets.xlsx", MB, &data, &len) ==
          STICK_OK);
    if (i) {
      CHECK(sheet_from_text(&sheet, data, len) == STICK_OK);
    } else {
      CHECK(xlsx_open(&book, data, len) == STICK_OK);
      CHECK(xlsx_sheet(&book, 0, &sheet) == STICK_OK);
      xlsx_close(&book);
    }
    char *text = sheet_print(&sheet);
    CHECK(strstr(text, A));
    sheet_free_text(text);
    CHECK(seed_find(&sheet, &found) && found.count == 1);
    seed_find_wipe(&found);
    sheet_wipe(&sheet);
    memset(data, 0, len);
    free(data);
    usb_stick_close();
  }
  if (left_behind)
    printf("left \"%s\" %d times\n", watched[last_left].text, left_behind);
  CHECK(!left_behind);
  // The watch does see what is left
  char *volatile left = strdup(A);
  free(left);
  CHECK(left_behind == 1);
  memset(watched, 0, sizeof(watched));
  __real_free(file);
}

int main(int argc, char **argv) {
  if (argc == 2) { // A real file, to look at
    FILE *f = fopen(argv[1], "rb");
    static uint8_t data[8 * MB];
    size_t len = f ? fread(data, 1, sizeof(data), f) : 0;
    xlsx_t book;
    int status = xlsx_open(&book, data, len);
    printf("status %d\n", status);
    for (size_t i = 0; !status && i < book.sheet_count; i++) {
      sheet_t sheet;
      CHECK(xlsx_sheet(&book, i, &sheet) == STICK_OK);
      char *text = sheet_print(&sheet);
      printf("== %s\n%s\n", book.sheets[i].name, text);
    }
    return status;
  }
  static const struct {
    const char *name;
    void (*run)(void);
  } tests[] = {
      {"stretch", test_stretch},
      {"text", test_text},
      {"seeds", test_seeds},
      {"xlsx", test_xlsx},
      {"plain", test_plain},
      {"no_volume", test_no_volume},
      {"damaged", test_damaged},
      {"locked", test_locked},
      {"nothing_left", test_nothing_left},
  };
  // "./test_usb_stick only locked" runs one of them
  for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++)
    if (argc != 3 || !strcmp(argv[2], tests[i].name))
      tests[i].run();
  __real_free(stick_sim.image);
  puts("usb stick: all tests passed");
  return 0;
}
