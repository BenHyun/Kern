/*
 * Smart card readers (USB CCID 1.1) and the cards in them (ISO 7816-3).
 *
 * Readers differ in how much they do by themselves. Those that take whole
 * commands are handed them; for those that only carry the bytes, the T=0 and
 * T=1 protocols of the card are run here.
 */
#ifndef CCID_H
#define CCID_H

#include "../utils/attributes.h"
#include "card_status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CCID_MAX_COMMAND 261  // Header, length, 255 bytes, expected length
#define CCID_MAX_RESPONSE 258 // 256 bytes and the status word

typedef struct {
  uint8_t interface;
  uint8_t alternate;
  uint8_t endpoint_in;
  uint8_t endpoint_out;
  uint16_t packet_in;
  uint8_t voltages;
  uint32_t protocols;
  uint32_t clock_khz;
  uint32_t max_rate; // Bits a second
  uint32_t max_ifsd;
  uint32_t features;
  uint32_t max_message;
} ccid_interface_t;

typedef struct {
  bool inverse;
  uint8_t protocol; // The one to use, 0 or 1
  uint8_t fi_di;    // Speed to use without a negotiation
  uint8_t offered;  // Speed that can be negotiated, or 0
  uint8_t guard;
  uint8_t wi;      // T=0
  uint8_t bwi_cwi; // T=1
  uint8_t ifsc;    // T=1
  bool crc;        // T=1, instead of the plain checksum
} card_atr_t;

/* Finds the reader in a configuration descriptor. */
KERN_WARN_UNUSED_RESULT bool ccid_find_interface(const uint8_t *descriptors,
                                                 size_t len,
                                                 ccid_interface_t *out);

KERN_WARN_UNUSED_RESULT bool card_parse_atr(const uint8_t *atr, size_t len,
                                            card_atr_t *out);

/* Finds a reader within timeout_ms and wakes the card in it. */
KERN_WARN_UNUSED_RESULT card_status_t ccid_connect(uint32_t timeout_ms);

/* Sends one command and collects the answer, status word included. */
KERN_WARN_UNUSED_RESULT card_status_t ccid_transmit(const uint8_t *command,
                                                    size_t len,
                                                    uint8_t *response,
                                                    size_t size,
                                                    size_t *response_len);

/* Powers the card down, wipes the buffers and turns the USB port off. */
void ccid_disconnect(void);

#endif // CCID_H
