// Puts the SeedKeeper applet on a blank card

#include "seedkeeper_install.h"
#include "../core/crypto_utils.h"
#include "ccid.h"
#include "globalplatform.h"
#include <stdlib.h>
#include <string.h>

#define CONNECT_MS 3000
#define ZIP_ENTRY 46 // Header of an entry in the directory at the end
#define ZIP_LOCAL 30 // Header before its data
#define ZIP_END 22   // End of the directory
#define MAX_CODE 32768

static const uint8_t file_hash[CRYPTO_SHA256_SIZE] = {
    0x28, 0xdb, 0xae, 0x3c, 0x7c, 0x13, 0x0a, 0x6f, 0x7d, 0x0e, 0x6d,
    0x05, 0xf4, 0x13, 0x86, 0xff, 0xd9, 0x39, 0x76, 0xfd, 0x29, 0x0e,
    0xaa, 0x5d, 0x8d, 0xb7, 0x08, 0xb9, 0x90, 0x3d, 0xab, 0xcd};

// In the order in which a card takes them. The descriptor is for debuggers.
static const char *const components[] = {
    "Header", "Directory",   "Import", "Applet",       "Class",
    "Method", "StaticField", "Export", "ConstantPool", "RefLocation"};

static size_t le16(const uint8_t *p) { return (size_t)p[1] << 8 | p[0]; }

static size_t le32(const uint8_t *p) { return le16(p + 2) << 16 | le16(p); }

bool seedkeeper_is_file(const uint8_t *file, size_t len) {
  uint8_t hash[CRYPTO_SHA256_SIZE];
  return len == SEEDKEEPER_FILE_SIZE &&
         crypto_sha256(file, len, hash) == CRYPTO_OK &&
         memcmp(hash, file_hash, sizeof(hash)) == 0;
}

// Finds ".../<name>.cap", which is stored without compression.
static bool find_component(const uint8_t *file, size_t len, const char *name,
                           const uint8_t **data, size_t *size) {
  const uint8_t *end = file + len - ZIP_END;
  char wanted[24] = "/";
  strcat(strncat(wanted, name, sizeof(wanted) - 6), ".cap");
  size_t wanted_len = strlen(wanted);
  size_t at = le32(end + 16);
  for (size_t n = le16(end + 10); n; n--) {
    if (at + ZIP_ENTRY > len)
      return false;
    const uint8_t *entry = file + at;
    size_t name_len = le16(entry + 28), local = le32(entry + 42);
    if (at + ZIP_ENTRY + name_len > len || local + ZIP_LOCAL > len)
      return false;
    if (name_len > wanted_len &&
        !memcmp(entry + ZIP_ENTRY + name_len - wanted_len, wanted,
                wanted_len)) {
      size_t start =
          local + ZIP_LOCAL + le16(file + local + 26) + le16(file + local + 28);
      *size = le32(entry + 24);
      *data = file + start;
      return le16(entry + 10) == 0 && start <= len && *size <= len - start;
    }
    at += ZIP_ENTRY + name_len + le16(entry + 30) + le16(entry + 32);
  }
  *size = 0; // Not every package has all of them
  return true;
}

card_status_t seedkeeper_install(const uint8_t *file, size_t len,
                                 const card_keys_t *keys,
                                 volatile uint8_t *percent) {
  static const uint8_t applet[] = "SeedKeeper"; // The last byte, 0, counts
  *percent = 0;
  if (!seedkeeper_is_file(file, len))
    return CARD_NO_FILE;
  uint8_t *code = malloc(MAX_CODE);
  if (!code)
    return CARD_IO;
  size_t code_len = 0;
  bool ok = true;
  for (size_t i = 0; ok && i < sizeof(components) / sizeof(components[0]);
       i++) {
    const uint8_t *data = NULL;
    size_t size = 0;
    ok = find_component(file, len, components[i], &data, &size) &&
         size <= MAX_CODE - code_len;
    if (ok && size) {
      memcpy(code + code_len, data, size);
      code_len += size;
    }
  }
  const gp_package_t package = {
      .package = applet,
      .package_len = sizeof(applet) - 1,
      .applet = applet,
      .applet_len = sizeof(applet),
      .code = code,
      .code_len = code_len,
  };
  card_status_t status = ok ? ccid_connect(CONNECT_MS) : CARD_NO_FILE;
  if (status == CARD_OK)
    status = gp_install(&package, keys, percent);
  free(code);
  return status;
}
