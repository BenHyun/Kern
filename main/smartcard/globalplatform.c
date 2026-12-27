// Installing a program on a blank smart card

#include "globalplatform.h"
#include "../core/crypto_utils.h"
#include "ccid.h"
#include "des.h"
#include <stdbool.h>
#include <string.h>

#define CLA_GP 0x80
#define CLA_MAC 0x04
#define INS_INITIALIZE_UPDATE 0x50
#define INS_EXTERNAL_AUTHENTICATE 0x82
#define INS_INSTALL 0xE6
#define INS_LOAD 0xE8
#define INS_DELETE 0xE4

#define KEY 16
#define CHALLENGE 8
#define MAC 8
#define MAX_DATA (255 - MAC)
#define LOAD_BLOCK 240
#define MAX_AID 16

static const uint8_t blank_key[KEY] = {0x40, 0x41, 0x42, 0x43, 0x44, 0x45,
                                       0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B,
                                       0x4C, 0x4D, 0x4E, 0x4F};

typedef struct {
  uint8_t scp; // 2 or 3
  uint8_t mac_key[KEY];
  uint8_t chain[KEY]; // Last MAC, 8 bytes with SCP02
  bool chained;
  uint8_t manager[MAX_AID]; // Identifier of what runs the card
  size_t manager_len;
} session_t;

static bool aes_cbc(const uint8_t *key, const uint8_t *in, size_t len,
                    uint8_t *out) {
  const uint8_t iv[CRYPTO_AES_IV_SIZE] = {0};
  return crypto_aes128_cbc(key, true, iv, in, len, out) == CRYPTO_OK;
}

static void double_key(uint8_t k[KEY]) {
  uint8_t carry = k[0] >> 7;
  for (size_t i = 0; i < KEY; i++)
    k[i] = (uint8_t)(k[i] << 1 | (i + 1 < KEY ? k[i + 1] >> 7 : 0));
  if (carry)
    k[KEY - 1] ^= 0x87;
}

// AES-CMAC (RFC 4493) of a message that is not empty
static bool cmac(const uint8_t *key, const uint8_t *data, size_t len,
                 uint8_t out[KEY]) {
  uint8_t m[KEY + 5 + 255 + KEY] = {0}, x[sizeof(m)], k[KEY] = {0};
  size_t size = (len + KEY - 1) / KEY * KEY;
  if (!len || size > sizeof(m) || !aes_cbc(key, k, KEY, x))
    return false;
  memcpy(k, x, KEY);
  double_key(k);
  memcpy(m, data, len);
  if (len < size) {
    m[len] = 0x80;
    double_key(k);
  }
  for (size_t i = 0; i < KEY; i++)
    m[size - KEY + i] ^= k[i];
  if (!aes_cbc(key, m, size, x))
    return false;
  memcpy(out, x + size - KEY, KEY);
  return true;
}

// Triple DES in CBC mode over whole blocks, the last one kept
static void des2_mac(const uint8_t key[KEY], const uint8_t *data, size_t len,
                     uint8_t out[DES_BLOCK]) {
  uint8_t x[DES_BLOCK] = {0};
  for (size_t at = 0; at < len; at += DES_BLOCK) {
    for (size_t i = 0; i < DES_BLOCK; i++)
      x[i] ^= data[at + i];
    des2_encrypt(key, x, x);
  }
  memcpy(out, x, DES_BLOCK);
}

// MAC of a command as it is sent, chained to the one before
static bool command_mac(session_t *s, const uint8_t *command, size_t len) {
  if (s->scp == 3) {
    uint8_t m[KEY + 5 + 255];
    memcpy(m, s->chain, KEY);
    memcpy(m + KEY, command, len);
    return cmac(s->mac_key, m, KEY + len, s->chain);
  }
  uint8_t x[DES_BLOCK] = {0}, padded[5 + 255 + DES_BLOCK] = {0};
  if (s->chained)
    des_block(s->mac_key, true, s->chain, x);
  memcpy(padded, command, len);
  padded[len] = 0x80;
  size_t size = (len / DES_BLOCK + 1) * DES_BLOCK;
  for (size_t at = 0; at < size; at += DES_BLOCK) {
    for (size_t i = 0; i < DES_BLOCK; i++)
      x[i] ^= padded[at + i];
    if (at + DES_BLOCK == size)
      des2_encrypt(s->mac_key, x, x);
    else
      des_block(s->mac_key, true, x, x);
  }
  memcpy(s->chain, x, DES_BLOCK);
  s->chained = true;
  return true;
}

static card_status_t transmit(const uint8_t *command, size_t len,
                              uint8_t answer[CCID_MAX_RESPONSE], size_t *got,
                              uint16_t *sw) {
  card_status_t status =
      ccid_transmit(command, len, answer, CCID_MAX_RESPONSE, got);
  if (status != CARD_OK)
    return status;
  *got -= 2;
  *sw = (uint16_t)(answer[*got] << 8 | answer[*got + 1]);
  return CARD_OK;
}

static card_status_t send(session_t *s, uint8_t ins, uint8_t p1, uint8_t p2,
                          const uint8_t *data, size_t len, uint16_t *sw) {
  uint8_t command[CCID_MAX_COMMAND], answer[CCID_MAX_RESPONSE];
  size_t got = 0;
  if (len > MAX_DATA)
    return CARD_IO;
  command[0] = CLA_GP | CLA_MAC;
  command[1] = ins;
  command[2] = p1;
  command[3] = p2;
  command[4] = (uint8_t)(len + MAC);
  memcpy(command + 5, data, len);
  if (!command_mac(s, command, 5 + len))
    return CARD_IO;
  memcpy(command + 5 + len, s->chain, MAC);
  size_t total = 5 + len + MAC;
  if (ins != INS_EXTERNAL_AUTHENTICATE)
    command[total++] = 0; // An answer is expected, a byte of nothing
  return transmit(command, total, answer, &got, sw);
}

static card_status_t status_of(uint16_t sw) {
  switch (sw) {
  case 0x9000:
    return CARD_OK;
  case 0x6A84: // Not enough room
  case 0x6581:
    return CARD_FULL;
  default:
    return CARD_REFUSED;
  }
}

static card_status_t select_manager(session_t *s) {
  static const uint8_t select[] = {0x00, 0xA4, 0x04, 0x00, 0x00};
  uint8_t answer[CCID_MAX_RESPONSE];
  size_t got = 0;
  uint16_t sw = 0;
  card_status_t status = transmit(select, sizeof(select), answer, &got, &sw);
  if (status != CARD_OK)
    return status;
  // [6F, length, 84, length, identifier, ...]
  if (sw != 0x9000 || got < 5 || answer[0] != 0x6F || answer[2] != 0x84 ||
      answer[3] < 5 || answer[3] > MAX_AID || (size_t)4 + answer[3] > got)
    return CARD_REFUSED;
  s->manager_len = answer[3];
  memcpy(s->manager, answer + 4, s->manager_len);
  return CARD_OK;
}

// SCP03 key derivation, for up to one block
static bool derive(const uint8_t *key, uint8_t what, uint8_t bits,
                   const uint8_t context[2 * CHALLENGE], uint8_t out[KEY]) {
  uint8_t data[32] = {[11] = what, [14] = bits, [15] = 1};
  memcpy(data + 16, context, 2 * CHALLENGE);
  return cmac(key, data, sizeof(data), out);
}

static card_status_t authenticate(session_t *s) {
  uint8_t command[5 + CHALLENGE + 1] = {CLA_GP, INS_INITIALIZE_UPDATE, 0, 0,
                                        CHALLENGE};
  uint8_t *host = command + 5;
  uint8_t answer[CCID_MAX_RESPONSE], mine[KEY], proof[KEY];
  size_t got = 0;
  uint16_t sw = 0;
  if (crypto_random_bytes(host, CHALLENGE) != CRYPTO_OK)
    return CARD_IO;
  card_status_t status = transmit(command, sizeof(command), answer, &got, &sw);
  if (status != CARD_OK)
    return status;
  if (sw != 0x9000 || got < 28)
    return CARD_REFUSED;

  // [10 bytes about the key | version | protocol | ...]
  s->scp = answer[11];
  const uint8_t *card_proof;
  if (s->scp == 3 && (got == 29 || got == 32) && !(answer[12] & 0x01)) {
    // [options | challenge | proof | counter]
    uint8_t context[2 * CHALLENGE];
    memcpy(context, host, CHALLENGE);
    memcpy(context + CHALLENGE, answer + 13, CHALLENGE);
    card_proof = answer + 21;
    if (!derive(blank_key, 0x06, 0x80, context, s->mac_key) ||
        !derive(s->mac_key, 0x00, 0x40, context, mine) ||
        !derive(s->mac_key, 0x01, 0x40, context, proof))
      return CARD_IO;
  } else if (s->scp == 2 && got == 28) {
    // [counter | challenge | proof]
    const uint8_t *card = answer + 12;
    uint8_t enc_key[KEY];
    card_proof = answer + 20;
    for (int which = 0; which < 2; which++) {
      uint8_t data[KEY] = {0x01, which ? 0x01 : 0x82, card[0], card[1]};
      uint8_t *key = which ? s->mac_key : enc_key;
      des2_encrypt(blank_key, data, key);
      for (size_t i = 0; i < DES_BLOCK; i++)
        data[DES_BLOCK + i] ^= key[i];
      des2_encrypt(blank_key, data + DES_BLOCK, key + DES_BLOCK);
    }
    uint8_t block[24] = {[16] = 0x80};
    memcpy(block, host, CHALLENGE);
    memcpy(block + 8, card, CHALLENGE);
    des2_mac(enc_key, block, sizeof(block), mine);
    memcpy(block, card, CHALLENGE);
    memcpy(block + 8, host, CHALLENGE);
    des2_mac(enc_key, block, sizeof(block), proof);
  } else {
    return CARD_REFUSED;
  }
  if (memcmp(mine, card_proof, MAC) != 0)
    return CARD_OTHER_KEYS;

  // Commands are signed from here on. They need no encryption: the program is
  // public.
  status = send(s, INS_EXTERNAL_AUTHENTICATE, 0x01, 0x00, proof, MAC, &sw);
  if (status == CARD_OK && sw != 0x9000)
    status = CARD_OTHER_KEYS;
  return status;
}

static size_t put(uint8_t *out, size_t at, const uint8_t *data, size_t len) {
  out[at] = (uint8_t)len;
  memcpy(out + at + 1, data, len);
  return at + 1 + len;
}

static card_status_t start_load(session_t *s, const gp_package_t *package) {
  uint8_t data[2 * (1 + MAX_AID) + 3] = {0};
  size_t len = put(data, 0, package->package, package->package_len);
  len = put(data, len, s->manager, s->manager_len);
  len += 3; // No hash, parameters or token
  uint16_t sw = 0;
  card_status_t status = send(s, INS_INSTALL, 0x02, 0, data, len, &sw);
  if (status != CARD_OK || sw == 0x9000)
    return status;

  // Left over from before? Without `related objects`, a program in use stays.
  uint8_t old[2 + MAX_AID] = {0x4F};
  size_t old_len = put(old, 1, package->package, package->package_len);
  uint16_t deleted = 0;
  status = send(s, INS_DELETE, 0, 0, old, old_len, &deleted);
  if (status != CARD_OK)
    return status;
  if (deleted != 0x9000)
    return status_of(sw);
  status = send(s, INS_INSTALL, 0x02, 0, data, len, &sw);
  return status == CARD_OK ? status_of(sw) : status;
}

static card_status_t load(session_t *s, const gp_package_t *package,
                          volatile uint8_t *percent) {
  // [C4 | length | code], cut into blocks
  uint8_t head[4] = {0xC4, 0x82, (uint8_t)(package->code_len >> 8),
                     (uint8_t)package->code_len};
  size_t total = sizeof(head) + package->code_len;
  if (package->code_len < 0x100 || package->code_len > 0xFFFF ||
      total > (size_t)256 * LOAD_BLOCK)
    return CARD_IO;
  uint8_t block[LOAD_BLOCK], number = 0;
  for (size_t at = 0; at < total; number++) {
    size_t len = total - at < LOAD_BLOCK ? total - at : LOAD_BLOCK;
    if (at == 0) {
      memcpy(block, head, sizeof(head));
      memcpy(block + sizeof(head), package->code, len - sizeof(head));
    } else {
      memcpy(block, package->code + at - sizeof(head), len);
    }
    at += len;
    uint16_t sw = 0;
    card_status_t status =
        send(s, INS_LOAD, at == total ? 0x80 : 0x00, number, block, len, &sw);
    if (status == CARD_OK)
      status = status_of(sw);
    if (status != CARD_OK)
      return status;
    *percent = (uint8_t)(at * 95 / total);
  }
  return CARD_OK;
}

static card_status_t make_selectable(session_t *s,
                                     const gp_package_t *package) {
  static const uint8_t rest[] = {1, 0x00, 2, 0xC9, 0x00, 0};
  uint8_t data[3 * (1 + MAX_AID) + sizeof(rest)];
  size_t len = put(data, 0, package->package, package->package_len);
  len = put(data, len, package->applet, package->applet_len);
  len = put(data, len, package->applet, package->applet_len);
  memcpy(data + len, rest, sizeof(rest)); // No privileges or parameters
  uint16_t sw = 0;
  card_status_t status =
      send(s, INS_INSTALL, 0x0C, 0, data, len + sizeof(rest), &sw);
  return status == CARD_OK ? status_of(sw) : status;
}

card_status_t gp_install(const gp_package_t *package,
                         volatile uint8_t *percent) {
  session_t s = {0};
  *percent = 0;
  if (package->package_len > MAX_AID || package->applet_len > MAX_AID)
    return CARD_IO;
  card_status_t status = select_manager(&s);
  if (status == CARD_OK)
    status = authenticate(&s);
  if (status == CARD_OK)
    status = start_load(&s, package);
  if (status == CARD_OK)
    status = load(&s, package, percent);
  if (status == CARD_OK)
    status = make_selectable(&s, package);
  if (status == CARD_OK)
    *percent = 100;
  return status;
}
