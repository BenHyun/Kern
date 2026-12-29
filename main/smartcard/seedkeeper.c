// Mnemonics on a smart card that runs the SeedKeeper applet

#include "seedkeeper.h"
#include "../core/crypto_utils.h"
#include "../utils/secure_mem.h"
#include "ccid.h"
#include "secure_memory.h"
#include <kern_wally.h>
#include <string.h>
#include <wally_bip39.h>
#include <wally_core.h>
#include <wally_crypto.h>

#define CLA 0xB0
#define INS_SETUP 0x2A
#define INS_STATUS 0x3C
#define INS_VERIFY_PIN 0x42
#define INS_UNBLOCK_PIN 0x46
#define INS_START_CHANNEL 0x81
#define INS_CHANNEL 0x82
#define INS_IMPORT 0xA1
#define INS_EXPORT 0xA2
#define INS_RESET_SECRET 0xA5
#define INS_LIST 0xA6

#define STEP_FIRST 1
#define STEP_NEXT 2
#define STEP_LAST 3
#define PLAIN 1 // Within the encrypted channel

#define SW_OK 0x9000
#define SW_NOT_FOUND 0x9C08
#define SW_SEQUENCE_END 0x9C12

#define TYPE_MASTERSEED 0x10
#define SUBTYPE_BIP39 0x01
#define TYPE_MNEMONIC 0x30
#define WORDLIST_ENGLISH 0x00

#define ITEM_HEADER 13
#define SEED_SIZE 64
#define MAX_ENTROPY 32
#define MAX_SECRET 512
#define MAX_ITEMS_SEEN 512

// What fits into one command after encryption
#define MAX_INNER 207
#define MAX_INNER_DATA (MAX_INNER - 5)

static struct {
  bool channel;
  uint8_t key[CRYPTO_AES128_KEY_SIZE];
  uint8_t mac_key[CRYPTO_SHA1_SIZE];
  uint32_t counter;
  uint8_t version_major, version_minor;
  uint8_t pin_tries;
  uint8_t in[CCID_MAX_RESPONSE]; // Last answer, decrypted
  size_t in_len;
} s;

static void put16(uint8_t *p, size_t value) {
  p[0] = (uint8_t)(value >> 8);
  p[1] = (uint8_t)value;
}

static size_t get16(const uint8_t *p) { return (size_t)p[0] << 8 | p[1]; }

static card_status_t status_of(uint16_t sw) {
  if ((sw & 0xFFF0) == 0x63C0)
    return (sw & 0x0F) ? CARD_WRONG_PIN : CARD_LOCKED;
  switch (sw) {
  case SW_OK:
    return CARD_OK;
  case 0x9C0C:
    return CARD_LOCKED;
  case 0x9C01:
    return CARD_FULL;
  case SW_NOT_FOUND:
    return CARD_NOT_FOUND;
  case 0x9C31:
    return CARD_NOT_ALLOWED;
  case 0x6D00: // Unknown instruction
  case 0x9C05:
    return CARD_TOO_OLD;
  case 0x6A82:
  case 0x6A81:
  case 0x6999:
    return CARD_NO_APPLET;
  default:
    return CARD_REFUSED;
  }
}

// Sends a command as it is, and leaves the answer in s.in
static card_status_t send_plain(const uint8_t *command, size_t len,
                                uint16_t *sw) {
  s.in_len = 0;
  size_t got = 0;
  card_status_t status = ccid_transmit(command, len, s.in, sizeof(s.in), &got);
  if (status != CARD_OK)
    return status;
  *sw = (uint16_t)get16(s.in + got - 2);
  s.in_len = got - 2;
  return CARD_OK;
}

// Sends a command through the encrypted channel, likewise
static card_status_t send(uint8_t ins, uint8_t p1, uint8_t p2,
                          const uint8_t *data, size_t len, uint16_t *sw) {
  uint8_t inner[MAX_INNER], padded[MAX_INNER + 1];
  uint8_t out[CCID_MAX_COMMAND], clear[CCID_MAX_RESPONSE];
  card_status_t status = CARD_IO;
  if (!s.channel || len > MAX_INNER_DATA)
    return CARD_IO;

  inner[0] = CLA;
  inner[1] = ins;
  inner[2] = p1;
  inner[3] = p2;
  inner[4] = (uint8_t)len;
  if (len)
    memcpy(inner + 5, data, len);
  size_t padded_len = crypto_pkcs7_pad(inner, 5 + len, padded, sizeof(padded));

  // [IV | size | what is encrypted | size | MAC of all before]
  uint8_t *iv = out + 5;
  uint8_t *body = iv + CRYPTO_AES_IV_SIZE;
  uint8_t *mac = body + 2 + padded_len;
  if (!padded_len || crypto_random_bytes(iv, 12) != CRYPTO_OK)
    goto done;
  put16(iv + 12, s.counter >> 16);
  put16(iv + 14, s.counter & 0xFFFF);
  s.counter += 2;
  put16(body, padded_len);
  if (crypto_aes128_cbc(s.key, true, iv, padded, padded_len, body + 2) !=
          CRYPTO_OK ||
      crypto_hmac_sha1(s.mac_key, sizeof(s.mac_key), iv, (size_t)(mac - iv),
                       mac + 2) != CRYPTO_OK)
    goto done;
  put16(mac, CRYPTO_SHA1_SIZE);
  size_t out_len = (size_t)(mac + 2 + CRYPTO_SHA1_SIZE - out);
  out[0] = CLA;
  out[1] = INS_CHANNEL;
  out[2] = out[3] = 0;
  out[4] = (uint8_t)(out_len - 5);

  status = send_plain(out, out_len, sw);
  if (status != CARD_OK || !s.in_len)
    goto done;

  // [IV | size | what is encrypted]
  status = CARD_BAD_DATA;
  size_t size =
      s.in_len >= CRYPTO_AES_IV_SIZE + 2 ? get16(s.in + CRYPTO_AES_IV_SIZE) : 0;
  if (!size || size % CRYPTO_AES_BLOCK_SIZE ||
      CRYPTO_AES_IV_SIZE + 2 + size > s.in_len ||
      crypto_aes128_cbc(s.key, false, s.in, s.in + CRYPTO_AES_IV_SIZE + 2, size,
                        clear) != CRYPTO_OK)
    goto done;
  size = crypto_pkcs7_unpad(clear, size);
  if (!size)
    goto done;
  memcpy(s.in, clear, size);
  s.in_len = size;
  status = CARD_OK;

done:
  if (status != CARD_OK)
    s.channel = false;
  secure_memzero(inner, sizeof(inner));
  secure_memzero(padded, sizeof(padded));
  secure_memzero(clear, sizeof(clear));
  return status;
}

static card_status_t ask(uint8_t ins, uint8_t p1, uint8_t p2,
                         const uint8_t *data, size_t len) {
  uint16_t sw = 0;
  card_status_t status = send(ins, p1, p2, data, len, &sw);
  return status == CARD_OK ? status_of(sw) : status;
}

// --- Opening -------------------------------------------------------------

static card_status_t start_channel(void) {
  uint8_t secret[EC_PRIVATE_KEY_LEN], compressed[EC_PUBLIC_KEY_LEN];
  uint8_t card_key[EC_PUBLIC_KEY_LEN], shared[32], derived[CRYPTO_SHA1_SIZE];
  uint8_t command[5 + EC_PUBLIC_KEY_UNCOMPRESSED_LEN] = {
      CLA, INS_START_CHANNEL, 0, 0, EC_PUBLIC_KEY_UNCOMPRESSED_LEN};
  card_status_t status = CARD_IO;
  uint16_t sw = 0;

  if (crypto_random_bytes(secret, sizeof(secret)) != CRYPTO_OK ||
      wally_ec_private_key_verify(secret, sizeof(secret)) != WALLY_OK ||
      wally_ec_public_key_from_private_key(secret, sizeof(secret), compressed,
                                           sizeof(compressed)) != WALLY_OK ||
      wally_ec_public_key_decompress(
          compressed, sizeof(compressed), command + 5,
          EC_PUBLIC_KEY_UNCOMPRESSED_LEN) != WALLY_OK)
    goto done;
  status = send_plain(command, sizeof(command), &sw);
  if (status == CARD_OK)
    status = status_of(sw);
  if (status != CARD_OK)
    goto done;

  // The card sends the x coordinate only. Both points that have it lead to the
  // same shared one.
  status = CARD_BAD_DATA;
  if (s.in_len < 2 + 32 || get16(s.in) != 32)
    goto done;
  card_key[0] = 0x02;
  memcpy(card_key + 1, s.in + 2, 32);
  if (kern_ecdh_x(card_key, sizeof(card_key), secret, shared, sizeof(shared)) !=
          WALLY_OK ||
      crypto_hmac_sha1(shared, sizeof(shared), (const uint8_t *)"sc_key", 6,
                       derived) != CRYPTO_OK ||
      crypto_hmac_sha1(shared, sizeof(shared), (const uint8_t *)"sc_mac", 6,
                       s.mac_key) != CRYPTO_OK)
    goto done;
  memcpy(s.key, derived, sizeof(s.key));
  s.counter = 1;
  s.channel = true;
  status = CARD_OK;

done:
  secure_memzero(secret, sizeof(secret));
  secure_memzero(shared, sizeof(shared));
  secure_memzero(derived, sizeof(derived));
  return status;
}

card_status_t seedkeeper_open(uint32_t timeout_ms, seedkeeper_info_t *info) {
  static const uint8_t select[] = {0x00, 0xA4, 0x04, 0x00, 0x0A, 'S', 'e', 'e',
                                   'd',  'K',  'e',  'e',  'p',  'e', 'r'};
  static const uint8_t ask_status[] = {CLA, INS_STATUS, 0, 0, 0};
  uint16_t sw = 0;
  memset(info, 0, sizeof(*info));
  secure_memzero(&s, sizeof(s));

  card_status_t status = ccid_connect(timeout_ms);
  if (status == CARD_OK)
    status = send_plain(select, sizeof(select), &sw);
  if (status != CARD_OK)
    return status;
  if (sw != SW_OK)
    return CARD_NO_APPLET;
  status = send_plain(ask_status, sizeof(ask_status), &sw);
  if (status != CARD_OK)
    return status;
  if (sw != SW_OK || s.in_len < 12)
    return CARD_TOO_OLD;
  info->version_major = s.version_major = s.in[0];
  info->version_minor = s.version_minor = s.in[1];
  info->set_up = s.in[10] != 0;
  info->pin_tries = s.pin_tries = s.in[4];
  return start_channel();
}

static bool pin_length_ok(const char *pin) {
  size_t len = strlen(pin);
  return len >= SEEDKEEPER_PIN_MIN && len <= SEEDKEEPER_PIN_MAX;
}

static uint8_t *put_code(uint8_t *at, const void *code, size_t len) {
  *at++ = (uint8_t)len;
  memcpy(at, code, len);
  return at + len;
}

card_status_t seedkeeper_set_up(const char *pin) {
  // The unblocking code is random and forgotten: a card whose PIN is lost can
  // only be erased. The second pair of codes is there for old times' sake.
  uint8_t unblock[16], unused[16], data[128];
  if (!pin_length_ok(pin))
    return CARD_REFUSED;
  if (crypto_random_bytes(unblock, sizeof(unblock)) != CRYPTO_OK ||
      crypto_random_bytes(unused, sizeof(unused)) != CRYPTO_OK)
    return CARD_IO;
  uint8_t *at = put_code(data, "Muscle00", 8);
  *at++ = SEEDKEEPER_PIN_TRIES;
  *at++ = 1; // One wrong unblocking code erases the card
  at = put_code(at, pin, strlen(pin));
  at = put_code(at, unblock, sizeof(unblock));
  *at++ = 1;
  *at++ = 1;
  at = put_code(at, unused, sizeof(unused));
  at = put_code(at, unused, sizeof(unused));
  memset(at, 0, 7); // Sizes and rights that are not used any more
  at += 7;
  card_status_t status = ask(INS_SETUP, 0, 0, data, (size_t)(at - data));
  secure_memzero(data, sizeof(data));
  secure_memzero(unblock, sizeof(unblock));
  secure_memzero(unused, sizeof(unused));
  return status;
}

card_status_t seedkeeper_enter_pin(const char *pin, int *tries_left) {
  *tries_left = 0;
  if (!pin_length_ok(pin)) // The card would not count it as a try
    return CARD_REFUSED;
  uint16_t sw = 0;
  card_status_t status =
      send(INS_VERIFY_PIN, 0, 0, (const uint8_t *)pin, strlen(pin), &sw);
  if (status != CARD_OK)
    return status;
  status = status_of(sw);
  if (status == CARD_WRONG_PIN)
    *tries_left = sw & 0x0F;
  return status;
}

// --- Items ---------------------------------------------------------------

static bool is_readable(uint8_t type, uint8_t subtype) {
  return type == TYPE_MNEMONIC ||
         (type == TYPE_MASTERSEED && subtype == SUBTYPE_BIP39);
}

// From [id | header | label] in s.in
static bool read_item(seedkeeper_item_t *item) {
  if (s.in_len < 2 + ITEM_HEADER)
    return false;
  const uint8_t *header = s.in + 2;
  size_t len = header[12];
  if (s.in_len < 2 + ITEM_HEADER + len)
    return false;
  memset(item, 0, sizeof(*item));
  item->id = (uint16_t)get16(s.in);
  item->type = header[0];
  memcpy(item->fingerprint, header + 6, sizeof(item->fingerprint));
  item->subtype = header[10];
  if (len > SEEDKEEPER_LABEL_MAX)
    len = SEEDKEEPER_LABEL_MAX;
  for (size_t i = 0; i < len; i++) {
    uint8_t c = header[ITEM_HEADER + i];
    item->label[i] = c >= 0x20 && c < 0x7F ? (char)c : '?';
  }
  return true;
}

card_status_t seedkeeper_list(seedkeeper_item_t *items, size_t max,
                              size_t *count, size_t *others) {
  *count = *others = 0;
  for (size_t seen = 0; seen < MAX_ITEMS_SEEN; seen++) {
    uint16_t sw = 0;
    card_status_t status =
        send(INS_LIST, 0, seen ? STEP_NEXT : STEP_FIRST, NULL, 0, &sw);
    if (status != CARD_OK)
      return status;
    if (sw == SW_SEQUENCE_END)
      return CARD_OK;
    if (sw != SW_OK)
      return status_of(sw);
    seedkeeper_item_t item;
    if (!read_item(&item))
      return CARD_BAD_DATA;
    if (is_readable(item.type, item.subtype) && *count < max)
      items[(*count)++] = item;
    else
      ++*others;
  }
  return CARD_BAD_DATA;
}

static bool fingerprint_matches(const uint8_t *secret, size_t len,
                                const uint8_t fingerprint[4]) {
  uint8_t hash[CRYPTO_SHA256_SIZE];
  bool ok = crypto_sha256(secret, len, hash) == CRYPTO_OK &&
            memcmp(hash, fingerprint, 4) == 0;
  secure_memzero(hash, sizeof(hash));
  return ok;
}

static card_status_t read_secret(uint16_t id, uint8_t secret[MAX_SECRET],
                                 size_t *len) {
  uint8_t data[2];
  seedkeeper_item_t item;
  *len = 0;
  put16(data, id);
  card_status_t status = ask(INS_EXPORT, PLAIN, STEP_FIRST, data, 2);
  if (status != CARD_OK)
    return status;
  if (!read_item(&item) || item.id != id)
    return CARD_BAD_DATA;
  for (;;) {
    status = ask(INS_EXPORT, PLAIN, STEP_NEXT, NULL, 0);
    if (status != CARD_OK)
      return status;
    size_t chunk = s.in_len >= 2 ? get16(s.in) : 0;
    bool last = s.in_len > 2 + chunk; // Comes with a signature, may be empty
    if (s.in_len < 2 + chunk || s.in_len < 3 || chunk > MAX_SECRET - *len)
      return CARD_BAD_DATA;
    memcpy(secret + *len, s.in + 2, chunk);
    *len += chunk;
    if (last)
      break;
  }
  return fingerprint_matches(secret, *len, item.fingerprint) ? CARD_OK
                                                             : CARD_BAD_DATA;
}

card_status_t seedkeeper_erase(uint16_t id) {
  uint8_t data[2];
  put16(data, id);
  return ask(INS_RESET_SECRET, 0, 0, data, sizeof(data));
}

card_status_t seedkeeper_save(const char *mnemonic, const char *label) {
  uint8_t *secret = kern_secret_alloc(MAX_SECRET);
  uint8_t *copy = kern_secret_alloc(MAX_SECRET);
  uint8_t data[MAX_INNER_DATA] = {0};
  card_status_t status = CARD_REFUSED;
  size_t entropy_len = 0, len = 0;
  size_t label_len = strlen(label);
  if (!secret || !copy || label_len > SEEDKEEPER_LABEL_MAX)
    goto done;

  // [size, seed | word list | size, entropy | size, passphrase | descriptor
  // size]
  secret[len++] = SEED_SIZE;
  if (kern_bip39_mnemonic_to_seed512(mnemonic, NULL, secret + len, SEED_SIZE) !=
      WALLY_OK)
    goto done;
  len += SEED_SIZE;
  secret[len++] = WORDLIST_ENGLISH;
  if (kern_bip39_mnemonic_to_bytes(NULL, mnemonic, secret + len + 1,
                                   MAX_ENTROPY, &entropy_len) != WALLY_OK ||
      entropy_len > MAX_ENTROPY)
    goto done;
  secret[len++] = (uint8_t)entropy_len;
  len += entropy_len;
  secret[len++] = 0;
  secret[len++] = 0;
  secret[len++] = 0;

  uint8_t *header = data;
  header[0] = TYPE_MASTERSEED;
  header[2] = PLAIN; // May be read again, given the PIN
  header[10] = SUBTYPE_BIP39;
  header[12] = (uint8_t)label_len;
  memcpy(header + ITEM_HEADER, label, label_len);
  size_t padded = (len / 16 + 1) * 16;
  put16(header + ITEM_HEADER + label_len, padded);
  status =
      ask(INS_IMPORT, PLAIN, STEP_FIRST, data, ITEM_HEADER + label_len + 2);
  if (status != CARD_OK)
    goto done;

  put16(data, len);
  memcpy(data + 2, secret, len);
  status = ask(INS_IMPORT, PLAIN, STEP_LAST, data, 2 + len);
  if (status != CARD_OK)
    goto done;
  if (s.in_len < 6) {
    status = CARD_BAD_DATA;
    goto done;
  }
  uint16_t id = (uint16_t)get16(s.in);
  size_t copy_len = 0;
  status = read_secret(id, copy, &copy_len);
  if (status == CARD_OK &&
      (copy_len != len || secure_memcmp(copy, secret, len) != 0))
    status = CARD_BAD_DATA;

done:
  secure_memzero(data, sizeof(data));
  SECURE_FREE_BUFFER(secret, MAX_SECRET);
  SECURE_FREE_BUFFER(copy, MAX_SECRET);
  return status;
}

// [size, seed | word list | size, entropy | size, passphrase | ...]
static char *mnemonic_from_masterseed(const uint8_t *secret, size_t len,
                                      bool *has_passphrase) {
  size_t at = 0;
  if (len < 1 || (at = 1u + secret[0]) + 2 > len ||
      secret[at] != WORDLIST_ENGLISH)
    return NULL;
  size_t size = secret[at + 1];
  const uint8_t *entropy = secret + at + 2;
  at += 2 + size;
  if (at > len)
    return NULL;
  *has_passphrase = at < len && secret[at] != 0;

  char *mnemonic = NULL;
  uint8_t seed[SEED_SIZE];
  if (kern_bip39_mnemonic_from_bytes(NULL, entropy, size, &mnemonic) !=
      WALLY_OK)
    return NULL;
  // Without a passphrase the seed must follow from the words.
  if (!*has_passphrase && secret[0] == SEED_SIZE) {
    bool same = kern_bip39_mnemonic_to_seed512(mnemonic, NULL, seed,
                                               sizeof(seed)) == WALLY_OK &&
                secure_memcmp(seed, secret + 1, sizeof(seed)) == 0;
    secure_memzero(seed, sizeof(seed));
    if (!same)
      SECURE_FREE_STRING(mnemonic);
  }
  return mnemonic;
}

// [size, words | size, passphrase | ...]
static char *mnemonic_from_words(const uint8_t *secret, size_t len,
                                 bool *has_passphrase) {
  if (len < 1 || 1u + secret[0] > len || memchr(secret + 1, 0, secret[0]))
    return NULL;
  size_t size = secret[0];
  *has_passphrase = 1 + size < len && secret[1 + size] != 0;
  char *mnemonic = kern_secret_alloc(size + 1);
  if (!mnemonic)
    return NULL;
  memcpy(mnemonic, secret + 1, size);
  mnemonic[size] = '\0';
  if (kern_bip39_mnemonic_validate(NULL, mnemonic) != WALLY_OK)
    SECURE_FREE_STRING(mnemonic);
  return mnemonic;
}

card_status_t seedkeeper_load(const seedkeeper_item_t *item, char **mnemonic,
                              bool *has_passphrase) {
  *mnemonic = NULL;
  *has_passphrase = false;
  uint8_t *secret = kern_secret_alloc(MAX_SECRET);
  if (!secret)
    return CARD_REFUSED;
  size_t len = 0;
  card_status_t status = read_secret(item->id, secret, &len);
  if (status == CARD_OK) {
    *mnemonic = item->type == TYPE_MNEMONIC
                    ? mnemonic_from_words(secret, len, has_passphrase)
                    : mnemonic_from_masterseed(secret, len, has_passphrase);
    if (!*mnemonic)
      status = CARD_BAD_DATA;
  }
  SECURE_FREE_BUFFER(secret, MAX_SECRET);
  secure_memzero(s.in, sizeof(s.in));
  return status;
}

// --- Erasing all ---------------------------------------------------------

card_status_t seedkeeper_erase_card(void) {
  if (s.version_major == 0 && s.version_minor < 2)
    return CARD_TOO_OLD;
  // Wrong PINs until it locks, then wrong unblocking codes until it gives up
  for (int tries = 0; tries < 2 * 127; tries++) {
    uint8_t code[SEEDKEEPER_PIN_MAX];
    if (crypto_random_bytes(code, sizeof(code)) != CRYPTO_OK)
      return CARD_IO;
    uint16_t sw = 0;
    bool locked = s.pin_tries == 0;
    card_status_t status = send(locked ? INS_UNBLOCK_PIN : INS_VERIFY_PIN, 0, 0,
                                code, sizeof(code), &sw);
    if (status != CARD_OK)
      return status;
    if (sw == 0xFF00) {
      s.channel = false;
      return CARD_OK;
    }
    if ((sw & 0xFFF0) == 0x63C0) {
      if (!locked)
        s.pin_tries = sw & 0x0F;
    } else if (sw == 0x9C0C && !locked) {
      s.pin_tries = 0;
    } else {
      return status_of(sw) == CARD_OK ? CARD_REFUSED : status_of(sw);
    }
  }
  return CARD_REFUSED;
}

void seedkeeper_close(void) {
  ccid_disconnect();
  secure_memzero(&s, sizeof(s));
}
