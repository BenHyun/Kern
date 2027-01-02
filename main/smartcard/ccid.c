// Smart card readers (USB CCID) and the protocols of the cards in them

#include "ccid.h"
#include "../utils/secure_mem.h"
#include "ccid_link.h"
#include <string.h>

#define HEADER 10
#define MAX_MESSAGE (HEADER + 512)
#define ANSWER_TIMEOUT_MS 20000
#define MAX_STALE 8

// Messages to the reader, and its answers
#define POWER_ON 0x62
#define POWER_OFF 0x63
#define SLOT_STATUS 0x65
#define TRANSFER 0x6F
#define SET_PARAMETERS 0x61
#define GET_PARAMETERS 0x6C
#define DATA_BLOCK 0x80
#define SLOT_ANSWER 0x81
#define PARAMETERS 0x82

#define FEATURE_AUTO_VOLTAGE 0x08
#define FEATURE_NEGOTIATES 0xC0 // Agrees on the speed with the card by itself
#define FEATURE_AUTO_IFSD 0x400
#define LEVEL_MASK 0x70000
#define LEVEL_BYTES 0x10000 // Whole protocol blocks
#define LEVEL_SHORT 0x20000 // Whole commands

#define ERROR_MUTE 0xFE

#define T1_MAX_INF 254
#define T1_MAX_BLOCK (3 + T1_MAX_INF + 1)
#define T1_TRIES 4

static struct {
  ccid_interface_t reader;
  bool open;
  uint8_t sequence;
  uint8_t protocol;
  uint8_t wait_factor; // Longer waits the card asked for, T=1
  uint8_t ifsc;
  uint8_t send_number, receive_number; // T=1
  uint8_t out[MAX_MESSAGE];
  uint8_t in[MAX_MESSAGE];
} s;

static uint32_t read_le32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

// --- Descriptors ---------------------------------------------------------

bool ccid_find_interface(const uint8_t *d, size_t len, ccid_interface_t *out) {
  bool inside = false, described = false;
  ccid_interface_t found = {0};

  for (size_t at = 0; at + 2 <= len; at += d[at]) {
    uint8_t size = d[at], type = d[at + 1];
    if (size < 2 || at + size > len)
      break;
    if (type == 0x04 && size >= 9) {
      if (inside && described && found.endpoint_in && found.endpoint_out)
        break;
      memset(&found, 0, sizeof(found));
      described = false;
      inside = d[at + 5] == 0x0B;
      found.interface = d[at + 2];
      found.alternate = d[at + 3];
    } else if (inside && type == 0x21 && size >= 54) {
      described = true;
      found.voltages = d[at + 5];
      found.protocols = read_le32(d + at + 6);
      found.clock_khz = read_le32(d + at + 10);
      found.max_rate = read_le32(d + at + 23);
      found.max_ifsd = read_le32(d + at + 28);
      found.features = read_le32(d + at + 40);
      found.max_message = read_le32(d + at + 44);
    } else if (inside && type == 0x05 && size >= 7 && (d[at + 3] & 3) == 2) {
      if (d[at + 2] & 0x80) {
        found.endpoint_in = d[at + 2];
        found.packet_in = (uint16_t)((d[at + 4] | d[at + 5] << 8) & 0x7FF);
      } else {
        found.endpoint_out = d[at + 2];
      }
    }
  }
  if (!inside || !described || !found.endpoint_in || !found.endpoint_out ||
      !found.packet_in)
    return false;
  *out = found;
  return true;
}

// --- Answer to reset -----------------------------------------------------

bool card_parse_atr(const uint8_t *atr, size_t len, card_atr_t *out) {
  card_atr_t a = {
      .fi_di = 0x11, .guard = 0, .wi = 10, .bwi_cwi = 0x4D, .ifsc = 32};
  if (len < 2 || (atr[0] != 0x3B && atr[0] != 0x3F))
    return false;
  a.inverse = atr[0] == 0x3F;

  size_t at = 2;
  uint8_t present = atr[1] >> 4;
  uint8_t offered = 0; // Protocol the group being read is about
  bool first_offer = true, t1_block = false, t1_check = false, t1_wait = false;
  for (int group = 1; present; group++) {
    uint8_t value[4] = {0};
    for (int i = 0; i < 4; i++)
      if (present >> i & 1) {
        if (at >= len)
          return false;
        value[i] = atr[at++];
      }
    if (group == 1) {
      if (present & 4)
        a.guard = value[2];
      if (present & 1)
        a.offered = value[0];
    } else if (group == 2) {
      if (present & 1) {
        // Fixed speed and protocol. Without this byte the card starts at the
        // basic speed, whatever faster one it offers.
        a.protocol = value[0] & 0x0F;
        first_offer = false;
        if (value[0] & 0x10)
          return false;
        if (a.offered)
          a.fi_di = a.offered;
        a.offered = 0;
      }
      if (present & 4 && offered == 0)
        a.wi = value[2];
    } else if (offered == 1) {
      if (present & 1 && !t1_block) {
        a.ifsc = value[0];
        t1_block = true;
      }
      if (present & 2 && !t1_wait) {
        a.bwi_cwi = value[1];
        t1_wait = true;
      }
      if (present & 4 && !t1_check) {
        a.crc = value[2] & 1;
        t1_check = true;
      }
    }
    if (!(present & 8))
      break;
    offered = value[3] & 0x0F;
    if (first_offer) {
      a.protocol = offered;
      first_offer = false;
    }
    present = value[3] >> 4;
  }
  if (a.offered == a.fi_di)
    a.offered = 0;
  if (a.protocol > 1 || a.ifsc == 0 || a.ifsc == 0xFF)
    return false;
  *out = a;
  return true;
}

// --- Messages ------------------------------------------------------------

/* Sends one message and waits for its answer, whose data ends up behind the
 * header in s.in. */
static card_status_t exchange(uint8_t type, uint8_t b7, uint8_t b8, uint8_t b9,
                              const uint8_t *data, size_t len, uint8_t expected,
                              size_t *answer_len) {
  *answer_len = 0;
  if (len > sizeof(s.out) - HEADER || HEADER + len > s.reader.max_message)
    return CARD_READER_UNSUPPORTED;
  uint8_t sequence = s.sequence++;
  memset(s.out, 0, HEADER);
  s.out[0] = type;
  s.out[1] = (uint8_t)len;
  s.out[2] = (uint8_t)(len >> 8);
  s.out[6] = sequence;
  s.out[7] = b7;
  s.out[8] = b8;
  s.out[9] = b9;
  if (len)
    memcpy(s.out + HEADER, data, len);
  card_status_t status = ccid_link_send(s.out, HEADER + len);
  if (status == CARD_NO_READER)
    s.open = false;
  if (status != CARD_OK)
    return status;

  for (int stale = 0; stale < MAX_STALE;) {
    size_t have = 0, want = HEADER;
    while (have < want) {
      size_t got = 0;
      status = ccid_link_receive(s.in + have, sizeof(s.in) - have, &got,
                                 ANSWER_TIMEOUT_MS);
      if (status == CARD_NO_READER)
        s.open = false;
      if (status != CARD_OK)
        return status;
      have += got;
      if (have >= HEADER) {
        uint32_t body = read_le32(s.in + 1);
        if (body > sizeof(s.in) - HEADER)
          return CARD_IO;
        want = HEADER + body;
      }
    }
    if (s.in[6] != sequence || s.in[5] != 0) {
      stale++; // Left over from a command that was given up
      continue;
    }
    uint8_t command = s.in[7] >> 6, card = s.in[7] & 3;
    if (command == 2)
      continue; // The card is working and wants more time
    if (card == 2)
      return CARD_NO_CARD;
    if (command == 1)
      return s.in[8] == ERROR_MUTE ? CARD_MUTE : CARD_IO;
    if (s.in[0] != expected)
      return CARD_IO;
    *answer_len = want - HEADER;
    return CARD_OK;
  }
  return CARD_IO;
}

// --- T=1 -----------------------------------------------------------------

static size_t t1_build(uint8_t *block, uint8_t control, const uint8_t *data,
                       size_t len) {
  block[0] = 0;
  block[1] = control;
  block[2] = (uint8_t)len;
  if (len)
    memcpy(block + 3, data, len);
  uint8_t check = 0;
  for (size_t i = 0; i < 3 + len; i++)
    check ^= block[i];
  block[3 + len] = check;
  return 4 + len;
}

static bool t1_valid(const uint8_t *block, size_t len) {
  if (len < 4 || block[2] == 0xFF || len != 4u + block[2])
    return false;
  uint8_t check = 0;
  for (size_t i = 0; i < len; i++)
    check ^= block[i];
  return check == 0;
}

static card_status_t t1_exchange(const uint8_t *block, size_t len,
                                 bool *valid) {
  size_t got = 0;
  card_status_t status =
      exchange(TRANSFER, s.wait_factor, 0, 0, block, len, DATA_BLOCK, &got);
  s.wait_factor = 0;
  *valid = status == CARD_OK && t1_valid(s.in + HEADER, got);
  // A damaged or missing block is asked for again; anything else is final.
  return status == CARD_IO || status == CARD_MUTE ? CARD_OK : status;
}

static card_status_t t1_transmit(const uint8_t *command, size_t len,
                                 uint8_t *response, size_t size,
                                 size_t *response_len) {
  uint8_t last[T1_MAX_BLOCK]; // Block with data, to repeat when it got lost
  uint8_t other[T1_MAX_BLOCK];
  size_t sent = 0, received = 0, last_len = 0;
  size_t chunk = len < s.ifsc ? len : s.ifsc;
  bool receiving = false;
  card_status_t status = CARD_IO;

  last_len =
      t1_build(last, (uint8_t)(s.send_number << 6 | (chunk < len ? 0x20 : 0)),
               command, chunk);
  const uint8_t *block = last;
  size_t block_len = last_len;

  for (int tries = 0; tries < T1_TRIES;) {
    bool valid = false;
    status = t1_exchange(block, block_len, &valid);
    if (status != CARD_OK)
      break;
    status = CARD_IO;
    const uint8_t *in = s.in + HEADER;
    uint8_t control = valid ? in[1] : 0;
    size_t in_len = valid ? in[2] : 0;

    if (valid && !(control & 0x80)) { // Data
      if (sent + chunk < len || (control >> 6 & 1) != s.receive_number) {
        valid = false;
      } else {
        if (!receiving) {
          receiving = true;
          s.send_number ^= 1;
        }
        if (in_len > size - received)
          break;
        memcpy(response + received, in + 3, in_len);
        received += in_len;
        s.receive_number ^= 1;
        tries = 0;
        if (!(control & 0x20)) {
          *response_len = received;
          status = CARD_OK;
          break;
        }
        block = other;
        block_len =
            t1_build(other, (uint8_t)(0x80 | s.receive_number << 4), NULL, 0);
        continue;
      }
    } else if (valid && (control & 0xC0) == 0x80) { // Receipt
      if (!receiving && (control >> 4 & 1) != s.send_number) {
        if (sent + chunk >= len) // Nothing left that could follow
          break;
        sent += chunk;
        s.send_number ^= 1;
        chunk = len - sent < s.ifsc ? len - sent : s.ifsc;
        last_len = t1_build(
            last,
            (uint8_t)(s.send_number << 6 | (sent + chunk < len ? 0x20 : 0)),
            command + sent, chunk);
        tries = 0;
      } else {
        tries++;
      }
      if (!receiving) {
        block = last;
        block_len = last_len;
      } // Otherwise the card did not get the receipt: once more
      continue;
    } else if (valid) { // Housekeeping
      if (control == 0xC3 && in_len == 1) {
        s.wait_factor = in[3];
        uint8_t factor = in[3];
        block_len = t1_build(other, 0xE3, &factor, 1);
      } else if (control == 0xC1 && in_len == 1 && in[3] && in[3] != 0xFF) {
        uint8_t ifsc = in[3];
        s.ifsc = ifsc;
        block_len = t1_build(other, 0xE1, &ifsc, 1);
      } else {
        break;
      }
      block = other;
      continue;
    }
    // Not understood
    tries++;
    block = other;
    block_len =
        t1_build(other, (uint8_t)(0x81 | s.receive_number << 4), NULL, 0);
  }
  secure_memzero(last, sizeof(last));
  secure_memzero(other, sizeof(other));
  return status;
}

/* The card may then answer in blocks as long as they get. When it does not
 * agree, its short ones do as well. */
static card_status_t t1_offer_size(bool *understood) {
  *understood = true;
  if (s.reader.features & FEATURE_AUTO_IFSD)
    return CARD_OK;
  uint8_t size = s.reader.max_ifsd && s.reader.max_ifsd < T1_MAX_INF
                     ? (uint8_t)s.reader.max_ifsd
                     : T1_MAX_INF;
  uint8_t block[5];
  return t1_exchange(block, t1_build(block, 0xC1, &size, 1), understood);
}

// --- Commands ------------------------------------------------------------

static card_status_t pass(const uint8_t *data, size_t len, uint8_t *response,
                          size_t size, size_t *response_len) {
  size_t got = 0;
  card_status_t status =
      exchange(TRANSFER, 0, 0, 0, data, len, DATA_BLOCK, &got);
  if (status != CARD_OK)
    return status;
  if (got > size)
    return CARD_IO;
  memcpy(response, s.in + HEADER, got);
  *response_len = got;
  return CARD_OK;
}

static card_status_t transmit_once(const uint8_t *command, size_t len,
                                   uint8_t *response, size_t size,
                                   size_t *response_len) {
  bool whole = (s.reader.features & LEVEL_MASK) != LEVEL_BYTES;
  if (s.protocol == 1 && !whole)
    return t1_transmit(command, len, response, size, response_len);
  if (s.protocol == 1 || whole)
    return pass(command, len, response, size, response_len);

  // T=0 has no commands that both send and expect data: the card says how much
  // there is to be fetched.
  uint8_t header[5];
  if (len == 4) {
    memcpy(header, command, 4);
    header[4] = 0;
    return pass(header, 5, response, size, response_len);
  }
  if (len > 5 && len == 5u + command[4] + 1)
    len--;
  return pass(command, len, response, size, response_len);
}

card_status_t ccid_transmit(const uint8_t *command, size_t len,
                            uint8_t *response, size_t size,
                            size_t *response_len) {
  *response_len = 0;
  if (!s.open || len < 4 || len > CCID_MAX_COMMAND)
    return CARD_IO;

  size_t got = 0;
  card_status_t status = transmit_once(command, len, response, size, &got);
  if (status != CARD_OK)
    return status;
  if (got >= 2 && response[got - 2] == 0x6C && len == 5) {
    uint8_t again[5];
    memcpy(again, command, 4);
    again[4] = response[got - 1];
    status = transmit_once(again, 5, response, size, &got);
    if (status != CARD_OK)
      return status;
  }
  while (got >= 2 && response[got - 2] == 0x61) {
    uint8_t fetch[5] = {0x00, 0xC0, 0x00, 0x00, response[got - 1]};
    size_t more = 0;
    status =
        transmit_once(fetch, 5, response + got - 2, size - (got - 2), &more);
    if (status != CARD_OK)
      return status;
    if (more <= 2 && more && response[got - 2] == 0x61)
      return CARD_IO;
    got += more - 2;
    if (more < 2)
      return CARD_IO;
  }
  if (got < 2)
    return CARD_IO;
  *response_len = got;
  return CARD_OK;
}

// --- Connecting ----------------------------------------------------------

static card_status_t power_on(card_atr_t *atr) {
  size_t len;
  s.send_number = s.receive_number = 0;
  s.wait_factor = 0;
  // Whatever state an earlier visit left the card in, it starts anew.
  card_status_t status =
      exchange(POWER_OFF, 0, 0, 0, NULL, 0, SLOT_ANSWER, &len);
  if (status != CARD_OK && status != CARD_IO && status != CARD_MUTE)
    return status;

  // 5 V, 3 V and 1.8 V, or what the reader picks
  bool automatic = s.reader.features & FEATURE_AUTO_VOLTAGE;
  status = CARD_MUTE;
  for (uint8_t choice = automatic ? 0 : 1; choice <= (automatic ? 0 : 3);
       choice++) {
    if (choice && s.reader.voltages && !(s.reader.voltages >> (choice - 1) & 1))
      continue;
    status = exchange(POWER_ON, choice, 0, 0, NULL, 0, DATA_BLOCK, &len);
    if (status == CARD_OK)
      return card_parse_atr(s.in + HEADER, len, atr) ? CARD_OK : CARD_MUTE;
    if (status != CARD_IO && status != CARD_MUTE)
      return status;
  }
  return CARD_MUTE;
}

/* Whether the reader can keep up with an offered speed. */
static bool speed_fits(uint8_t fi_di) {
  static const uint16_t f[16] = {372, 372, 558, 744,  1116, 1488, 1860, 0,
                                 0,   512, 768, 1024, 1536, 2048, 0,    0};
  static const uint8_t d[16] = {0, 1, 2, 4, 8, 16, 32, 64, 12, 20};
  uint32_t divide = f[fi_di >> 4], times = d[fi_di & 0x0F];
  return divide && times &&
         (uint64_t)s.reader.clock_khz * 1000 * times / divide <=
             s.reader.max_rate;
}

/* Asks a T=1 card for the speed it offers. */
static card_status_t negotiate_speed(uint8_t fi_di, bool *agreed) {
  const uint8_t request[4] = {0xFF, 0x11, fi_di, (uint8_t)(0xEE ^ fi_di)};
  size_t len;
  card_status_t status =
      exchange(TRANSFER, 0, 0, 0, request, sizeof(request), DATA_BLOCK, &len);
  *agreed = status == CARD_OK && len == sizeof(request) &&
            memcmp(s.in + HEADER, request, len) == 0;
  return status == CARD_IO || status == CARD_MUTE ? CARD_OK : status;
}

/* *understood comes back false when the card has to start anew, slower. */
static card_status_t agree_on_protocol(const card_atr_t *atr, bool faster,
                                       bool *understood) {
  size_t len;
  card_status_t status;
  *understood = true;
  s.protocol = atr->protocol;
  s.ifsc = atr->ifsc > T1_MAX_INF ? T1_MAX_INF : atr->ifsc;

  if (s.reader.features & FEATURE_NEGOTIATES) {
    status = exchange(GET_PARAMETERS, 0, 0, 0, NULL, 0, PARAMETERS, &len);
    if (status == CARD_NO_CARD || status == CARD_CANCELLED)
      return status;
    if (status == CARD_OK && s.in[9] <= 1)
      s.protocol = s.in[9];
  } else {
    uint8_t convention = atr->inverse ? 2 : 0;
    uint8_t speed = atr->fi_di;
    if (faster) {
      status = negotiate_speed(atr->offered, understood);
      if (status != CARD_OK || !*understood)
        return status;
      speed = atr->offered;
    }
    uint8_t t0[5] = {speed, convention, atr->guard, atr->wi, 0};
    uint8_t t1[7] = {speed,      (uint8_t)(0x10 | convention),
                     atr->guard, atr->bwi_cwi,
                     0,          s.ifsc,
                     0};
    // Readers that set themselves up may turn this down.
    status = exchange(SET_PARAMETERS, s.protocol, 0, 0, s.protocol ? t1 : t0,
                      s.protocol ? sizeof(t1) : sizeof(t0), PARAMETERS, &len);
    if (status != CARD_OK && status != CARD_IO)
      return status;
  }
  if ((s.reader.features & LEVEL_MASK) == LEVEL_BYTES && s.protocol == 1) {
    if (atr->crc)
      return CARD_READER_UNSUPPORTED;
    return t1_offer_size(understood);
  }
  return CARD_OK;
}

card_status_t ccid_connect(uint32_t timeout_ms) {
  if (!s.open) {
    uint8_t descriptors[CCID_LINK_MAX_DESCRIPTORS];
    size_t len = 0;
    card_status_t status = ccid_link_open(descriptors, &len, timeout_ms);
    if (status != CARD_OK)
      return status;
    if (!ccid_find_interface(descriptors, len, &s.reader))
      return CARD_NOT_A_READER;
    uint32_t level = s.reader.features & LEVEL_MASK;
    // Room for the longest command, in the block that carries it
    if (!level || s.reader.max_message < HEADER + T1_MAX_BLOCK)
      return CARD_READER_UNSUPPORTED;
    s.open = true;
    s.sequence = 0;
  }

  size_t len;
  card_atr_t atr;
  card_status_t status =
      exchange(SLOT_STATUS, 0, 0, 0, NULL, 0, SLOT_ANSWER, &len);
  if (status == CARD_OK || status == CARD_MUTE)
    status = power_on(&atr);
  if (status != CARD_OK)
    return status;

  bool faster = atr.protocol == 1 && atr.offered && speed_fits(atr.offered) &&
                (s.reader.features & LEVEL_MASK) == LEVEL_BYTES &&
                !(s.reader.features & (FEATURE_NEGOTIATES | FEATURE_AUTO_IFSD));
  bool understood;
  status = agree_on_protocol(&atr, faster, &understood);
  if (status == CARD_OK && !understood && faster) {
    status = power_on(&atr);
    if (status == CARD_OK)
      status = agree_on_protocol(&atr, false, &understood);
  }
  return status;
}

void ccid_disconnect(void) {
  if (s.open) {
    size_t len;
    (void)!exchange(POWER_OFF, 0, 0, 0, NULL, 0, SLOT_ANSWER, &len);
  }
  ccid_link_close();
  secure_memzero(&s, sizeof(s));
}
