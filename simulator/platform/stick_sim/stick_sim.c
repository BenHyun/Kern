#include "stick_sim.h"
#include "usb_stick/stick_link.h"
#include <assert.h>
#include <deflate_codec.h>
#include <mbedtls/aes.h>
#include <mbedtls/ccm.h>
#include <mbedtls/md.h>
#include <stdio.h>
#include <stdlib.h>
#include <stick_fat.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

stick_sim_t stick_sim = {.absent = true};

static uint64_t volume_first; // In sectors
static volatile bool cancelled;
static bool opened;

// --- The USB side --------------------------------------------------------

stick_status_t stick_link_open(stick_size_t *size, uint32_t timeout_ms) {
  for (uint32_t waited = 0; stick_sim.absent; waited += 20) {
    if (cancelled)
      return STICK_CANCELLED;
    if (waited >= timeout_ms)
      return STICK_NO_DEVICE;
    usleep(20000);
  }
  if (stick_sim.other)
    return STICK_NOT_A_STICK;
  size->sector_size = stick_sim.sector_size;
  size->sectors = stick_sim.size / stick_sim.sector_size;
  opened = true;
  return STICK_OK;
}

stick_status_t stick_link_check(void) {
  if (cancelled)
    return STICK_CANCELLED;
  return opened && !stick_sim.absent ? STICK_OK : STICK_NO_DEVICE;
}

static bool within(uint64_t sector, uint32_t count) {
  uint64_t all = stick_sim.size / stick_sim.sector_size;
  return sector <= all && count <= all - sector;
}

stick_status_t stick_link_read(uint64_t sector, uint32_t count, uint8_t *data) {
  stick_sim.reads++;
  if (stick_sim.unplug_after && --stick_sim.unplug_after == 0)
    stick_sim.absent = true;
  stick_status_t status = stick_link_check();
  if (status != STICK_OK)
    return status;
  if (!within(sector, count))
    return STICK_IO;
  memcpy(data, stick_sim.image + sector * stick_sim.sector_size,
         (size_t)count * stick_sim.sector_size);
  return STICK_OK;
}

stick_status_t stick_link_write(uint64_t sector, uint32_t count,
                                const uint8_t *data) {
  stick_status_t status = stick_link_check();
  if (status != STICK_OK)
    return status;
  if (stick_sim.protect)
    return STICK_PROTECTED;
  if (!within(sector, count) ||
      (stick_sim.fail_after && --stick_sim.fail_after == 0))
    return STICK_IO;
  stick_sim.writes++;
  memcpy(stick_sim.image + sector * stick_sim.sector_size, data,
         (size_t)count * stick_sim.sector_size);
  return STICK_OK;
}

stick_status_t stick_link_flush(void) { return stick_link_check(); }

void stick_link_close(void) { cancelled = opened = false; }

void stick_link_cancel(void) { cancelled = true; }

// --- Filling it ----------------------------------------------------------

static void put16(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
  put16(p, v);
  put16(p + 2, v >> 16);
}
static void put64(uint8_t *p, uint64_t v) {
  put32(p, (uint32_t)v);
  put32(p + 4, (uint32_t)(v >> 32));
}

static bool image_read(void *arg, uint64_t sector, uint32_t count,
                       uint8_t *data) {
  (void)arg;
  memcpy(data, stick_sim.image + (volume_first + sector) * 512,
         (size_t)count * 512);
  return true;
}

static bool image_write(void *arg, uint64_t sector, uint32_t count,
                        const uint8_t *data) {
  (void)arg;
  memcpy(stick_sim.image + (volume_first + sector) * 512, data,
         (size_t)count * 512);
  return true;
}

static stick_fat_disk_t volume(void) {
  return (stick_fat_disk_t){.read = image_read,
                            .write = image_write,
                            .sector_size = 512,
                            .sectors = stick_sim.size / 512 - volume_first};
}

void stick_sim_format(size_t size, bool exfat, uint32_t first, bool gpt) {
  free(stick_sim.image);
  stick_sim =
      (stick_sim_t){.image = calloc(1, size), .size = size, .sector_size = 512};
  assert(stick_sim.image);
  volume_first = first;
  if (first) {
    uint8_t *mbr = stick_sim.image, *entry = mbr + 446;
    entry[4] = gpt ? 0xEE : 7;
    put32(entry + 8, gpt ? 1 : first);
    put32(entry + 12, (uint32_t)(size / 512) - (gpt ? 1 : first));
    put16(mbr + 510, 0xAA55);
    if (gpt) {
      uint8_t *head = mbr + 512, *table = mbr + 1024 + 128;
      memcpy(head, "EFI PART", 8);
      put64(head + 72, 2);
      put32(head + 80, 128);
      put32(head + 84, 128);
      table[0] = 1;
      put64(table + 32, first);
      put64(table + 40, size / 512 - 1);
    }
  }
  stick_fat_disk_t disk = volume();
  assert(stick_fat_format(&disk, exfat) == STICK_FAT_OK);
}

void stick_sim_add_file(const char *path, const void *data, size_t len) {
  stick_fat_disk_t disk = volume();
  assert(stick_fat_open(&disk) == STICK_FAT_OK);
  assert(stick_fat_write(path, data, len) == STICK_FAT_OK);
  stick_fat_close();
}

// --- Excel ---------------------------------------------------------------

typedef struct {
  uint8_t *data;
  size_t len;
  uint8_t directory[8192];
  size_t directory_len;
  unsigned count;
} zip_t;

static void zip_add(zip_t *z, const char *name, const char *text) {
  size_t size = strlen(text), packed = 0, name_len = strlen(name);
  uint8_t *body =
      deflate_compress_raw_alloc((const uint8_t *)text, size, &packed, 15);
  assert(body);
  uint32_t crc = (uint32_t)crc32(0, (const uint8_t *)text, (uInt)size);
  z->data = realloc(z->data, z->len + 30 + name_len + packed);
  uint8_t *p = z->data + z->len;
  uint8_t *d = z->directory + z->directory_len;
  assert(z->directory_len + 46 + name_len < sizeof(z->directory));
  memset(p, 0, 30);
  memset(d, 0, 46);
  put32(p, 0x04034B50);
  put16(p + 4, 20);
  put16(p + 8, 8);
  put32(p + 14, crc);
  put32(p + 18, (uint32_t)packed);
  put32(p + 22, (uint32_t)size);
  put16(p + 26, (uint32_t)name_len);
  memcpy(p + 30, name, name_len);
  memcpy(p + 30 + name_len, body, packed);
  put32(d, 0x02014B50);
  memcpy(d + 6, p + 4, 26);
  put32(d + 42, (uint32_t)z->len);
  memcpy(d + 46, name, name_len);
  z->len += 30 + name_len + packed;
  z->directory_len += 46 + name_len;
  z->count++;
  free(body);
}

uint8_t *stick_sim_xlsx(const stick_sim_sheet_t *sheets, size_t count,
                        const char *shared, size_t *len) {
  static char book[65536], links[65536], text[1 << 20];
  zip_t z = {0};
  size_t b = (size_t)snprintf(
      book, sizeof(book),
      "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
      "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/"
      "main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/"
      "relationships\"><sheets>");
  size_t l = (size_t)snprintf(
      links, sizeof(links),
      "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/"
      "relationships\">");
  for (size_t i = 0; i < count; i++) {
    b += (size_t)snprintf(
        book + b, sizeof(book) - b,
        "<sheet name=\"%s\" sheetId=\"%zu\"%s r:id=\"rId%zu\"/>",
        sheets[i].name, i + 1, i == 1 ? " state=\"hidden\"" : "", i + 1);
    l += (size_t)snprintf(links + l, sizeof(links) - l,
                          "<Relationship Id=\"rId%zu\" Type=\"worksheet\" "
                          "Target=\"%sworksheets/sheet%zu.xml\"/>",
                          i + 1, i & 1 ? "/xl/" : "", i + 1);
  }
  snprintf(book + b, sizeof(book) - b, "</sheets></workbook>");
  snprintf(links + l, sizeof(links) - l, "</Relationships>");
  zip_add(&z, "xl/workbook.xml", book);
  zip_add(&z, "xl/_rels/workbook.xml.rels", links);
  for (size_t i = 0; i < count; i++) {
    char name[64];
    snprintf(name, sizeof(name), "xl/worksheets/sheet%zu.xml", i + 1);
    snprintf(text, sizeof(text),
             "<worksheet><cols><col min=\"1\"/></cols><sheetData>%s</sheetData>"
             "</worksheet>",
             sheets[i].rows);
    zip_add(&z, name, text);
  }
  if (shared) {
    snprintf(text, sizeof(text), "<sst count=\"1\">%s</sst>", shared);
    zip_add(&z, "xl/sharedStrings.xml", text);
  }
  uint8_t end[22] = {0};
  put32(end, 0x06054B50);
  put16(end + 8, z.count);
  put16(end + 10, z.count);
  put32(end + 12, (uint32_t)z.directory_len);
  put32(end + 16, (uint32_t)z.len);
  z.data = realloc(z.data, z.len + z.directory_len + sizeof(end));
  memcpy(z.data + z.len, z.directory, z.directory_len);
  memcpy(z.data + z.len + z.directory_len, end, sizeof(end));
  *len = z.len + z.directory_len + sizeof(end);
  return z.data;
}

// --- BitLocker -----------------------------------------------------------

#define HEADERS 0x10000u
#define MOVED 8192u

static uint8_t *entry(uint8_t *p, uint32_t type, uint32_t value, size_t len) {
  put16(p, (uint32_t)len + 8);
  put16(p + 2, type);
  put16(p + 4, value);
  put16(p + 6, 1);
  return p + 8;
}

// Nonce, tag, and the key behind a head of 12 bytes
static size_t seal(const uint8_t with[32], uint8_t nonce, const uint8_t *key,
                   size_t len, uint8_t *out) {
  uint8_t plain[12 + 64] = {0};
  put16(plain, (uint32_t)len + 12);
  memcpy(plain + 12, key, len);
  memset(out, nonce, 12);
  mbedtls_ccm_context ccm;
  mbedtls_ccm_init(&ccm);
  assert(!mbedtls_ccm_setkey(&ccm, MBEDTLS_CIPHER_ID_AES, with, 256));
  assert(!mbedtls_ccm_encrypt_and_tag(&ccm, len + 12, out, 12, NULL, 0, plain,
                                      out + 28, out + 12, 16));
  mbedtls_ccm_free(&ccm);
  return len + 12 + 28;
}

static void sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
  assert(!mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), data, len,
                     out));
}

// The password in plain letters
static void key_of(const char *password, const uint8_t salt[16],
                   uint8_t key[32]) {
  uint8_t text[128], state[88] = {0};
  size_t len = 0;
  for (; password[len / 2]; len += 2) {
    text[len] = (uint8_t)password[len / 2];
    text[len + 1] = 0;
  }
  sha256(text, len, key);
  sha256(key, 32, state + 32);
  memcpy(state + 64, salt, 16);
  for (uint32_t i = 0; i < 0x100000; i++) {
    put64(state + 80, i);
    sha256(state, sizeof(state), key);
    memcpy(state, key, 32);
  }
}

static void encrypt(uint8_t *data, size_t len, uint64_t offset,
                    stick_sim_method_t method, const uint8_t *key) {
  unsigned bits =
      method == STICK_SIM_CBC_128 || method == STICK_SIM_XTS_128 ? 128 : 256;
  mbedtls_aes_xts_context xts;
  mbedtls_aes_context aes;
  mbedtls_aes_xts_init(&xts);
  mbedtls_aes_init(&aes);
  assert(!mbedtls_aes_xts_setkey_enc(&xts, key, 2 * bits));
  assert(!mbedtls_aes_setkey_enc(&aes, key, bits));
  for (size_t at = 0; at < len; at += 512, offset += 512) {
    uint8_t unit[16] = {0}, start[16], out[512];
    if (method >= STICK_SIM_XTS_128) {
      put64(unit, offset / 512);
      assert(!mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_ENCRYPT, 512, unit,
                                    data + at, out));
    } else {
      put64(unit, offset);
      assert(!mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, unit, start));
      assert(!mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 512, start,
                                    data + at, out));
    }
    memcpy(data + at, out, 512);
  }
  mbedtls_aes_xts_free(&xts);
  mbedtls_aes_free(&aes);
}

void stick_sim_lock(const char *password, stick_sim_method_t method,
                    bool to_go) {
  static const uint8_t id[16] = {0x3B, 0xD6, 0x67, 0x49, 0x29, 0x2E,
                                 0xD8, 0x4A, 0x83, 0x99, 0xF6, 0xA3,
                                 0x39, 0xE3, 0xD0, 0x01};
  uint8_t *v = stick_sim.image + volume_first * 512;
  size_t size = stick_sim.size - volume_first * 512;
  uint8_t salt[16], master[32], key[64], password_key[32];
  for (int i = 0; i < 64; i++) {
    key[i] = (uint8_t)(i * 7 + 1);
    master[i / 2] = (uint8_t)(200 - i);
    salt[i / 4] = (uint8_t)(i * 3);
  }
  key_of(password, salt, password_key);

  // BitLocker takes free room for what it needs: here at the end.
  size_t place[3] = {size - 4 * HEADERS, size - 3 * HEADERS,
                     size - 2 * HEADERS};
  size_t moved_at = size - HEADERS;
  for (size_t at = size - 4 * HEADERS; at < size; at++)
    assert(!v[at]);
  uint8_t first[MOVED];
  memcpy(first, v, MOVED);
  encrypt(v, size, 0, method, key);
  encrypt(first, MOVED, moved_at, method, key);
  memset(v, 0xAB, MOVED); // What is there must not matter
  memcpy(v + moved_at, first, MOVED);

  uint8_t *boot = v;
  memset(boot, 0, 512);
  memcpy(boot, to_go ? "\xEB\x58\x90MSWIN4.1" : "\xEB\x58\x90-FVE-FS-", 11);
  put16(boot + 11, 512);
  put16(boot + 510, 0xAA55);
  memcpy(boot + 82, "FAT32   ", 8);
  uint8_t *names = boot + (to_go ? 424 : 160);
  memcpy(names, id, 16);
  for (int i = 0; i < 3; i++)
    put64(names + 16 + 8 * i, place[i]);

  uint8_t h[1024] = {0};
  memcpy(h, "-FVE-FS-", 8);
  put16(h + 10, 2);
  put16(h + 12, 4);
  put16(h + 14, 4);
  put64(h + 16, size);
  put32(h + 28, MOVED / 512);
  for (int i = 0; i < 3; i++)
    put64(h + 32 + 8 * i, place[i]);
  put64(h + 56, moved_at);
  put16(h + 64 + 36, method);
  uint8_t *p = h + 112;
  // A recovery key that Kern has to pass over, then the password
  for (int kind = 0; kind < 2; kind++) {
    uint8_t sealed[128], *vmk = p + 8, *at = vmk + 28;
    put16(vmk + 26, kind ? 0x2000 : 0x0800);
    uint8_t *stretch = entry(at, 0, 3, 20 + 80);
    put32(stretch, 0x1000);
    memcpy(stretch + 4, salt, 16);
    at = stretch + 100;
    uint8_t wrong[32] = {1};
    size_t len = seal(kind ? password_key : wrong, 9, master, 32, sealed);
    memcpy(entry(at, 0, 5, len), sealed, len);
    at += 8 + len;
    entry(p, 2, 8, (size_t)(at - vmk));
    p = at;
  }
  uint8_t sealed[128];
  size_t key_len = method == STICK_SIM_CBC_128   ? 16
                   : method == STICK_SIM_XTS_256 ? 64
                                                 : 32;
  size_t len = seal(master, 5, key, key_len, sealed);
  memcpy(entry(p, 3, 5, len), sealed, len);
  p += 8 + len;
  uint8_t *moved = entry(p, 15, 15, 16);
  put64(moved, moved_at);
  put64(moved + 8, MOVED);
  p = moved + 16;
  size_t total = ((size_t)(p - h) + 15) / 16 * 16;
  put16(h + 8, (uint32_t)total / 16);
  put32(h + 64, (uint32_t)(p - h) - 64);
  put16(h + total, 96);
  put16(h + total + 2, 1);
  put32(h + total + 4, (uint32_t)crc32(0, h, (uInt)total));
  for (int i = 0; i < 3; i++) {
    memset(v + place[i], 0, HEADERS);
    memcpy(v + place[i], h, sizeof(h));
  }
}
