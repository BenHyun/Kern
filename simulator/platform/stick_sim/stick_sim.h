/*
 * A pretend memory stick on the USB port, kept in memory, and what it takes to
 * fill it: a FAT or exFAT volume, Excel files, and BitLocker around it all.
 * The BitLocker side is written apart from Kern's, on mbedTLS alone.
 */
#ifndef STICK_SIM_H
#define STICK_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  bool absent;      // Nothing plugged in
  bool other;       // Another USB device instead
  bool protect;     // A stick with its switch on "lock"
  int unplug_after; // Reads until it is pulled out
  int fail_after;   // Writes until one fails
  uint8_t *image;
  size_t size;
  uint32_t sector_size;
  unsigned reads, writes;
} stick_sim_t;

extern stick_sim_t stick_sim;

/* An empty stick with one volume, which begins at sector first: 0 for the whole
 * stick, more for a partition table in front of it. */
void stick_sim_format(size_t size, bool exfat, uint32_t first, bool gpt);

void stick_sim_add_file(const char *path, const void *data, size_t len);

typedef struct {
  const char *name; // As in the XML
  const char *rows; // The XML inside of <sheetData>
} stick_sim_sheet_t;

/* An Excel file. shared is the XML inside of <sst>, or NULL. */
uint8_t *stick_sim_xlsx(const stick_sim_sheet_t *sheets, size_t count,
                        const char *shared, size_t *len);

typedef enum {
  STICK_SIM_CBC_128 = 0x8002,
  STICK_SIM_CBC_256,
  STICK_SIM_XTS_128,
  STICK_SIM_XTS_256,
} stick_sim_method_t;

/* Encrypts the volume of the stick, as BitLocker To Go or as on a hard disk. */
void stick_sim_lock(const char *password, stick_sim_method_t method,
                    bool to_go);

#endif // STICK_SIM_H
