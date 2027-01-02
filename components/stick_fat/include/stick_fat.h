/*
 * Files on a FAT or exFAT volume that is reached through two functions.
 *
 * One volume at a time, and one task. Paths are UTF-8 and start at the root,
 * with "/" between names. What is read into the buffers of this component is
 * wiped by stick_fat_close().
 */
#ifndef STICK_FAT_H
#define STICK_FAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
  STICK_FAT_OK = 0,
  STICK_FAT_IO,
  STICK_FAT_NO_FILESYSTEM,
  STICK_FAT_NOT_FOUND,
  STICK_FAT_NO_MEMORY,
  STICK_FAT_TOO_BIG,
  STICK_FAT_FULL,
  STICK_FAT_READ_ONLY,
} stick_fat_status_t;

typedef struct {
  bool (*read)(void *arg, uint64_t sector, uint32_t count, uint8_t *data);
  /* NULL for a volume that must not be changed */
  bool (*write)(void *arg, uint64_t sector, uint32_t count,
                const uint8_t *data);
  bool (*flush)(void *arg);
  void *arg;
  uint32_t sector_size; /* 512 to 4096 */
  uint64_t sectors;
} stick_fat_disk_t;

typedef struct {
  char *name;
  bool is_dir;
  uint64_t size;
} stick_fat_entry_t;

/* disk is copied. */
stick_fat_status_t stick_fat_open(const stick_fat_disk_t *disk);
void stick_fat_close(void);

/* Folders and files that are not hidden, in the order of the volume, at most
 * max. *more tells of others. */
stick_fat_status_t stick_fat_list(const char *path, size_t max,
                                  stick_fat_entry_t **entries, size_t *count,
                                  bool *more);
void stick_fat_free_list(stick_fat_entry_t *entries, size_t count);

/* A whole file of at most max bytes. The caller wipes and frees *data. */
stick_fat_status_t stick_fat_read(const char *path, size_t max, uint8_t **data,
                                  size_t *len);

stick_fat_status_t stick_fat_exists(const char *path);

/* Writes a whole file, in folders that are made if needed. */
stick_fat_status_t stick_fat_write(const char *path, const uint8_t *data,
                                   size_t len);

/* Only for the tests and the simulator, which build with FF_USE_MKFS */
stick_fat_status_t stick_fat_format(const stick_fat_disk_t *disk, bool exfat);

/* One character of Korean Windows text, of one or two bytes. 0 if it is none.
 */
uint16_t stick_fat_from_cp949(uint16_t code);

#endif /* STICK_FAT_H */
