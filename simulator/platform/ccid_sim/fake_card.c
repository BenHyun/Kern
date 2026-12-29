// A pretend smart card with the SeedKeeper applet

#include "fake_card.h"
#include "core/crypto_utils.h"
#include "fake_manager.h"
#include <kern_wally.h>
#include <string.h>
#include <wally_core.h>
#include <wally_crypto.h>

#define MAX_ITEMS 24
#define ITEM_HEADER 13
#define CHUNK 128

typedef struct {
  bool used;
  uint16_t id;
  uint8_t header[ITEM_HEADER + 127];
  uint8_t secret[256];
  size_t len;
} item_t;

static struct {
  bool blank; // No applet
  bool set_up;
  uint8_t pin[16], puk[16];
  uint8_t pin_len, puk_len, pin_max, pin_tries, puk_tries;
  uint16_t next_id;
  item_t items[MAX_ITEMS];
  // Until the power goes off
  bool selected, channel, verified;
  uint8_t key[16], mac_key[20];
  uint32_t counter;
  item_t *open; // Being written or read
  size_t read;
  size_t listed;
} c;

void fake_card_new(bool applet) {
  memset(&c, 0, sizeof(c));
  c.blank = !applet;
  fake_manager_new();
}

void fake_card_power_on(void) {
  c.selected = c.channel = c.verified = false;
  c.open = NULL;
  fake_manager_power_on();
}

static size_t word(uint8_t *out, size_t at, uint16_t sw) {
  out[at] = (uint8_t)(sw >> 8);
  out[at + 1] = (uint8_t)sw;
  return at + 2;
}

static item_t *new_item(void) {
  for (size_t i = 0; i < MAX_ITEMS; i++)
    if (!c.items[i].used) {
      memset(&c.items[i], 0, sizeof(c.items[i]));
      c.items[i].used = true;
      c.items[i].id = c.next_id++;
      return &c.items[i];
    }
  return NULL;
}

static bool sign_item(item_t *item) {
  uint8_t hash[32];
  if (crypto_sha256(item->secret, item->len, hash) != CRYPTO_OK)
    return false;
  memcpy(item->header + 6, hash, 4);
  return true;
}

void fake_card_add(uint8_t type, uint8_t subtype, uint8_t rights,
                   const char *label, const void *secret, size_t len) {
  item_t *item = new_item();
  if (!item || len > sizeof(item->secret) || strlen(label) > 127)
    return;
  item->header[0] = type;
  item->header[2] = rights;
  item->header[10] = subtype;
  item->header[12] = (uint8_t)strlen(label);
  memcpy(item->header + ITEM_HEADER, label, strlen(label));
  memcpy(item->secret, secret, len);
  item->len = len;
  (void)sign_item(item);
}

void fake_card_damage(void) {
  for (size_t i = 0; i < MAX_ITEMS; i++)
    if (c.items[i].used) {
      c.items[i].secret[70] ^= 1;
      return;
    }
}

static uint16_t check_code(const uint8_t *code, uint8_t len, uint8_t *tries,
                           const uint8_t *data, size_t data_len) {
  if (data_len < 4 || data_len > 16)
    return 0x9C0F;
  if (!*tries)
    return 0x9C0C;
  if (data_len != len || memcmp(code, data, len) != 0) {
    --*tries;
    return (uint16_t)(0x63C0 + *tries);
  }
  return 0x9000;
}

static size_t put_item(uint8_t *out, const item_t *item) {
  size_t len = ITEM_HEADER + item->header[12];
  word(out, 0, item->id);
  memcpy(out + 2, item->header, len);
  return word(out, 2 + len, 0x9000);
}

static uint16_t set_up(const uint8_t *d, size_t len) {
  size_t at = 1u + d[0];
  uint8_t pin_max = d[at], puk_max = d[at + 1];
  at += 2;
  if (d[at] < 4 || d[at] > 16)
    return 0x9C0F;
  c.pin_len = d[at];
  memcpy(c.pin, d + at + 1, c.pin_len);
  at += 1u + c.pin_len;
  c.puk_len = d[at];
  memcpy(c.puk, d + at + 1, c.puk_len);
  at += 1u + c.puk_len + 2;
  at += 1u + d[at]; // Unused pair
  at += 1u + d[at];
  if (at + 7 != len)
    return 0x6700;
  c.pin_max = c.pin_tries = pin_max;
  c.puk_tries = puk_max;
  c.set_up = true;
  return 0x9000;
}

// What arrives through the encrypted channel, once decrypted
static size_t inner(const uint8_t *in, size_t len, uint8_t *out) {
  uint8_t ins = in[1], step = in[3];
  const uint8_t *d = in + 5;
  size_t n = in[4];
  if (len < 5 || n != len - 5)
    return word(out, 0, 0x6700);
  if (!c.set_up && ins != 0x2A)
    return word(out, 0, 0x9C04);

  switch (ins) {
  case 0x2A:
    return word(out, 0, c.set_up ? 0x9C07 : set_up(d, n));
  case 0x42: {
    uint16_t sw = check_code(c.pin, c.pin_len, &c.pin_tries, d, n);
    c.verified = sw == 0x9000;
    if (c.verified)
      c.pin_tries = c.pin_max;
    return word(out, 0, sw);
  }
  case 0x46: {
    if (c.pin_tries)
      return word(out, 0, 0x9C03);
    uint16_t sw = check_code(c.puk, c.puk_len, &c.puk_tries, d, n);
    if (sw == 0x9000)
      c.pin_tries = c.pin_max;
    if (!c.puk_tries) {
      fake_card_new(true);
      sw = 0xFF00;
    }
    return word(out, 0, sw);
  }
  }
  if (!c.verified)
    return word(out, 0, 0x9C06);

  switch (ins) {
  case 0xA1:
    if (step == 1) {
      if (n < ITEM_HEADER || n != ITEM_HEADER + 2u + d[12])
        return word(out, 0, 0x9C0F);
      c.open = new_item();
      if (!c.open)
        return word(out, 0, 0x9C01);
      memcpy(c.open->header, d, ITEM_HEADER + d[12]);
      return word(out, 0, 0x9000);
    }
    if (!c.open || n < 2 || n != 2u + (d[0] << 8 | d[1]) ||
        c.open->len + n - 2 > sizeof(c.open->secret))
      return word(out, 0, 0x9C30);
    memcpy(c.open->secret + c.open->len, d + 2, n - 2);
    c.open->len += n - 2;
    if (step != 3)
      return word(out, 0, 0x9000);
    if (!sign_item(c.open))
      return word(out, 0, 0x6F00);
    word(out, 0, c.open->id);
    memcpy(out + 2, c.open->header + 6, 4);
    c.open = NULL;
    return word(out, 6, 0x9000);
  case 0xA2: {
    if (step == 1) {
      c.open = NULL;
      for (size_t i = 0; i < MAX_ITEMS; i++)
        if (c.items[i].used && c.items[i].id == (d[0] << 8 | d[1]))
          c.open = &c.items[i];
      if (!c.open)
        return word(out, 0, 0x9C08);
      if ((c.open->header[2] & 3) != 1) {
        c.open = NULL;
        return word(out, 0, 0x9C31);
      }
      c.read = 0;
      return put_item(out, c.open);
    }
    if (!c.open)
      return word(out, 0, 0x9C30);
    size_t left = c.open->len - c.read;
    bool last = left < CHUNK;
    size_t chunk = last ? left : CHUNK;
    word(out, 0, (uint16_t)chunk);
    memcpy(out + 2, c.open->secret + c.read, chunk);
    c.read += chunk;
    if (!last)
      return word(out, 2 + chunk, 0x9000);
    word(out, 2 + chunk, 71); // Signature, which Kern does not look at
    memset(out + 4 + chunk, 0x30, 71);
    c.open = NULL;
    return word(out, 4 + chunk + 71, 0x9000);
  }
  case 0xA5:
    for (size_t i = 0; i < MAX_ITEMS; i++)
      if (c.items[i].used && c.items[i].id == (d[0] << 8 | d[1])) {
        memset(&c.items[i], 0, sizeof(c.items[i]));
        return word(out, 0, 0x9000);
      }
    return word(out, 0, 0x9C08);
  case 0xA6:
    if (step == 1) // The latest first
      c.listed = MAX_ITEMS;
    while (c.listed > 0 && !c.items[c.listed - 1].used)
      c.listed--;
    if (c.listed == 0)
      return word(out, 0, 0x9C12);
    return put_item(out, &c.items[--c.listed]);
  }
  return word(out, 0, 0x6D00);
}

static size_t start_channel(const uint8_t *d, size_t len, uint8_t *out) {
  uint8_t secret[32], point[33], shared[32], derived[20];
  if (len != 65 || crypto_random_bytes(secret, 32) != CRYPTO_OK ||
      wally_ec_public_key_from_private_key(secret, 32, point, 33) != WALLY_OK ||
      kern_ecdh_x(d, 65, secret, shared, 32) != WALLY_OK ||
      crypto_hmac_sha1(shared, 32, (const uint8_t *)"sc_key", 6, derived) !=
          CRYPTO_OK ||
      crypto_hmac_sha1(shared, 32, (const uint8_t *)"sc_mac", 6, c.mac_key) !=
          CRYPTO_OK)
    return word(out, 0, 0x6F00);
  memcpy(c.key, derived, 16);
  c.counter = 0;
  c.channel = true;
  word(out, 0, 32);
  memcpy(out + 2, point + 1, 32);
  return word(out, 34, 0x9000);
}

static size_t through_channel(const uint8_t *d, size_t len, uint8_t *out) {
  uint8_t clear[256], answer[FAKE_CARD_MAX_RESPONSE], mac[20], padded[256];
  if (!c.channel)
    return word(out, 0, 0x9C21);
  size_t size = len >= 18 ? (size_t)(d[16] << 8 | d[17]) : 0;
  if (!size || size % 16 || len != 18 + size + 2 + 20)
    return word(out, 0, 0x6700);
  uint32_t counter = (uint32_t)d[12] << 24 | (uint32_t)d[13] << 16 |
                     (uint32_t)d[14] << 8 | d[15];
  if (counter <= c.counter || !(counter & 1))
    return word(out, 0, 0x9C22);
  c.counter = counter;
  if (crypto_hmac_sha1(c.mac_key, 20, d, 18 + size, mac) != CRYPTO_OK ||
      memcmp(mac, d + 18 + size + 2, 20) != 0)
    return word(out, 0, 0x9C23);
  if (crypto_aes128_cbc(c.key, false, d, d + 18, size, clear) != CRYPTO_OK)
    return word(out, 0, 0x6F00);
  size = crypto_pkcs7_unpad(clear, size);

  size_t got = inner(clear, size, answer);
  if (got == 2) {
    memcpy(out, answer, 2);
    return 2;
  }
  size = crypto_pkcs7_pad(answer, got - 2, padded, sizeof(padded));
  if (!size || 18 + size > 256 || crypto_random_bytes(out, 16) != CRYPTO_OK ||
      crypto_aes128_cbc(c.key, true, out, padded, size, out + 18) != CRYPTO_OK)
    return word(out, 0, 0x6F00);
  word(out, 16, (uint16_t)size);
  memcpy(out + 18 + size, answer + got - 2, 2);
  return 18 + size + 2;
}

size_t fake_card_command(const uint8_t *in, size_t len,
                         uint8_t out[FAKE_CARD_MAX_RESPONSE]) {
  if (len < 4)
    return word(out, 0, 0x6700);
  size_t n = len > 5 ? in[4] : 0;
  if (5 + n > len && len > 5)
    return word(out, 0, 0x6700);
  if (in[0] == 0x00 && in[1] == 0xA4) {
    if (!n)
      return fake_manager_command(in, len, out);
    if (c.blank && fake_manager.applet_len)
      c.blank = false; // Installed since
    c.selected = !c.blank && n == 10 && memcmp(in + 5, "SeedKeeper", 10) == 0;
    return word(out, 0, c.selected ? 0x9000 : 0x6A82);
  }
  if (!c.selected)
    return fake_manager_command(in, len, out);
  if (in[0] != 0xB0)
    return word(out, 0, 0x6E00);
  switch (in[1]) {
  case 0x3C: {
    const uint8_t status[] = {
        0, 2, 0, 2, c.pin_tries, c.puk_tries, 0, 0, 0, 1, c.set_up, 1, 0};
    memcpy(out, status, sizeof(status));
    return word(out, sizeof(status), 0x9000);
  }
  case 0x81:
    return start_channel(in + 5, n, out);
  case 0x82:
    return through_channel(in + 5, n, out);
  default:
    return word(out, 0, 0x9C20);
  }
}
