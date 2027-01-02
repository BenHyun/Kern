/*
 * The USB side of a smart card reader: finds it and carries its messages.
 *
 * ccid_usb.c does it with the USB host of the ESP32-P4. The simulator and the
 * tests have their own, with a pretend reader behind it.
 *
 * One task at a time. Nothing runs between the calls: the port is only served
 * while one of them waits.
 */
#ifndef CCID_LINK_H
#define CCID_LINK_H

#include "../utils/attributes.h"
#include "card_status.h"
#include <stddef.h>
#include <stdint.h>

// The descriptors of the reader, to be read with ccid_find_interface()
#define CCID_LINK_MAX_DESCRIPTORS 512

/* Starts the USB port if it is off, and waits up to timeout_ms for a reader.
 * On CARD_NO_READER the port stays on, so that calling again goes on looking.
 */
KERN_WARN_UNUSED_RESULT card_status_t
ccid_link_open(uint8_t descriptors[CCID_LINK_MAX_DESCRIPTORS], size_t *len,
               uint32_t timeout_ms);

KERN_WARN_UNUSED_RESULT card_status_t ccid_link_send(const uint8_t *data,
                                                     size_t len);

/* One USB packet or more. *len may come back as 0: read on. */
KERN_WARN_UNUSED_RESULT card_status_t ccid_link_receive(uint8_t *data,
                                                        size_t size,
                                                        size_t *len,
                                                        uint32_t timeout_ms);

/* Lets go of the reader and turns the port off. */
void ccid_link_close(void);

/* From another task: ends every wait early, until ccid_link_close(). */
void ccid_link_cancel(void);

#endif // CCID_LINK_H
