#include "usb_stick.h"
#include "../utils/secure_mem.h"
#include "bitlocker.h"
#include "stick_link.h"
#include <stdlib.h>
#include <string.h>

#define MAX_SECTOR 4096
#define MAX_GPT_ENTRIES 128

typedef enum { OTHER, FAT, NTFS, LOCKED } volume_kind_t;

static struct {
  stick_size_t device;
  uint64_t first, sectors; // Of the volume, in sectors of the device
  bitlocker_t bitlocker;
  stick_status_t failed; // What the link said last, if not STICK_OK
} s;

static uint32_t get32(const uint8_t *p) {
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

static uint64_t get64(const uint8_t *p) {
  return get32(p) | (uint64_t)get32(p + 4) << 32;
}

// --- Finding the volume --------------------------------------------------

static volume_kind_t kind_of(const uint8_t boot[512]) {
  if (bitlocker_is(boot))
    return LOCKED; // Before FAT, which a To Go volume pretends to be
  if (boot[510] != 0x55 || boot[511] != 0xAA)
    return OTHER;
  if (!memcmp(boot + 3, "NTFS    ", 8))
    return NTFS;
  return !memcmp(boot + 3, "EXFAT   ", 8) || !memcmp(boot + 82, "FAT32", 5) ||
                 !memcmp(boot + 54, "FAT", 3)
             ? FAT
             : OTHER;
}

static bool can_open(volume_kind_t kind) {
  return kind == FAT || kind == LOCKED;
}

/* Takes the volume at these sectors, if none was found that can be opened. */
static stick_status_t look_at(uint64_t first, uint64_t sectors, uint8_t *p,
                              volume_kind_t *kind) {
  if (can_open(*kind) || !sectors || first >= s.device.sectors ||
      sectors > s.device.sectors - first)
    return STICK_OK;
  stick_status_t status = stick_link_read(first, 1, p);
  volume_kind_t found = status == STICK_OK ? kind_of(p) : OTHER;
  if (found != OTHER) {
    *kind = found;
    s.first = first;
    s.sectors = sectors;
  }
  return status;
}

static stick_status_t look_at_gpt(uint8_t *p, volume_kind_t *kind) {
  // FAT as well, but for starting computers
  static const uint8_t efi[16] = {0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8,
                                  0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0,
                                  0xC9, 0x3E, 0xC9, 0x3B};
  stick_status_t status = stick_link_read(1, 1, p);
  if (status != STICK_OK || memcmp(p, "EFI PART", 8))
    return status;
  uint64_t table = get64(p + 72);
  uint32_t count = get32(p + 80), size = get32(p + 84);
  if (size < 128 || size > s.device.sector_size ||
      s.device.sector_size % size || table >= s.device.sectors)
    return STICK_OK;
  if (count > MAX_GPT_ENTRIES)
    count = MAX_GPT_ENTRIES;
  uint32_t per_sector = s.device.sector_size / size;
  for (uint32_t i = 0; i < count && status == STICK_OK && !can_open(*kind);
       i++) {
    status = stick_link_read(table + i / per_sector, 1, p);
    if (status != STICK_OK)
      break;
    const uint8_t *entry = p + i % per_sector * size;
    uint64_t first = get64(entry + 32), last = get64(entry + 40);
    if (first && last >= first && memcmp(entry, efi, sizeof(efi)))
      status = look_at(first, last - first + 1, p, kind);
  }
  return status;
}

static stick_status_t find_volume(volume_kind_t *kind) {
  uint8_t *p = malloc(MAX_SECTOR);
  if (!p)
    return STICK_NO_MEMORY;
  *kind = OTHER;
  // The whole stick, or the first good partition of it
  stick_status_t status = look_at(0, s.device.sectors, p, kind);
  if (status == STICK_OK && *kind == OTHER && p[510] == 0x55 &&
      p[511] == 0xAA) {
    uint8_t table[64];
    memcpy(table, p + 446, sizeof(table));
    for (int i = 0; i < 4 && status == STICK_OK; i++) {
      const uint8_t *entry = table + 16 * i;
      if (entry[4] == 0xEE)
        status = look_at_gpt(p, kind);
      else if (entry[4])
        status = look_at(get32(entry + 8), get32(entry + 12), p, kind);
    }
  }
  free(p);
  return status;
}

// --- Its sectors ---------------------------------------------------------

static bool note(stick_status_t status) {
  if (status != STICK_OK)
    s.failed = status;
  return status == STICK_OK;
}

static bool plain_read(void *arg, uint64_t sector, uint32_t count,
                       uint8_t *data) {
  (void)arg;
  return note(stick_link_read(s.first + sector, count, data));
}

static bool plain_write(void *arg, uint64_t sector, uint32_t count,
                        const uint8_t *data) {
  (void)arg;
  return note(stick_link_write(s.first + sector, count, data));
}

static bool plain_flush(void *arg) {
  (void)arg;
  return note(stick_link_flush());
}

static stick_status_t sealed_read(void *arg, uint64_t offset, uint8_t *data,
                                  size_t len) {
  (void)arg;
  uint32_t size = s.device.sector_size;
  return stick_link_read(s.first + offset / size, (uint32_t)(len / size), data);
}

static bool opened_read(void *arg, uint64_t sector, uint32_t count,
                        uint8_t *data) {
  (void)arg;
  uint32_t size = s.bitlocker.sector_size;
  return note(
      bitlocker_read(&s.bitlocker, sector * size, data, (size_t)count * size));
}

// --- Files ---------------------------------------------------------------

static stick_status_t status_of(stick_fat_status_t status) {
  if (status != STICK_FAT_OK && s.failed != STICK_OK) {
    stick_status_t failed = s.failed;
    s.failed = STICK_OK;
    return failed;
  }
  switch (status) {
  case STICK_FAT_OK:
    return STICK_OK;
  case STICK_FAT_NO_FILESYSTEM:
    return STICK_NO_FILESYSTEM;
  case STICK_FAT_NOT_FOUND:
    return STICK_NOT_FOUND;
  case STICK_FAT_NO_MEMORY:
    return STICK_NO_MEMORY;
  case STICK_FAT_TOO_BIG:
    return STICK_TOO_BIG;
  case STICK_FAT_FULL:
    return STICK_FULL;
  case STICK_FAT_READ_ONLY:
    return STICK_PROTECTED;
  default:
    return STICK_IO;
  }
}

stick_status_t usb_stick_open(uint32_t timeout_ms, bool *locked) {
  *locked = false;
  stick_status_t status = stick_link_open(&s.device, timeout_ms);
  if (status != STICK_OK)
    return status;
  if (s.device.sector_size < 512 || s.device.sector_size > MAX_SECTOR)
    return STICK_NO_FILESYSTEM;
  volume_kind_t kind;
  status = find_volume(&kind);
  if (status != STICK_OK)
    return status;
  s.failed = STICK_OK;
  if (kind == NTFS)
    return STICK_NTFS;
  if (kind == OTHER)
    return STICK_NO_FILESYSTEM;
  if (kind == LOCKED) {
    *locked = true;
    return bitlocker_find(&s.bitlocker, sealed_read, NULL,
                          s.sectors * s.device.sector_size,
                          s.device.sector_size);
  }
  const stick_fat_disk_t disk = {.read = plain_read,
                                 .write = plain_write,
                                 .flush = plain_flush,
                                 .sector_size = s.device.sector_size,
                                 .sectors = s.sectors};
  return status_of(stick_fat_open(&disk));
}

stick_status_t usb_stick_unlock(const char *password, key_stretch_tick_t tick,
                                void *arg) {
  stick_status_t status = bitlocker_unlock(&s.bitlocker, password, tick, arg);
  if (status != STICK_OK)
    return status;
  uint32_t size = s.bitlocker.sector_size;
  uint8_t *p = malloc(size);
  if (!p)
    return STICK_NO_MEMORY;
  status = bitlocker_read(&s.bitlocker, 0, p, size);
  volume_kind_t kind = status == STICK_OK ? kind_of(p) : OTHER;
  secure_memzero(p, size);
  free(p);
  if (status != STICK_OK)
    return status;
  if (kind != FAT)
    return kind == NTFS ? STICK_NTFS : STICK_NO_FILESYSTEM;
  // No way to write: what Kern does not understand, it must not change.
  const stick_fat_disk_t disk = {.read = opened_read,
                                 .sector_size = size,
                                 .sectors = s.bitlocker.size / size};
  return status_of(stick_fat_open(&disk));
}

stick_status_t usb_stick_check(void) { return stick_link_check(); }

stick_status_t usb_stick_list(const char *path, size_t max,
                              stick_fat_entry_t **entries, size_t *count,
                              bool *more) {
  return status_of(stick_fat_list(path, max, entries, count, more));
}

stick_status_t usb_stick_read(const char *path, size_t max, uint8_t **data,
                              size_t *len) {
  return status_of(stick_fat_read(path, max, data, len));
}

stick_status_t usb_stick_exists(const char *path) {
  return status_of(stick_fat_exists(path));
}

stick_status_t usb_stick_write(const char *path, const uint8_t *data,
                               size_t len) {
  stick_status_t status = status_of(stick_fat_write(path, data, len));
  if (status != STICK_OK)
    return status;
  uint8_t *back = NULL;
  size_t back_len = 0;
  status = usb_stick_read(path, len, &back, &back_len);
  if (status == STICK_OK && (back_len != len || memcmp(back, data, len)))
    status = STICK_IO;
  SECURE_FREE_BUFFER(back, back_len);
  return status;
}

void usb_stick_close(void) {
  stick_fat_close();
  bitlocker_close(&s.bitlocker);
  secure_memzero(&s, sizeof(s));
  stick_link_close();
}
