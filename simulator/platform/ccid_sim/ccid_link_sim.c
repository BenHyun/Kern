// A pretend smart card reader on the USB port

#include "ccid_sim.h"
#include "fake_card.h"
#include "smartcard/ccid_link.h"
#include <string.h>
#include <unistd.h>

#define PACKET 64
#define CARD_IFSC 48 // Small, so that long commands come in several blocks

ccid_sim_t ccid_sim;

static struct {
  bool open;
  volatile bool cancelled;
  uint8_t out[600]; // Answers waiting to be fetched
  size_t out_len, out_at;
  // T=1 side of the card
  uint8_t command[300], answer[FAKE_CARD_MAX_RESPONSE];
  size_t command_len, answer_len, answer_at;
  uint8_t card_number, expected, ifsd;
  bool asked_time;
  uint8_t speed;
  int blocks, commands;
  uint8_t last[300];
  size_t last_len;
  // T=0 side
  uint8_t held[FAKE_CARD_MAX_RESPONSE];
  size_t held_len, held_at;
} s;

static const uint8_t atr_t1[] = {0x3B, 0xD5,      0x18, 0xFF, 0x81,
                                 0x91, CARD_IFSC, 0x1F, 0xC3, 0x80,
                                 0x73, 0xC8,      0x21, 0x10, 0x0A};
static const uint8_t atr_t0[] = {0x3B, 0x68, 0x00, 0x00, 0x00, 0x73,
                                 0xC8, 0x40, 0x12, 0x00, 0x90, 0x00};

static void put32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++)
    p[i] = (uint8_t)(v >> (8 * i));
}

card_status_t ccid_link_open(uint8_t d[CCID_LINK_MAX_DESCRIPTORS], size_t *len,
                             uint32_t timeout_ms) {
  if (s.cancelled)
    return CARD_CANCELLED;
  for (uint32_t waited = 0; ccid_sim.absent; waited += 20) {
    if (s.cancelled)
      return CARD_CANCELLED;
    if (waited >= timeout_ms)
      return CARD_NO_READER;
    usleep(20000);
  }
  uint8_t all[9 + 9 + 54 + 7 + 7 + 7] = {9, 2, sizeof(all), 0, 1,
                                         1, 0, 0x80,        50};
  uint8_t *interface = all + 9, *class = interface + 9;
  const uint8_t head[] = {9, 4, 0, 0, 3, ccid_sim.other ? 0x08 : 0x0B, 0, 0, 0};
  memcpy(interface, head, sizeof(head));
  class[0] = 54;
  class[1] = 0x21;
  class[5] = 7;
  put32(class + 6, 3);
  put32(class + 10, 4000);
  put32(class + 23, 344086);
  put32(class + 28, 254);
  put32(class + 40,
        ccid_sim.kind == CCID_SIM_COMMANDS ? 0x000204FA : 0x00010030);
  put32(class + 44, 271);
  const uint8_t ends[] = {7,      5, 0x81, 3, 8, 0,    16, 7,      5, 0x02, 2,
                          PACKET, 0, 0,    7, 5, 0x82, 2,  PACKET, 0, 0};
  memcpy(class + 54, ends, sizeof(ends));
  memcpy(d, all, sizeof(all));
  *len = sizeof(all);
  memset(&s, 0, sizeof(s));
  s.open = true;
  return CARD_OK;
}

static void reply(uint8_t type, uint8_t sequence, uint8_t state, uint8_t error,
                  uint8_t last, const uint8_t *data, size_t len) {
  uint8_t *p = s.out + s.out_len;
  memset(p, 0, 10);
  p[0] = type;
  put32(p + 1, (uint32_t)len);
  p[6] = sequence;
  p[7] = state;
  p[8] = error;
  p[9] = last;
  if (len)
    memcpy(p + 10, data, len);
  s.out_len += 10 + len;
}

static size_t block(uint8_t *out, uint8_t control, const uint8_t *data,
                    size_t len) {
  out[0] = 0;
  out[1] = control;
  out[2] = (uint8_t)len;
  if (len)
    memcpy(out + 3, data, len);
  out[3 + len] = 0;
  for (size_t i = 0; i < 3 + len; i++)
    out[3 + len] ^= out[i];
  return 4 + len;
}

static size_t next_answer(uint8_t *out) {
  size_t left = s.answer_len - s.answer_at;
  size_t chunk = left < s.ifsd ? left : s.ifsd;
  size_t len =
      block(out, (uint8_t)(s.card_number << 6 | (chunk < left ? 32 : 0)),
            s.answer + s.answer_at, chunk);
  s.answer_at += chunk;
  s.card_number ^= 1;
  return len;
}

// What a T=1 card says to a block
static size_t t1_card(const uint8_t *in, size_t len, uint8_t *out) {
  uint8_t check = 0;
  for (size_t i = 0; i < len; i++)
    check ^= in[i];
  if (len < 4 || check || len != 4u + in[2] ||
      in[2] > (in[1] & 0x80 ? 254 : CARD_IFSC))
    return block(out, (uint8_t)(0x81 | s.expected << 4), NULL, 0);
  uint8_t control = in[1];
  if (!(control & 0x80)) {
    if ((control >> 6 & 1) != s.expected)
      return block(out, (uint8_t)(0x82 | s.expected << 4), NULL, 0);
    memcpy(s.command + s.command_len, in + 3, in[2]);
    s.command_len += in[2];
    s.expected ^= 1;
    if (control & 0x20)
      return block(out, (uint8_t)(0x80 | s.expected << 4), NULL, 0);
    s.asked_time = true;
    const uint8_t factor = 3;
    return block(out, 0xC3, &factor, 1);
  }
  if ((control & 0xC0) == 0x80) {
    if ((control >> 4 & 1) != s.card_number || s.answer_at >= s.answer_len) {
      memcpy(out, s.last, s.last_len); // It got lost: again
      return s.last_len;
    }
    return next_answer(out);
  }
  if (control == 0xC1) {
    s.ifsd = in[3];
    return block(out, 0xE1, in + 3, 1);
  }
  if (control == 0xE3 && s.asked_time) {
    s.asked_time = false;
    s.answer_len = fake_card_command(s.command, s.command_len, s.answer);
    s.answer_at = 0;
    s.command_len = 0;
    return next_answer(out);
  }
  return block(out, (uint8_t)(0x82 | s.expected << 4), NULL, 0);
}

// What a T=0 card says to a command
static size_t t0_card(const uint8_t *in, size_t len, uint8_t *out) {
  if (len < 5)
    return 0;
  if (in[0] == 0 && in[1] == 0xC0) {
    size_t left = s.held_len - s.held_at, want = in[4] ? in[4] : 256;
    if (want > left) {
      out[0] = 0x6C;
      out[1] = (uint8_t)left;
      return 2;
    }
    memcpy(out, s.held + s.held_at, want);
    s.held_at += want;
    left -= want;
    out[want] = left ? 0x61 : 0x90;
    out[want + 1] = (uint8_t)left;
    return want + 2;
  }
  uint8_t answer[FAKE_CARD_MAX_RESPONSE];
  size_t got = fake_card_command(in, len, answer);
  if (got == 2) {
    memcpy(out, answer, 2);
    return 2;
  }
  if (len == 5 && in[4] == got - 2) {
    memcpy(out, answer, got);
    return got;
  }
  if (len == 5) {
    out[0] = 0x6C;
    out[1] = (uint8_t)(got - 2);
    return 2;
  }
  memcpy(s.held, answer, got - 2);
  s.held_len = got - 2;
  s.held_at = 0;
  out[0] = 0x61;
  out[1] = (uint8_t)(got - 2);
  return 2;
}

card_status_t ccid_link_send(const uint8_t *in, size_t len) {
  if (!s.open)
    return CARD_IO;
  uint8_t sequence = in[6], answer[300];
  size_t body = in[1] | (size_t)in[2] << 8;
  if (ccid_sim.absent)
    return CARD_NO_READER;
  if (len != 10 + body)
    return CARD_IO;
  if (ccid_sim.empty) {
    reply(in[0] == 0x65 || in[0] == 0x63 ? 0x81 : 0x80, sequence, 0x42, 0xFE, 0,
          NULL, 0);
    return CARD_OK;
  }
  switch (in[0]) {
  case 0x62: {
    fake_card_power_on();
    s.expected = s.card_number = 0;
    s.command_len = 0;
    s.ifsd = 32;
    s.speed = 0x11;
    bool t0 = ccid_sim.kind == CCID_SIM_T0;
    reply(0x80, sequence, 0, 0, 0, t0 ? atr_t0 : atr_t1,
          t0 ? sizeof(atr_t0) : sizeof(atr_t1));
    break;
  }
  case 0x63:
  case 0x65:
    reply(0x81, sequence, 1, 0, 0, NULL, 0);
    break;
  case 0x61:
  case 0x6C: {
    uint8_t protocol = ccid_sim.kind == CCID_SIM_T0 ? 0 : 1;
    if (in[0] == 0x61 &&
        (in[7] != protocol || (protocol && in[10] != s.speed))) {
      reply(0x82, sequence, 0x40, 7, 0, NULL, 0);
      break;
    }
    reply(0x82, sequence, 0, 0, protocol, in + 10, body);
    break;
  }
  case 0x6F: {
    size_t got;
    if (ccid_sim.unplug_after && ++s.commands > ccid_sim.unplug_after) {
      ccid_sim.absent = true;
      return CARD_NO_READER;
    }
    if (ccid_sim.kind == CCID_SIM_COMMANDS) {
      reply(0x80, sequence, 0x80, 1, 0, NULL, 0); // One moment
      got = fake_card_command(in + 10, body, answer);
    } else if (ccid_sim.kind == CCID_SIM_T0) {
      got = t0_card(in + 10, body, answer);
    } else if (body == 4 && in[10] == 0xFF) {
      if (ccid_sim.slow) {
        reply(0x80, sequence, 0x40, 0xFE, 0, NULL, 0);
        break;
      }
      memcpy(answer, in + 10, got = body);
      s.speed = in[12];
    } else {
      got = t1_card(in + 10, body, answer);
      memcpy(s.last, answer, got);
      s.last_len = got;
      if (ccid_sim.damage_every && ++s.blocks % ccid_sim.damage_every == 0)
        answer[got - 1] ^= 0x55;
    }
    reply(0x80, sequence, 0, 0, 0, answer, got);
    break;
  }
  default:
    reply(0x81, sequence, 0x40, 0, 0, NULL, 0);
  }
  return CARD_OK;
}

card_status_t ccid_link_receive(uint8_t *data, size_t size, size_t *len,
                                uint32_t timeout_ms) {
  (void)timeout_ms;
  *len = 0;
  if (s.cancelled)
    return CARD_CANCELLED;
  if (!s.open || s.out_at == s.out_len)
    return CARD_IO;
  // One message at a time, a packet each
  size_t message =
      10 + (s.out[s.out_at + 1] | (size_t)s.out[s.out_at + 2] << 8);
  static size_t given;
  size_t chunk = message - given;
  if (chunk > PACKET)
    chunk = PACKET;
  if (chunk > size)
    return CARD_IO;
  memcpy(data, s.out + s.out_at + given, chunk);
  given += chunk;
  if (given == message) {
    s.out_at += message;
    given = 0;
    if (s.out_at == s.out_len)
      s.out_at = s.out_len = 0;
  }
  *len = chunk;
  return CARD_OK;
}

void ccid_link_close(void) { memset(&s, 0, sizeof(s)); }

void ccid_link_cancel(void) { s.cancelled = true; }
