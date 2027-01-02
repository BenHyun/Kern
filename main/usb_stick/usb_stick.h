/*
 * A memory stick on the USB port and the files on it: FAT or exFAT, on its own
 * or inside a BitLocker volume. BitLocker volumes are only read.
 *
 * All of it is for a worker task, one call at a time.
 */
#ifndef USB_STICK_H
#define USB_STICK_H

#include "../utils/attributes.h"
#include "key_stretch.h"
#include "stick_status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stick_fat.h>

/* Waits up to timeout_ms for a stick. With *locked, it is a BitLocker stick
 * that needs usb_stick_unlock() next. */
KERN_WARN_UNUSED_RESULT stick_status_t usb_stick_open(uint32_t timeout_ms,
                                                      bool *locked);

KERN_WARN_UNUSED_RESULT stick_status_t usb_stick_unlock(const char *password,
                                                        key_stretch_tick_t tick,
                                                        void *arg);

/* Whether the stick is still there */
KERN_WARN_UNUSED_RESULT stick_status_t usb_stick_check(void);

/* See stick_fat.h. Free the list with stick_fat_free_list(). */
KERN_WARN_UNUSED_RESULT stick_status_t
usb_stick_list(const char *path, size_t max, stick_fat_entry_t **entries,
               size_t *count, bool *more);

/* Wipe and free *data, which has a 0 behind it. */
KERN_WARN_UNUSED_RESULT stick_status_t usb_stick_read(const char *path,
                                                      size_t max,
                                                      uint8_t **data,
                                                      size_t *len);

KERN_WARN_UNUSED_RESULT stick_status_t usb_stick_exists(const char *path);

/* Writes a file and compares what the stick then holds. */
KERN_WARN_UNUSED_RESULT stick_status_t usb_stick_write(const char *path,
                                                       const uint8_t *data,
                                                       size_t len);

/* Forgets the keys and everything read, and turns the port off. */
void usb_stick_close(void);

#endif // USB_STICK_H
