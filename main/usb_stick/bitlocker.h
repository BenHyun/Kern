/*
 * BitLocker and BitLocker To Go volumes, opened with their password and only
 * read. Written from the published descriptions of the format.
 *
 * Recovery keys, TPM and key files are not supported, nor is a volume whose
 * encryption was not finished.
 */
#ifndef BITLOCKER_H
#define BITLOCKER_H

#include "../utils/attributes.h"
#include "key_stretch.h"
#include "stick_status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Reads len bytes at an offset into the volume, both in whole sectors. */
typedef stick_status_t (*bitlocker_read_t)(void *arg, uint64_t offset,
                                           uint8_t *data, size_t len);

#define BITLOCKER_MAX_PASSWORD 256 // UTF-16 units

typedef struct {
  bitlocker_read_t read;
  void *arg;
  uint64_t size;
  uint32_t sector_size; // Of the encryption; reads are a multiple of it
  uint16_t method;
  uint64_t metadata[3]; // Places of the three copies of the headers
  uint64_t moved_at;    // Where the first sectors of the volume are kept
  uint64_t moved_len;
  uint8_t salt[16];
  uint8_t master[72];  // Encrypted volume master key: nonce, tag, key
  uint8_t volume[120]; // Encrypted volume key, the same way
  size_t master_len, volume_len;
  uint8_t key[64]; // Once it is open
  bool open;
} bitlocker_t;

/* Whether the first 512 bytes of a volume are BitLocker's */
KERN_WARN_UNUSED_RESULT bool bitlocker_is(const uint8_t boot[512]);

/* Reads the headers of a volume of size bytes. device_sector is the smallest
 * piece that read takes. */
KERN_WARN_UNUSED_RESULT stick_status_t bitlocker_find(bitlocker_t *volume,
                                                      bitlocker_read_t read,
                                                      void *arg, uint64_t size,
                                                      uint32_t device_sector);

/* Takes the password in UTF-8. Long: see key_stretch.h. */
KERN_WARN_UNUSED_RESULT stick_status_t bitlocker_unlock(bitlocker_t *volume,
                                                        const char *password,
                                                        key_stretch_tick_t tick,
                                                        void *tick_arg);

/* Reads what the volume holds, decrypted. */
KERN_WARN_UNUSED_RESULT stick_status_t bitlocker_read(const bitlocker_t *volume,
                                                      uint64_t offset,
                                                      uint8_t *data,
                                                      size_t len);

/* Forgets the keys. */
void bitlocker_close(bitlocker_t *volume);

#endif // BITLOCKER_H
