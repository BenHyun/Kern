#include "bitlocker.h"
#include "../core/crypto_utils.h"
#include "../utils/secure_mem.h"
#include <stdlib.h>
#include <string.h>

#define BLOCK CRYPTO_AES_BLOCK_SIZE
#define HEADERS_SIZE 0x10000u // Room of each copy of the headers
#define ENTRIES_AT 112        // In such a copy
#define ENTRY_HEAD 8
#define VMK_HEAD 28
#define NONCE 12
#define TAG 16
#define SEALED (NONCE + TAG) // What comes before an encrypted key
#define KEY_HEAD 12          // In a key, once decrypted
#define WORK 16384           // Read and decrypted at a time

#define STATE_DONE 4
#define PROTECTED_BY_PASSWORD 0x2000

enum { ENTRY_PROPERTY = 0, ENTRY_VMK = 2, ENTRY_FVEK = 3, ENTRY_MOVED = 15 };
enum { VALUE_STRETCH = 3, VALUE_SEALED_KEY = 5 };
enum {
  CBC_DIFFUSER_128 = 0x8000,
  CBC_DIFFUSER_256,
  CBC_128,
  CBC_256,
  XTS_128,
  XTS_256,
};

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t get32(const uint8_t *p) {
  return get16(p) | (uint32_t)get16(p + 2) << 16;
}
static uint64_t get64(const uint8_t *p) {
  return get32(p) | (uint64_t)get32(p + 4) << 32;
}
static void put32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++)
    p[i] = (uint8_t)(v >> (8 * i));
}
static void put64(uint8_t *p, uint64_t v) {
  put32(p, (uint32_t)v);
  put32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t crc32(const uint8_t *data, size_t len) {
  uint32_t crc = ~0u;
  while (len--) {
    crc ^= *data++;
    for (int i = 0; i < 8; i++)
      crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

// --- Headers -------------------------------------------------------------

static const uint8_t SIGNATURE[8] = {'-', 'F', 'V', 'E', '-', 'F', 'S', '-'};
static const uint8_t TO_GO[8] = {'M', 'S', 'W', 'I', 'N', '4', '.', '1'};
// 4967d63b-2e29-4ad8-8399-f6a339e3d001
static const uint8_t ID[16] = {0x3B, 0xD6, 0x67, 0x49, 0x29, 0x2E, 0xD8, 0x4A,
                               0x83, 0x99, 0xF6, 0xA3, 0x39, 0xE3, 0xD0, 0x01};

// Where the boot sector names the places of the headers. To Go volumes look
// like FAT to a system that does not know BitLocker.
static size_t id_at(const uint8_t boot[512]) {
  if (!memcmp(boot + 3, SIGNATURE, sizeof(SIGNATURE)))
    return 160;
  return memcmp(boot + 3, TO_GO, sizeof(TO_GO)) ||
                 memcmp(boot + 424, ID, sizeof(ID))
             ? 0
             : 424;
}

bool bitlocker_is(const uint8_t boot[512]) { return id_at(boot) != 0; }

static bool read_password_entries(bitlocker_t *v, const uint8_t *p,
                                  size_t len) {
  bool salt = false;
  for (size_t at = 0; at + ENTRY_HEAD <= len;) {
    size_t size = get16(p + at), type = get16(p + at + 2),
           value = get16(p + at + 4);
    if (size < ENTRY_HEAD || size > len - at)
      break;
    const uint8_t *data = p + at + ENTRY_HEAD;
    size_t data_len = size - ENTRY_HEAD;
    if (type == ENTRY_PROPERTY && value == VALUE_STRETCH &&
        data_len >= 4 + sizeof(v->salt)) {
      memcpy(v->salt, data + 4, sizeof(v->salt));
      salt = true;
    } else if (type == ENTRY_PROPERTY && value == VALUE_SEALED_KEY &&
               data_len > SEALED + KEY_HEAD && data_len <= sizeof(v->master)) {
      memcpy(v->master, data, data_len);
      v->master_len = data_len;
    }
    at += size;
  }
  return salt && v->master_len == SEALED + KEY_HEAD + 32;
}

static stick_status_t read_headers(bitlocker_t *v, const uint8_t *p,
                                   size_t size) {
  size_t entries = get32(p + 64);
  if (entries < 48 || entries > size - 64)
    return STICK_BL_DAMAGED;
  const uint8_t *entry = p + ENTRIES_AT, *end = p + 64 + entries;
  bool password = false;
  v->moved_at = get64(p + 56);
  v->moved_len = (uint64_t)get32(p + 28) * v->sector_size;
  for (int i = 0; i < 3; i++)
    v->metadata[i] = get64(p + 32 + 8 * i);
  v->method = get16(p + 100);

  while (end - entry >= ENTRY_HEAD) {
    size_t len = get16(entry), type = get16(entry + 2);
    if (len < ENTRY_HEAD || len > (size_t)(end - entry))
      break;
    const uint8_t *data = entry + ENTRY_HEAD;
    size_t data_len = len - ENTRY_HEAD;
    if (type == ENTRY_VMK && data_len > VMK_HEAD && !password &&
        get16(data + 26) == PROTECTED_BY_PASSWORD) {
      password = read_password_entries(v, data + VMK_HEAD, data_len - VMK_HEAD);
    } else if (type == ENTRY_FVEK && data_len > SEALED + KEY_HEAD &&
               data_len <= sizeof(v->volume)) {
      memcpy(v->volume, data, data_len);
      v->volume_len = data_len;
    } else if (type == ENTRY_MOVED && data_len >= 16) {
      v->moved_at = get64(data);
      v->moved_len = get64(data + 8);
    }
    entry += len;
  }

  // Nothing below may send a read to a wrong place.
  uint64_t last = v->size - v->sector_size;
  bool sound = v->volume_len && v->moved_len && v->moved_len <= v->size &&
               v->moved_at <= v->size - v->moved_len &&
               v->moved_at % v->sector_size == 0 &&
               v->moved_len % v->sector_size == 0;
  for (int i = 0; i < 3; i++)
    sound =
        sound && v->metadata[i] <= last && v->metadata[i] % v->sector_size == 0;
  if (!sound)
    return STICK_BL_DAMAGED;
  if (get16(p + 12) != STATE_DONE || get16(p + 14) != STATE_DONE ||
      v->method < CBC_DIFFUSER_128 || v->method > XTS_256)
    return STICK_BL_UNSUPPORTED;
  return password ? STICK_OK : STICK_BL_NO_PASSWORD;
}

stick_status_t bitlocker_find(bitlocker_t *v, bitlocker_read_t read, void *arg,
                              uint64_t size, uint32_t device_sector) {
  memset(v, 0, sizeof(*v));
  v->read = read;
  v->arg = arg;
  if (device_sector < 512 || device_sector > 4096 || size < 4 * HEADERS_SIZE)
    return STICK_BL_DAMAGED;
  uint8_t *p = malloc(2 * HEADERS_SIZE);
  if (!p)
    return STICK_NO_MEMORY;
  stick_status_t status = read(arg, 0, p, 4096);
  uint64_t places[3];
  size_t at = id_at(p);
  if (status == STICK_OK && !at)
    status = STICK_BL_DAMAGED;
  // Encrypting as it is written, and the format of Windows Vista
  if (status == STICK_OK &&
      (memcmp(p + at, ID, sizeof(ID)) || p[0] != 0xEB || p[1] != 0x58))
    status = STICK_BL_UNSUPPORTED;
  if (status != STICK_OK)
    goto out;
  v->sector_size = get16(p + 11) ? get16(p + 11) : 512;
  for (int i = 0; i < 3; i++)
    places[i] = get64(p + at + 16 + 8 * i);
  if ((v->sector_size != 512 && v->sector_size != 4096) ||
      v->sector_size < device_sector) {
    status = STICK_BL_UNSUPPORTED;
    goto out;
  }
  v->size = size - size % v->sector_size;

  status = STICK_BL_DAMAGED;
  for (int i = 0; i < 3 && status == STICK_BL_DAMAGED; i++) {
    if (places[i] % v->sector_size || places[i] > v->size - 2 * HEADERS_SIZE)
      continue;
    stick_status_t got = read(arg, places[i], p, 2 * HEADERS_SIZE);
    if (got == STICK_NO_DEVICE || got == STICK_CANCELLED)
      status = got;
    size_t len = (size_t)get16(p + 8) * 16;
    if (got != STICK_OK || memcmp(p, SIGNATURE, sizeof(SIGNATURE)) ||
        get16(p + 10) != 2 || len < ENTRIES_AT || len > HEADERS_SIZE ||
        get16(p + len) < 8 || crc32(p, len) != get32(p + len + 4))
      continue;
    v->volume_len = v->master_len = 0;
    status = read_headers(v, p, len);
  }
out:
  free(p);
  return status;
}

// --- Keys ----------------------------------------------------------------

// AES-CCM with a nonce of 12 and a tag of 16 bytes, which come first
static bool unseal(const uint8_t key[32], const uint8_t *sealed, size_t len,
                   uint8_t *out) {
  uint8_t count[BLOCK] = {2}, stream[BLOCK], mac[BLOCK] = {0x3A}, next[BLOCK];
  len -= SEALED;
  memcpy(count + 1, sealed, NONCE);
  memcpy(mac + 1, sealed, NONCE);
  mac[14] = (uint8_t)(len >> 8);
  mac[15] = (uint8_t)len;
  bool ok = crypto_aes_ecb(key, 32, true, mac, sizeof(mac), next) == CRYPTO_OK;
  memcpy(mac, next, sizeof(mac));
  for (size_t at = 0; at < len && ok; at += BLOCK) {
    count[15]++;
    ok = crypto_aes_ecb(key, 32, true, count, sizeof(count), stream) ==
         CRYPTO_OK;
    for (size_t i = 0; i < BLOCK && at + i < len; i++) {
      out[at + i] = sealed[SEALED + at + i] ^ stream[i];
      mac[i] ^= out[at + i];
    }
    ok = ok &&
         crypto_aes_ecb(key, 32, true, mac, sizeof(mac), next) == CRYPTO_OK;
    memcpy(mac, next, sizeof(mac));
  }
  count[15] = 0;
  ok = ok &&
       crypto_aes_ecb(key, 32, true, count, sizeof(count), stream) == CRYPTO_OK;
  for (size_t i = 0; i < BLOCK; i++)
    mac[i] ^= stream[i];
  ok = ok && !secure_memcmp(mac, sealed + NONCE, TAG);
  if (!ok)
    secure_memzero(out, len);
  secure_memzero(stream, sizeof(stream));
  secure_memzero(mac, sizeof(mac));
  secure_memzero(next, sizeof(next));
  return ok;
}

// UTF-8 to the UTF-16LE that Windows hashes. 0 if it is not valid or too long.
static size_t to_utf16(const char *text, uint8_t *out, size_t size) {
  const uint8_t *p = (const uint8_t *)text;
  size_t len = 0;
  while (*p) {
    uint32_t c = *p++;
    int more = c < 0x80 ? 0 : c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : 3;
    if (more == 3 && c >> 3 != 30)
      return 0;
    if (more)
      c &= 0x3Fu >> more;
    for (int i = 0; i < more; i++, p++) {
      if (*p >> 6 != 2)
        return 0;
      c = c << 6 | (*p & 0x3F);
    }
    if (len + 4 > size || c > 0x10FFFF)
      return 0;
    if (c >= 0x10000) {
      uint32_t high = 0xD800 + ((c - 0x10000) >> 10);
      out[len++] = (uint8_t)high;
      out[len++] = (uint8_t)(high >> 8);
      c = 0xDC00 + ((c - 0x10000) & 0x3FF);
    }
    out[len++] = (uint8_t)c;
    out[len++] = (uint8_t)(c >> 8);
  }
  return len;
}

static size_t key_size(const bitlocker_t *v) {
  return v->method == CBC_DIFFUSER_128 || v->method == CBC_128 ||
                 v->method == XTS_128
             ? 16
             : 32;
}

static bool diffused(const bitlocker_t *v) {
  return v->method == CBC_DIFFUSER_128 || v->method == CBC_DIFFUSER_256;
}

stick_status_t bitlocker_unlock(bitlocker_t *v, const char *password,
                                key_stretch_tick_t tick, void *tick_arg) {
  uint8_t text[2 * BITLOCKER_MAX_PASSWORD + 4], hash[32], key[32],
      opened[sizeof(v->volume)];
  size_t len = to_utf16(password, text, sizeof(text));
  stick_status_t status = STICK_WRONG_PASSWORD;
  if (!len)
    goto out;
  if (crypto_sha256(text, len, key) != CRYPTO_OK ||
      crypto_sha256(key, sizeof(key), hash) != CRYPTO_OK) {
    status = STICK_IO;
    goto out;
  }
  if (!key_stretch(hash, v->salt, KEY_STRETCH_ROUNDS, tick, tick_arg, key)) {
    status = STICK_CANCELLED;
    goto out;
  }
  if (!unseal(key, v->master, v->master_len, opened))
    goto out;
  memcpy(key, opened + KEY_HEAD, sizeof(key));

  // With a diffuser, its key is in the second half, whatever their size. So is
  // that of XTS, but right behind the other.
  size_t size = key_size(v), have = v->volume_len - SEALED - KEY_HEAD;
  size_t second = diffused(v) ? 32 : v->method >= XTS_128 ? size : 0;
  status = STICK_BL_DAMAGED;
  if (have > sizeof(v->key) || have < second + size ||
      !unseal(key, v->volume, v->volume_len, opened))
    goto out;
  memcpy(v->key, opened + KEY_HEAD, size);
  if (second)
    memcpy(v->key + 32, opened + KEY_HEAD + second, size);
  v->open = true;
  status = STICK_OK;
out:
  secure_memzero(text, sizeof(text));
  secure_memzero(hash, sizeof(hash));
  secure_memzero(key, sizeof(key));
  secure_memzero(opened, sizeof(opened));
  return status;
}

void bitlocker_close(bitlocker_t *v) { secure_memzero(v, sizeof(*v)); }

// --- Data ----------------------------------------------------------------

static uint32_t turn(uint32_t x, int n) {
  return n ? x << n | x >> (32 - n) : x;
}

// The way back through the two diffusers of Ferguson's AES-CBC + Elephant
static void undiffuse(uint8_t *sector, size_t size, const uint8_t key[32]) {
  static const uint8_t a[4] = {9, 0, 13, 0}, b[4] = {0, 10, 0, 25};
  uint32_t n = (uint32_t)size / 4;
  uint32_t *d = (uint32_t *)(void *)sector; // Little-endian, like the P4
  for (uint32_t i = 0; i < 3 * n; i++)
    d[i % n] += d[(i + 2) % n] ^ turn(d[(i + 5) % n], b[i % 4]);
  for (uint32_t i = 0; i < 5 * n; i++)
    d[i % n] += d[(i + n - 2) % n] ^ turn(d[(i + n - 5) % n], a[i % 4]);
  for (size_t i = 0; i < size; i++)
    sector[i] ^= key[i % 32];
}

// A key or start value for each sector, out of its number or place
static bool sector_values(const uint8_t *key, size_t size, uint64_t first,
                          uint64_t step, size_t count, size_t per_sector,
                          uint8_t *plain, uint8_t *out) {
  memset(plain, 0, count * per_sector * BLOCK);
  for (size_t i = 0; i < count * per_sector; i++) {
    put64(plain + i * BLOCK, first + i / per_sector * step);
    if (i % per_sector)
      plain[i * BLOCK + 15] = 0x80;
  }
  return crypto_aes_ecb(key, size, true, plain, count * per_sector * BLOCK,
                        out) == CRYPTO_OK;
}

#define MAX_SECTORS (WORK / 512)

/* Decrypts whole sectors, from raw to data, that lie at the place offset. raw
 * is used up. */
static bool decrypt(const bitlocker_t *v, uint64_t offset, uint8_t *raw,
                    uint8_t *data, size_t len) {
  uint8_t plain[2 * BLOCK * MAX_SECTORS], start[2 * BLOCK * MAX_SECTORS];
  size_t size = key_size(v), sector = v->sector_size, count = len / sector;
  bool ok;
  if (v->method >= XTS_128) {
    ok = sector_values(v->key + 32, size, offset / sector, 1, count, 1, plain,
                       start);
    for (int pass = 0; pass < 2 && ok; pass++) {
      for (size_t i = 0; i < count; i++) {
        uint64_t low = get64(start + i * BLOCK),
                 high = get64(start + i * BLOCK + 8);
        uint8_t *p = (pass ? data : raw) + i * sector;
        for (size_t at = 0; at < sector; at += BLOCK) {
          put64(p + at, get64(p + at) ^ low);
          put64(p + at + 8, get64(p + at + 8) ^ high);
          uint64_t carry = high >> 63;
          high = high << 1 | low >> 63;
          low = low << 1 ^ (carry ? 0x87 : 0);
        }
      }
      if (!pass)
        ok = crypto_aes_ecb(v->key, size, false, raw, len, data) == CRYPTO_OK;
    }
  } else {
    ok = crypto_aes_ecb(v->key, size, false, raw, len, data) == CRYPTO_OK &&
         sector_values(v->key, size, offset, sector, count, 1, plain, start);
    for (size_t at = 0; at < len && ok; at++)
      data[at] ^= at % sector < BLOCK ? start[at / sector * BLOCK + at % sector]
                                      : raw[at - BLOCK];
    if (ok && diffused(v)) {
      ok = sector_values(v->key + 32, size, offset, sector, count, 2, plain,
                         start);
      for (size_t i = 0; i < count && ok; i++)
        undiffuse(data + i * sector, sector, start + i * 2 * BLOCK);
    }
  }
  secure_memzero(start, sizeof(start));
  return ok;
}

// How much of what starts at offset is alike, and where it is kept
static uint64_t stretch_at(const bitlocker_t *v, uint64_t offset,
                           uint64_t *place, bool *hidden) {
  uint64_t end = v->size;
  *place = offset;
  *hidden = false;
  if (offset < v->moved_len) {
    *place = v->moved_at + offset;
    return v->moved_len - offset;
  }
  for (int i = 0; i < 4; i++) {
    uint64_t from = i < 3 ? v->metadata[i] : v->moved_at;
    uint64_t to = from + (i < 3 ? HEADERS_SIZE : v->moved_len);
    if (offset >= from && offset < to) {
      *hidden = true; // BitLocker's own: Windows shows zeros
      return to - offset;
    }
    if (from > offset && from < end)
      end = from;
  }
  return end - offset;
}

stick_status_t bitlocker_read(const bitlocker_t *v, uint64_t offset,
                              uint8_t *data, size_t len) {
  if (!v->open || offset % v->sector_size || len % v->sector_size ||
      offset > v->size || len > v->size - offset)
    return STICK_IO;
  uint8_t *raw = malloc(WORK);
  if (!raw)
    return STICK_NO_MEMORY;
  stick_status_t status = STICK_OK;
  while (len && status == STICK_OK) {
    uint64_t place;
    bool hidden;
    uint64_t alike = stretch_at(v, offset, &place, &hidden);
    size_t part = len < WORK ? len : WORK;
    if (part > alike)
      part = (size_t)alike;
    if (hidden) {
      memset(data, 0, part);
    } else {
      status = v->read(v->arg, place, raw, part);
      if (status == STICK_OK && !decrypt(v, place, raw, data, part))
        status = STICK_IO;
    }
    offset += part;
    data += part;
    len -= part;
  }
  secure_memzero(raw, WORK);
  free(raw);
  return status;
}
