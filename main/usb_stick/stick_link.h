/*
 * The USB side of a memory stick: finds it and carries its sectors.
 *
 * stick_usb.c does it with the USB host of the ESP32-P4. The simulator and the
 * tests have their own, with an image file behind it.
 *
 * One task at a time. Nothing runs between the calls: the port is only served
 * while one of them waits.
 */
#ifndef STICK_LINK_H
#define STICK_LINK_H

#include "../utils/attributes.h"
#include "stick_status.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint32_t sector_size; // 512 to 4096, a power of two
  uint64_t sectors;
} stick_size_t;

/* Starts the USB port if it is off, and waits up to timeout_ms for a stick.
 * On STICK_NO_DEVICE the port stays on, so that calling again goes on looking.
 */
KERN_WARN_UNUSED_RESULT stick_status_t stick_link_open(stick_size_t *size,
                                                       uint32_t timeout_ms);

/* Whether the stick is still there */
KERN_WARN_UNUSED_RESULT stick_status_t stick_link_check(void);

KERN_WARN_UNUSED_RESULT stick_status_t stick_link_read(uint64_t sector,
                                                       uint32_t count,
                                                       uint8_t *data);

KERN_WARN_UNUSED_RESULT stick_status_t stick_link_write(uint64_t sector,
                                                        uint32_t count,
                                                        const uint8_t *data);

/* Has the stick finish what it was given to write. */
KERN_WARN_UNUSED_RESULT stick_status_t stick_link_flush(void);

/* Lets go of the stick and turns the port off. */
void stick_link_close(void);

/* From another task: ends every wait early, until stick_link_close(). */
void stick_link_cancel(void);

#endif // STICK_LINK_H
