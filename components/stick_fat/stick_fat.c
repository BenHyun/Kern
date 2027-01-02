#include "stick_fat.h"
#include "fatfs/diskio.h"
#include "fatfs/ff.h"
#include <stdlib.h>
#include <string.h>

#define MAX_PATH 1024

static struct {
  stick_fat_disk_t disk;
  FATFS fs;
  bool open;
} s;

static void *(*const volatile wipe)(void *, int, size_t) = memset;

/* --- What FatFs asks for ------------------------------------------------- */

DSTATUS disk_initialize(BYTE drive) { return disk_status(drive); }

DSTATUS disk_status(BYTE drive) {
  if (drive || !s.disk.read)
    return STA_NOINIT;
  return s.disk.write ? 0 : STA_PROTECT;
}

static bool within(LBA_t sector, UINT count) {
  return sector <= s.disk.sectors && count <= s.disk.sectors - sector;
}

DRESULT disk_read(BYTE drive, BYTE *data, LBA_t sector, UINT count) {
  (void)drive;
  if (!within(sector, count))
    return RES_PARERR;
  return s.disk.read(s.disk.arg, sector, count, data) ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE drive, const BYTE *data, LBA_t sector, UINT count) {
  (void)drive;
  if (!s.disk.write)
    return RES_WRPRT;
  if (!within(sector, count))
    return RES_PARERR;
  return s.disk.write(s.disk.arg, sector, count, data) ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *data) {
  (void)drive;
  switch (command) {
  case CTRL_SYNC:
    return !s.disk.flush || s.disk.flush(s.disk.arg) ? RES_OK : RES_ERROR;
  case GET_SECTOR_SIZE:
    *(WORD *)data = (WORD)s.disk.sector_size;
    return RES_OK;
  case GET_SECTOR_COUNT:
    *(LBA_t *)data = s.disk.sectors;
    return RES_OK;
  case GET_BLOCK_SIZE:
    *(DWORD *)data = 1;
    return RES_OK;
  default:
    return RES_PARERR;
  }
}

void *ff_memalloc(UINT size) { return malloc(size); }

void ff_memfree(void *block) { free(block); }

/* ------------------------------------------------------------------------- */

static stick_fat_status_t status_of(FRESULT result) {
  switch (result) {
  case FR_OK:
    return STICK_FAT_OK;
  case FR_NO_FILE:
  case FR_NO_PATH:
  case FR_INVALID_NAME:
    return STICK_FAT_NOT_FOUND;
  case FR_NO_FILESYSTEM:
    return STICK_FAT_NO_FILESYSTEM;
  case FR_NOT_ENOUGH_CORE:
    return STICK_FAT_NO_MEMORY;
  case FR_WRITE_PROTECTED:
    return STICK_FAT_READ_ONLY;
  case FR_DENIED:
    return STICK_FAT_FULL;
  default:
    return STICK_FAT_IO;
  }
}

stick_fat_status_t stick_fat_open(const stick_fat_disk_t *disk) {
  stick_fat_close();
  if (disk->sector_size < FF_MIN_SS || disk->sector_size > FF_MAX_SS)
    return STICK_FAT_NO_FILESYSTEM;
  s.disk = *disk;
  s.open = true;
  stick_fat_status_t status = status_of(f_mount(&s.fs, "", 1));
  if (status != STICK_FAT_OK)
    stick_fat_close();
  return status;
}

void stick_fat_close(void) {
  if (s.open)
    (void)f_mount(NULL, "", 0);
  wipe(&s, 0, sizeof(s));
}

#if FF_USE_MKFS
stick_fat_status_t stick_fat_format(const stick_fat_disk_t *disk, bool exfat) {
  static BYTE work[65536];
  /* From 34 MB on there is room for the clusters that make it FAT32. */
  bool fat32 = !exfat && disk->sectors >= 69632;
  const MKFS_PARM how = {.fmt = (BYTE)((exfat   ? FM_EXFAT
                                        : fat32 ? FM_FAT32
                                                : FM_FAT) |
                                       FM_SFD),
                         .au_size = fat32 ? 512 : 0};
  stick_fat_close();
  s.disk = *disk;
  stick_fat_status_t status = status_of(f_mkfs("", &how, work, sizeof(work)));
  stick_fat_close();
  return status;
}
#endif

static bool can_hold(const FIL *file, size_t max) {
  return f_size(file) <= max;
}

stick_fat_status_t stick_fat_list(const char *path, size_t max,
                                  stick_fat_entry_t **entries, size_t *count,
                                  bool *more) {
  FF_DIR dir;
  stick_fat_entry_t *list = NULL;
  size_t n = 0;
  *entries = NULL;
  *count = 0;
  *more = false;
  FILINFO *info = malloc(sizeof(*info));
  if (!info)
    return STICK_FAT_NO_MEMORY;
  FRESULT result = s.open ? f_opendir(&dir, path) : FR_NOT_READY;
  bool opened = result == FR_OK;
  while (result == FR_OK) {
    result = f_readdir(&dir, info);
    if (result != FR_OK || !info->fname[0])
      break;
    if (info->fattrib & (AM_HID | AM_SYS) || info->fname[0] == '.')
      continue;
    if (n == max) {
      *more = true;
      break;
    }
    stick_fat_entry_t *grown = realloc(list, (n + 1) * sizeof(*list));
    char *name = grown ? strdup(info->fname) : NULL;
    if (grown)
      list = grown;
    if (!name) {
      result = FR_NOT_ENOUGH_CORE;
      break;
    }
    list[n].name = name;
    list[n].is_dir = info->fattrib & AM_DIR;
    list[n++].size = info->fsize;
  }
  if (opened)
    (void)f_closedir(&dir);
  free(info);
  if (result != FR_OK) {
    stick_fat_free_list(list, n);
    return status_of(result);
  }
  *entries = list;
  *count = n;
  return STICK_FAT_OK;
}

void stick_fat_free_list(stick_fat_entry_t *entries, size_t count) {
  for (size_t i = 0; i < count; i++)
    free(entries[i].name);
  free(entries);
}

stick_fat_status_t stick_fat_read(const char *path, size_t max, uint8_t **data,
                                  size_t *len) {
  FIL file;
  *data = NULL;
  *len = 0;
  FRESULT result = s.open ? f_open(&file, path, FA_READ) : FR_NOT_READY;
  if (result != FR_OK)
    return status_of(result);
  stick_fat_status_t status = STICK_FAT_OK;
  size_t size = can_hold(&file, max) ? (size_t)f_size(&file) : 0;
  if (!can_hold(&file, max))
    status = STICK_FAT_TOO_BIG;
  else if (!(*data = malloc(size + 1)))
    status = STICK_FAT_NO_MEMORY;
  for (size_t at = 0; at < size && status == STICK_FAT_OK;) {
    UINT got = 0, want = size - at > 65536 ? 65536 : (UINT)(size - at);
    result = f_read(&file, *data + at, want, &got);
    if (result != FR_OK || got != want)
      status = result == FR_OK ? STICK_FAT_IO : status_of(result);
    at += got;
  }
  (void)f_close(&file);
  if (status != STICK_FAT_OK) {
    if (*data)
      wipe(*data, 0, size + 1);
    free(*data);
    *data = NULL;
    return status;
  }
  (*data)[size] = 0;
  *len = size;
  return STICK_FAT_OK;
}

stick_fat_status_t stick_fat_exists(const char *path) {
  return s.open ? status_of(f_stat(path, NULL)) : STICK_FAT_IO;
}

static FRESULT make_folders(const char *path) {
  char part[MAX_PATH];
  for (const char *end = strchr(path + 1, '/'); end;
       end = strchr(end + 1, '/')) {
    memcpy(part, path, (size_t)(end - path));
    part[end - path] = '\0';
    FRESULT result = f_mkdir(part);
    if (result != FR_OK && result != FR_EXIST)
      return result;
  }
  return FR_OK;
}

stick_fat_status_t stick_fat_write(const char *path, const uint8_t *data,
                                   size_t len) {
  FIL file;
  UINT put = 0;
  if (!s.open || strlen(path) >= MAX_PATH || len > UINT32_MAX)
    return STICK_FAT_IO;
  FRESULT result = make_folders(path);
  if (result == FR_OK)
    result = f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS);
  if (result != FR_OK)
    return status_of(result);
  result = f_write(&file, data, (UINT)len, &put);
  FRESULT closed = f_close(&file);
  if (result == FR_OK)
    result = closed;
  if (result == FR_OK && put != len)
    result = FR_DENIED;
  if (result != FR_OK)
    (void)f_unlink(path);
  return status_of(result);
}

uint16_t stick_fat_from_cp949(uint16_t code) {
  return ff_oem2uni(code, FF_CODE_PAGE);
}
