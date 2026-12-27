// The part of a pretend blank card that takes new programs

#include "fake_manager.h"
#include "core/crypto_utils.h"
#include "smartcard/des.h"
#include <string.h>

fake_manager_t fake_manager;

static const uint8_t manager[] = {0xA0, 0, 0, 1, 0x51, 0, 0, 0};
static const uint8_t package[] = "SeedKeeper";

static struct {
  uint8_t mac_key[16], enc_key[16], chain[16];
  uint8_t host[8], card[8]; // The counter and the challenge with SCP02
  bool asked, open;
  bool has_package, loading;
  size_t expected, at; // With the header of the load file
  unsigned block;
} m;

void fake_manager_new(void) {
  memset(&fake_manager, 0, sizeof(fake_manager));
  memset(&m, 0, sizeof(m));
  fake_manager.scp = 3;
  fake_manager.room = sizeof(fake_manager.code);
}

void fake_manager_power_on(void) { m.asked = m.open = m.loading = false; }

static size_t word(uint8_t *out, size_t at, uint16_t sw) {
  out[at] = (uint8_t)(sw >> 8);
  out[at + 1] = (uint8_t)sw;
  return at + 2;
}

static void aes(const uint8_t *key, const uint8_t in[16], uint8_t out[16]) {
  const uint8_t iv[16] = {0};
  uint8_t copy[16];
  memcpy(copy, in, 16);
  if (crypto_aes128_cbc(key, true, iv, copy, 16, out) != CRYPTO_OK)
    memset(out, 0, 16);
}

static void cmac(const uint8_t *key, const uint8_t *data, size_t len,
                 uint8_t out[16]) {
  uint8_t sub[16] = {0}, x[16] = {0};
  aes(key, sub, sub);
  for (int times = len % 16 ? 2 : 1; times; times--) {
    int top = sub[0] >> 7;
    for (int i = 0; i < 15; i++)
      sub[i] = (uint8_t)(sub[i] << 1 | sub[i + 1] >> 7);
    sub[15] = (uint8_t)(sub[15] << 1 ^ (top ? 0x87 : 0));
  }
  for (size_t at = 0; at < len; at += 16) {
    size_t n = len - at < 16 ? len - at : 16;
    for (size_t i = 0; i < n; i++)
      x[i] ^= data[at + i];
    if (n < 16)
      x[n] ^= 0x80;
    if (at + 16 >= len)
      for (size_t i = 0; i < 16; i++)
        x[i] ^= sub[i];
    aes(key, x, x);
  }
  memcpy(out, x, 16);
}

static void des_cbc(const uint8_t *key, const uint8_t *in, size_t len,
                    uint8_t *out, bool all) {
  uint8_t x[8] = {0};
  for (size_t at = 0; at < len; at += 8) {
    for (int i = 0; i < 8; i++)
      x[i] ^= in[at + i];
    des2_encrypt(key, x, x);
    memcpy(out + (all ? at : 0), x, 8);
  }
}

// 0: that the card has the key, 1: that the other side does
static void prove(uint8_t which, uint8_t out[16]) {
  uint8_t data[32] = {[11] = which, [14] = 0x40, [15] = 1};
  if (fake_manager.scp == 3) {
    memcpy(data + 16, m.host, 8);
    memcpy(data + 24, m.card, 8);
    cmac(m.mac_key, data, 32, out);
  } else {
    uint8_t text[24] = {0};
    memcpy(text, which ? m.card : m.host, 8);
    memcpy(text + 8, which ? m.host : m.card, 8);
    text[16] = 0x80;
    des_cbc(m.enc_key, text, 24, out, false);
  }
}

static size_t initialize_update(const uint8_t *in, uint8_t *out) {
  uint8_t key[16], proof[16];
  for (int i = 0; i < 16; i++)
    key[i] = (uint8_t)(0x40 + i + (fake_manager.other_keys ? 1 : 0));
  memcpy(m.host, in + 5, 8);
  if (crypto_random_bytes(m.card, 8) != CRYPTO_OK)
    return word(out, 0, 0x6F00);
  memset(m.chain, 0, sizeof(m.chain));
  memset(out, 0x11, 10);
  out[10] = 0xFF;
  out[11] = fake_manager.scp;
  m.asked = true;
  m.open = false;
  if (fake_manager.scp == 3) {
    uint8_t data[32] = {[11] = 0x06, [14] = 0x80, [15] = 1};
    memcpy(data + 16, m.host, 8);
    memcpy(data + 24, m.card, 8);
    cmac(key, data, 32, m.mac_key);
    prove(0, proof);
    out[12] = 0x70;
    memcpy(out + 13, m.card, 8);
    memcpy(out + 21, proof, 8);
    memset(out + 29, 0, 3);
    return word(out, 32, 0x9000);
  }
  uint8_t data[16] = {0x01, 0x82, m.card[0], m.card[1]};
  des_cbc(key, data, 16, m.enc_key, true);
  data[1] = 0x01;
  des_cbc(key, data, 16, m.mac_key, true);
  prove(0, proof);
  memcpy(out + 12, m.card, 8);
  memcpy(out + 20, proof, 8);
  return word(out, 28, 0x9000);
}

static bool signed_right(const uint8_t *in, size_t len) {
  if (len < 13 || !(in[0] & 4))
    return false;
  size_t body = len - 8;
  uint8_t text[16 + 260 + 8] = {0};
  if (fake_manager.scp == 3) {
    memcpy(text, m.chain, 16);
    memcpy(text + 16, in, body);
    cmac(m.mac_key, text, 16 + body, m.chain);
  } else {
    static const uint8_t none[8];
    uint8_t x[8];
    if (memcmp(m.chain, none, 8) != 0)
      des_block(m.mac_key, true, m.chain, x);
    else
      memset(x, 0, 8);
    memcpy(text, in, body);
    text[body] = 0x80;
    size_t size = body / 8 * 8 + 8;
    for (size_t at = 0; at < size; at += 8) {
      for (int i = 0; i < 8; i++)
        x[i] ^= text[at + i];
      des_block(m.mac_key, true, x, x);
    }
    des_block(m.mac_key + 8, false, x, x);
    des_block(m.mac_key, true, x, m.chain);
  }
  return memcmp(m.chain, in + body, 8) == 0;
}

static uint16_t install(const uint8_t *d, size_t len, uint8_t step) {
  size_t package_len = d[0];
  if (package_len != sizeof(package) - 1 ||
      memcmp(d + 1, package, package_len) != 0)
    return 0x6A80;
  size_t at = 1 + package_len;
  if (step == 0x02) {
    if (d[at] && (d[at] != sizeof(manager) ||
                  memcmp(d + at + 1, manager, sizeof(manager)) != 0))
      return 0x6A88;
    at += 1u + d[at];
    if (at + 3 != len || d[at] || d[at + 1] || d[at + 2])
      return 0x6A80;
    if (m.has_package || fake_manager.left_over)
      return 0x6985;
    m.loading = true;
    m.at = m.block = 0;
    m.expected = 0;
    return 0x9000;
  }
  if (step != 0x0C || !m.has_package)
    return 0x6A88;
  at += 1u + d[at]; // The applet in the package
  fake_manager.applet_len = d[at];
  if (d[at] > 16)
    return 0x6A80;
  memcpy(fake_manager.applet, d + at + 1, d[at]);
  at += 1u + d[at];
  static const uint8_t rest[] = {1, 0, 2, 0xC9, 0, 0};
  if (len != at + sizeof(rest) || memcmp(d + at, rest, sizeof(rest)) != 0) {
    fake_manager.applet_len = 0;
    return 0x6A80;
  }
  return 0x9000;
}

static uint16_t load(const uint8_t *d, size_t len, bool last, uint8_t number) {
  if (!m.loading || number != (uint8_t)m.block)
    return 0x6985;
  if (!m.block++) {
    if (len < 4 || d[0] != 0xC4 || d[1] != 0x82)
      return 0x6A80;
    m.expected = (size_t)d[2] << 8 | d[3];
    d += 4;
    len -= 4;
  }
  if (m.at + len > fake_manager.room || m.at + len > m.expected)
    return 0x6A84;
  memcpy(fake_manager.code + m.at, d, len);
  m.at += len;
  if (last != (m.at == m.expected))
    return 0x6A80;
  if (last) {
    fake_manager.code_len = m.at;
    m.has_package = true;
    m.loading = false;
  }
  return 0x9000;
}

size_t fake_manager_command(const uint8_t *in, size_t len, uint8_t *out) {
  if (in[0] == 0x00 && in[1] == 0xA4) {
    static const uint8_t answer[] = {0x6F, 0x10, 0x84, 0x08, 0xA0, 0,
                                     0,    1,    0x51, 0,    0,    0,
                                     0xA5, 0x04, 0x9F, 0x65, 0x01, 0xFF};
    memcpy(out, answer, sizeof(answer));
    return word(out, sizeof(answer), 0x9000);
  }
  if (in[0] == 0x80 && in[1] == 0x50 && len >= 13)
    return initialize_update(in, out);
  if (in[0] == 0x84 && in[1] == 0x82) {
    uint8_t proof[16];
    fake_manager.authenticated++;
    prove(1, proof);
    m.open = m.asked && signed_right(in, len) && !memcmp(proof, in + 5, 8);
    m.asked = false;
    if (!m.open)
      fake_manager.refused++;
    return word(out, 0, m.open ? 0x9000 : 0x6300);
  }
  if (!(in[0] & 0x80))
    return word(out, 0, 0x6E00);
  if (!m.open)
    return word(out, 0, 0x6982);
  if (len < 13 || in[4] < 8 || len < 5u + in[4])
    return word(out, 0, 0x6700);
  len = 5u + in[4]; // Without the expected length
  if (!signed_right(in, len)) {
    m.open = false;
    return word(out, 0, 0x6988);
  }
  size_t size = len - 13;
  uint16_t sw;
  switch (in[1]) {
  case 0xE4:
    if (!m.has_package && !fake_manager.left_over)
      return word(out, 0, 0x6A88);
    m.has_package = fake_manager.left_over = false;
    out[0] = 0;
    return word(out, 1, 0x9000);
  case 0xE6:
    sw = install(in + 5, size, in[2]);
    break;
  case 0xE8:
    sw = load(in + 5, size, in[2] & 0x80, in[3]);
    break;
  default:
    return word(out, 0, 0x6D00);
  }
  out[0] = 0;
  return word(out, sw == 0x9000 ? 1 : 0, sw);
}
