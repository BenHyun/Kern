/* Readers, card protocols and the SeedKeeper client, against the pretend
 * reader and card of the simulator. */
#include "ccid_sim.h"
#include "fake_card.h"
#include "fake_manager.h"
#include "smartcard/ccid.h"
#include "smartcard/des.h"
#include "smartcard/globalplatform.h"
#include "smartcard/seedkeeper.h"
#include "smartcard/seedkeeper_install.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x)                                                               \
  do {                                                                         \
    checks++;                                                                  \
    if (!(x)) {                                                                \
      printf("FAIL %s:%d (%s): %s\n", __FILE__, __LINE__, name, #x);           \
      failures++;                                                              \
    }                                                                          \
  } while (0)

static int checks, failures;
static const char *name = "";

#define WORDS11                                                                \
  "abandon abandon abandon abandon abandon abandon abandon "                   \
  "abandon abandon abandon abandon "
static const char words12[] = WORDS11 "about";
static const char words24[] = WORDS11 WORDS11 "abandon art";

static void test_atr(void) {
  name = "atr";
  card_atr_t atr;
  // T=1, IFSC 254, BWI/CWI 45
  const uint8_t j3r[] = {0x3B, 0xD5, 0x18, 0xFF, 0x81, 0x91, 0xFE, 0x1F,
                         0xC3, 0x80, 0x73, 0xC8, 0x21, 0x10, 0x0A};
  CHECK(card_parse_atr(j3r, sizeof(j3r), &atr));
  CHECK(atr.protocol == 1 && atr.ifsc == 0xFE && atr.guard == 0xFF && !atr.crc);
  CHECK(atr.fi_di == 0x11 && atr.offered == 0x18);
  // Nothing but history: T=0
  const uint8_t plain[] = {0x3B, 0x02, 0x14, 0x50};
  CHECK(card_parse_atr(plain, sizeof(plain), &atr));
  CHECK(atr.protocol == 0 && atr.fi_di == 0x11 && atr.wi == 10 && !atr.inverse);
  const uint8_t inverse[] = {0x3F, 0x02, 0x14, 0x50};
  CHECK(card_parse_atr(inverse, sizeof(inverse), &atr) && atr.inverse);
  // Offers a higher speed, but may be asked for it only
  const uint8_t offer[] = {0x3B, 0x90, 0x95, 0x00};
  CHECK(card_parse_atr(offer, sizeof(offer), &atr) && atr.fi_di == 0x11);
  CHECK(atr.offered == 0x95);
  // Fixed at that speed
  const uint8_t fixed[] = {0x3B, 0x90, 0x95, 0x10, 0x01};
  CHECK(card_parse_atr(fixed, sizeof(fixed), &atr) && atr.fi_di == 0x95);
  CHECK(atr.offered == 0 && atr.protocol == 1);
  // Cut off
  for (size_t len = 0; len < 9; len++)
    CHECK(!card_parse_atr(j3r, len, &atr) || len >= 8);
  const uint8_t junk[] = {0x00, 0xFF};
  CHECK(!card_parse_atr(junk, sizeof(junk), &atr));
}

static void test_descriptors(void) {
  name = "descriptors";
  ccid_interface_t found;
  uint8_t noise[200];
  for (int round = 0; round < 20000; round++) {
    size_t len = (size_t)(rand() % (int)sizeof(noise));
    for (size_t i = 0; i < len; i++)
      noise[i] = (uint8_t)(rand() % 3 ? rand() % 12 : rand());
    (void)!ccid_find_interface(noise, len, &found);
    card_atr_t atr;
    noise[0] = 0x3B;
    (void)!card_parse_atr(noise, len, &atr);
  }
  CHECK(!ccid_find_interface(noise, 0, &found));
}

static card_status_t open_with_pin(const char *pin) {
  seedkeeper_info_t info;
  int left;
  card_status_t status = seedkeeper_open(0, &info);
  if (status == CARD_OK && !info.set_up)
    status = seedkeeper_set_up(pin);
  return status == CARD_OK ? seedkeeper_enter_pin(pin, &left) : status;
}

static void expect_load(const seedkeeper_item_t *item, const char *words) {
  char *mnemonic;
  bool passphrase;
  CHECK(seedkeeper_load(item, &mnemonic, &passphrase) == CARD_OK);
  CHECK(mnemonic && strcmp(mnemonic, words) == 0 && !passphrase);
  free(mnemonic);
}

static void test_use(const char *kind_name, ccid_sim_t reader) {
  name = kind_name;
  ccid_sim = reader;
  fake_card_new(true);
  seedkeeper_info_t info;
  seedkeeper_item_t items[8];
  size_t count, others;
  int left;

  CHECK(seedkeeper_open(0, &info) == CARD_OK);
  CHECK(!info.set_up && info.version_minor == 2);
  CHECK(seedkeeper_set_up("123") == CARD_REFUSED);
  CHECK(seedkeeper_set_up("12345678901234567") == CARD_REFUSED);
  CHECK(seedkeeper_set_up("482913") == CARD_OK);
  CHECK(seedkeeper_list(items, 8, &count, &others) != CARD_OK);
  CHECK(seedkeeper_enter_pin("482914", &left) == CARD_WRONG_PIN && left == 4);
  CHECK(seedkeeper_enter_pin("482913", &left) == CARD_OK);
  CHECK(seedkeeper_list(items, 8, &count, &others) == CARD_OK && !count);
  CHECK(seedkeeper_save(words12, "First") == CARD_OK);
  CHECK(seedkeeper_save(words24, "Second") == CARD_OK);
  seedkeeper_close();

  // Another day
  CHECK(seedkeeper_open(0, &info) == CARD_OK && info.set_up);
  CHECK(info.pin_tries == SEEDKEEPER_PIN_TRIES);
  CHECK(seedkeeper_enter_pin("482913", &left) == CARD_OK);
  CHECK(seedkeeper_list(items, 8, &count, &others) == CARD_OK);
  CHECK(count == 2 && others == 0 && strcmp(items[1].label, "First") == 0);
  expect_load(&items[1], words12);
  expect_load(&items[0], words24);
  CHECK(seedkeeper_erase(items[1].id) == CARD_OK);
  CHECK(seedkeeper_erase(items[1].id) == CARD_NOT_FOUND);
  CHECK(seedkeeper_list(items, 8, &count, &others) == CARD_OK);
  CHECK(count == 1 && strcmp(items[0].label, "Second") == 0);
  expect_load(&items[0], words24);
  seedkeeper_close();
}

static void test_foreign_items(void) {
  name = "foreign items";
  ccid_sim = (ccid_sim_t){0};
  fake_card_new(true);
  CHECK(open_with_pin("abcd") == CARD_OK);
  uint8_t text[200];
  text[0] = (uint8_t)strlen(words12);
  memcpy(text + 1, words12, text[0]);
  text[1 + text[0]] = 3;
  memcpy(text + 2 + text[0], "abc", 3);
  size_t len = 5u + text[0];
  fake_card_add(0x30, 0, 1, "Words", text, len);
  fake_card_add(0x30, 0, 2, "Locked in", text, len);
  fake_card_add(0x90, 0, 1, "Password", text, len);
  text[1] = 'x';
  fake_card_add(0x30, 0, 1, "No words\xC3\xA9", text, len);
  uint8_t zero[128] = {0}; // Ends on a full chunk
  fake_card_add(0x10, 1, 1, "Odd", zero, sizeof(zero));

  seedkeeper_item_t items[8];
  size_t count, others;
  char *mnemonic;
  bool passphrase;
  CHECK(seedkeeper_list(items, 8, &count, &others) == CARD_OK);
  CHECK(count == 4 && others == 1);
  CHECK(seedkeeper_load(&items[3], &mnemonic, &passphrase) == CARD_OK);
  CHECK(mnemonic && strcmp(mnemonic, words12) == 0 && passphrase);
  free(mnemonic);
  CHECK(seedkeeper_load(&items[2], &mnemonic, &passphrase) ==
            CARD_NOT_ALLOWED &&
        !mnemonic);
  CHECK(strcmp(items[1].label, "No words??") == 0);
  CHECK(seedkeeper_load(&items[1], &mnemonic, &passphrase) == CARD_BAD_DATA);
  CHECK(seedkeeper_load(&items[0], &mnemonic, &passphrase) == CARD_BAD_DATA);
  CHECK(!mnemonic);
  // Only so many fit
  CHECK(seedkeeper_list(items, 2, &count, &others) == CARD_OK);
  CHECK(count == 2 && others == 3);
  seedkeeper_close();
}

static void test_damage(void) {
  name = "damage";
  ccid_sim = (ccid_sim_t){0};
  fake_card_new(true);
  seedkeeper_item_t items[2];
  size_t count, others;
  char *mnemonic;
  bool passphrase;
  CHECK(open_with_pin("abcd") == CARD_OK);
  CHECK(seedkeeper_save(words12, "Here") == CARD_OK);
  fake_card_damage();
  CHECK(seedkeeper_list(items, 2, &count, &others) == CARD_OK && count == 1);
  CHECK(seedkeeper_load(&items[0], &mnemonic, &passphrase) == CARD_BAD_DATA);
  CHECK(!mnemonic);
  seedkeeper_close();
}

static void test_full(void) {
  name = "full";
  ccid_sim = (ccid_sim_t){0};
  fake_card_new(true);
  CHECK(open_with_pin("abcd") == CARD_OK);
  card_status_t status = CARD_OK;
  for (int i = 0; i < 40 && status == CARD_OK; i++)
    status = seedkeeper_save(words12, "Again");
  CHECK(status == CARD_FULL);
  seedkeeper_close();
}

static void test_locked(void) {
  name = "locked";
  ccid_sim = (ccid_sim_t){0};
  fake_card_new(true);
  seedkeeper_info_t info;
  int left = 0;
  CHECK(open_with_pin("abcd") == CARD_OK);
  CHECK(seedkeeper_save(words12, "Gone soon") == CARD_OK);
  seedkeeper_close();
  CHECK(seedkeeper_open(0, &info) == CARD_OK);
  for (int i = SEEDKEEPER_PIN_TRIES - 1; i > 0; i--)
    CHECK(seedkeeper_enter_pin("wrong", &left) == CARD_WRONG_PIN && left == i);
  CHECK(seedkeeper_enter_pin("wrong", &left) == CARD_LOCKED);
  CHECK(seedkeeper_enter_pin("abcd", &left) == CARD_LOCKED);
  seedkeeper_close();
  CHECK(seedkeeper_open(0, &info) == CARD_OK && info.pin_tries == 0);
  CHECK(seedkeeper_erase_card() == CARD_OK);
  seedkeeper_close();
  CHECK(seedkeeper_open(0, &info) == CARD_OK && !info.set_up);
  seedkeeper_close();

  // Not locked yet, but forgotten all the same
  CHECK(open_with_pin("abcd") == CARD_OK);
  seedkeeper_close();
  CHECK(seedkeeper_open(0, &info) == CARD_OK);
  CHECK(seedkeeper_erase_card() == CARD_OK);
  seedkeeper_close();
}

static void test_absent(void) {
  name = "absent";
  seedkeeper_info_t info;
  fake_card_new(true);
  ccid_sim = (ccid_sim_t){.absent = true};
  CHECK(seedkeeper_open(30, &info) == CARD_NO_READER);
  ccid_sim = (ccid_sim_t){.other = true};
  CHECK(seedkeeper_open(0, &info) == CARD_NOT_A_READER);
  seedkeeper_close();
  for (int kind = 0; kind < 3; kind++) {
    ccid_sim = (ccid_sim_t){.empty = true, .kind = (ccid_sim_kind_t)kind};
    CHECK(seedkeeper_open(0, &info) == CARD_NO_CARD);
    ccid_sim.empty = false; // Put in, without closing first
    CHECK(seedkeeper_open(0, &info) == CARD_OK);
    seedkeeper_close();
  }
  fake_card_new(false);
  ccid_sim = (ccid_sim_t){0};
  CHECK(seedkeeper_open(0, &info) == CARD_NO_APPLET);
  seedkeeper_close();

  // Pulled out at every possible moment
  for (int after = 1; after < 24; after++) {
    fake_card_new(true);
    ccid_sim = (ccid_sim_t){.unplug_after = after};
    card_status_t status = open_with_pin("abcd");
    if (status == CARD_OK)
      status = seedkeeper_save(words24, "Half");
    seedkeeper_item_t items[2];
    size_t count, others;
    for (int i = 0; i < 20 && status == CARD_OK; i++)
      status = seedkeeper_list(items, 2, &count, &others);
    CHECK(status == CARD_NO_READER);
    seedkeeper_close();
  }
}

static void test_des(void) {
  name = "des";
  const uint8_t key[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
                         0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10};
  const uint8_t clear[] = {0x4E, 0x6F, 0x77, 0x20, 0x69, 0x73, 0x20, 0x74};
  const uint8_t single[] = {0x3F, 0xA4, 0x0E, 0x8A, 0x98, 0x4D, 0x48, 0x15};
  uint8_t out[DES_BLOCK];
  des_block(key, true, clear, out);
  CHECK(!memcmp(out, single, sizeof(out)));
  des_block(key, false, out, out);
  CHECK(!memcmp(out, clear, sizeof(out)));
  des2_encrypt(key, clear, out);
  uint8_t back[DES_BLOCK];
  des_block(key, false, out, back);
  des_block(key + 8, true, back, back);
  des_block(key, false, back, back);
  CHECK(!memcmp(back, clear, sizeof(back)));
}

static void test_keys(void) {
  name = "keys";
#define K1 "00112233445566778899AABBCCDDEEFF"
#define K2 "0F1E2D3C4B5A69788796A5B4C3D2E1F0"
  static const struct {
    const char *text;
    bool good;
  } cases[] = {
      {"enc=" K1 "\nmac=" K2, true},
      {"MAC " K2 " ENC " K1, true},
      {"S-ENC: " K1 "\r\rS-MAC: " K2 "\r", true},
      {"", false},
      {"enc=" K1, false},
      {K1 "\n" K2, false},
      {"enc\n" K1 "\nmac\n" K2, false},
      {"enc=" K1 "0\nmac=" K2, false},
      {"enc=" K1 "\nmac=0F1E2D3C4B5A69788796A5B4C3D2E1", false},
      {"enc=" K1 "\nmac=" K2 "\nenc=" K2, false},
      {"enc/mac=" K1 "\nmac=" K2, false},
      {"enc=G0112233445566778899AABBCCDDEEFF\nmac=" K2, false},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    // Without an end, so that reading on is noticed
    size_t len = strlen(cases[i].text);
    uint8_t *text = malloc(len ? len : 1);
    card_keys_t keys;
    memcpy(text, cases[i].text, len);
    bool good = card_keys_read(text, len, &keys);
    CHECK(good == cases[i].good);
    CHECK(!good || (keys.enc[15] == 0xFF && keys.mac[15] == 0xF0));
    free(text);
  }
}

static void test_install(void) {
  name = "install";
  static uint8_t code[20000];
  for (size_t i = 0; i < sizeof(code); i++)
    code[i] = (uint8_t)(i * 7 + (i >> 8));
  gp_package_t package = {.package = (const uint8_t *)"SeedKeeper",
                          .package_len = 10,
                          .applet = (const uint8_t *)"SeedKeeper",
                          .applet_len = 11,
                          .code = code,
                          .code_len = sizeof(code)};
  volatile uint8_t percent;
  seedkeeper_info_t info;
  for (uint8_t scp = 2; scp <= 3; scp++) {
    for (int kind = 0; kind < 3; kind++) {
      for (int left_over = 0; left_over < 2; left_over++) {
        fake_card_new(false);
        fake_manager.scp = scp;
        fake_manager.left_over = left_over;
        ccid_sim = (ccid_sim_t){.kind = (ccid_sim_kind_t)kind};
        CHECK(seedkeeper_open(0, &info) == CARD_NO_APPLET);
        CHECK(ccid_connect(0) == CARD_OK);
        CHECK(gp_install(&package, &card_keys_usual, &percent) == CARD_OK &&
              percent == 100);
        CHECK(fake_manager.code_len == sizeof(code) &&
              !memcmp(fake_manager.code, code, sizeof(code)));
        CHECK(fake_manager.applet_len == 11 &&
              !memcmp(fake_manager.applet, "SeedKeeper", 11));
        CHECK(fake_manager.authenticated == 1 && !fake_manager.refused);
        CHECK(seedkeeper_open(0, &info) == CARD_OK && !info.set_up);
        seedkeeper_close();
      }
    }
    // Lengths around the ends of blocks
    for (size_t len = 470; len < 482; len++) {
      fake_card_new(false);
      fake_manager.scp = scp;
      package.code_len = len;
      CHECK(ccid_connect(0) == CARD_OK);
      CHECK(gp_install(&package, &card_keys_usual, &percent) == CARD_OK);
      CHECK(fake_manager.code_len == len);
      seedkeeper_close();
    }
    package.code_len = sizeof(code);

    // Not a blank card: its keys are not tried
    fake_card_new(false);
    fake_manager.scp = scp;
    card_keys_t keys;
    static const char message[] =
        "J3R\r\nCDKenc : 00112233445566778899aabbccddeeff\r\n"
        "CDKmac : 0F1E2D3C4B5A69788796A5B4C3D2E1F0\r\n"
        "CDKkek : FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF\r\n\r\nSCP02";
    CHECK(card_keys_read((const uint8_t *)message, strlen(message), &keys));
    CHECK(keys.enc[1] == 0x11 && keys.mac[15] == 0xF0);
    fake_manager.keys = keys;
    CHECK(ccid_connect(0) == CARD_OK);
    CHECK(gp_install(&package, &card_keys_usual, &percent) == CARD_OTHER_KEYS);
    CHECK(fake_manager.authenticated == 0);
    card_keys_t swapped;
    memcpy(swapped.enc, keys.mac, sizeof(keys.mac));
    memcpy(swapped.mac, keys.enc, sizeof(keys.enc));
    CHECK(gp_install(&package, &swapped, &percent) == CARD_OTHER_KEYS);
    CHECK(fake_manager.authenticated == 0);
    CHECK(gp_install(&package, &keys, &percent) == CARD_OK);
    CHECK(fake_manager.authenticated == 1 && !fake_manager.refused);
    seedkeeper_close();

    fake_card_new(false);
    fake_manager.scp = scp;
    fake_manager.room = 10000;
    CHECK(ccid_connect(0) == CARD_OK);
    CHECK(gp_install(&package, &card_keys_usual, &percent) == CARD_FULL);
    CHECK(seedkeeper_open(0, &info) == CARD_NO_APPLET);
    seedkeeper_close();
  }
  // Pulled out on the way, then again
  fake_card_new(false);
  ccid_sim = (ccid_sim_t){.unplug_after = 40};
  CHECK(ccid_connect(0) == CARD_OK);
  CHECK(gp_install(&package, &card_keys_usual, &percent) == CARD_NO_READER);
  seedkeeper_close();
  ccid_sim = (ccid_sim_t){0};
  CHECK(ccid_connect(0) == CARD_OK);
  CHECK(gp_install(&package, &card_keys_usual, &percent) == CARD_OK);
  seedkeeper_close();

  // Any other file
  fake_card_new(false);
  static uint8_t file[SEEDKEEPER_FILE_SIZE];
  CHECK(seedkeeper_install(file, sizeof(file), &card_keys_usual, &percent) ==
        CARD_NO_FILE);
  CHECK(seedkeeper_install(file, 10, &card_keys_usual, &percent) ==
        CARD_NO_FILE);
}

int main(void) {
  test_des();
  test_keys();
  test_install();
  test_atr();
  test_descriptors();
  test_use("commands", (ccid_sim_t){.kind = CCID_SIM_COMMANDS});
  test_use("T=1", (ccid_sim_t){.kind = CCID_SIM_T1});
  test_use("T=0", (ccid_sim_t){.kind = CCID_SIM_T0});
  test_use("T=1, slow", (ccid_sim_t){.kind = CCID_SIM_T1, .slow = true});
  for (int every = 2; every < 8; every++)
    test_use("T=1, damaged blocks",
             (ccid_sim_t){.kind = CCID_SIM_T1, .damage_every = every});
  test_foreign_items();
  test_damage();
  test_full();
  test_locked();
  test_absent();
  printf("smartcard: %d checks, %d failures\n", checks, failures);
  return failures != 0;
}
