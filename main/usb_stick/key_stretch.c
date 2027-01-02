#include "key_stretch.h"
#include "../utils/secure_mem.h"
#include <string.h>
#if defined(ESP_PLATFORM) && defined(CONFIG_KERN_PBKDF2_HW_SHA)
#include <hal/sha_types.h>
#include <sha/sha_core.h>
#define HAVE_ENGINE 1
#endif

// Rounds without letting go of the SHA engine, and between two ticks. As in
// core/pbkdf2.c: about 7 ms.
#define CHUNK 1024

// The two blocks of a round. 88 bytes: the last result, the start value, the
// salt and the number of the round, little-endian.
typedef union {
  uint8_t bytes[128];
  uint32_t words[32];
} message_t;

#define LAST 0
#define START 32
#define SALT 64
#define ROUND 80
#define END 88

static uint32_t turn(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void compress(uint32_t state[8], const uint8_t block[64]) {
  static const uint32_t k[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
      0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
      0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
      0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
      0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
      0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
      0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
      0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
      0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
      0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
      0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t w[64], v[8];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)block[4 * i] << 24 | (uint32_t)block[4 * i + 1] << 16 |
           (uint32_t)block[4 * i + 2] << 8 | block[4 * i + 3];
  for (int i = 16; i < 64; i++)
    w[i] = w[i - 16] + w[i - 7] +
           (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) +
           (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
  memcpy(v, state, sizeof(v));
  for (int i = 0; i < 64; i++) {
    uint32_t a = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) +
                 ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
    uint32_t b = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) +
                 ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
    memmove(v + 1, v, 7 * sizeof(v[0]));
    v[4] += a;
    v[0] = a + b;
  }
  for (int i = 0; i < 8; i++)
    state[i] += v[i];
}

static void plain_round(message_t *m) {
  uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                       0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  compress(state, m->bytes);
  compress(state, m->bytes + 64);
  for (int i = 0; i < 32; i++)
    m->bytes[LAST + i] = (uint8_t)(state[i / 4] >> (24 - 8 * (i % 4)));
}

static void set_round(message_t *m, uint32_t round) {
  for (int i = 0; i < 4; i++)
    m->bytes[ROUND + i] = (uint8_t)(round >> (8 * i));
}

static void plain_rounds(message_t *m, uint32_t from, uint32_t to) {
  for (; from < to; from++) {
    set_round(m, from);
    plain_round(m);
  }
}

#ifdef HAVE_ENGINE
static void engine_rounds(message_t *m, uint32_t from, uint32_t to) {
  esp_sha_acquire_hardware();
  esp_sha_set_mode(SHA2_256);
  for (; from < to; from++) {
    set_round(m, from);
    esp_sha_block(SHA2_256, m->words, true);
    esp_sha_block(SHA2_256, m->words + 16, false);
    esp_sha_read_digest_state(SHA2_256, m->words);
  }
  esp_sha_release_hardware();
}

// A wrong key would look like a wrong password.
static bool engine_works(const message_t *m) {
  message_t a = *m, b = *m;
  engine_rounds(&a, 0, 3);
  plain_rounds(&b, 0, 3);
  bool same = !memcmp(&a, &b, sizeof(a));
  secure_memzero(&a, sizeof(a));
  secure_memzero(&b, sizeof(b));
  return same;
}
#endif

bool key_stretch(const uint8_t start[32], const uint8_t salt[16],
                 uint32_t rounds, key_stretch_tick_t tick, void *arg,
                 uint8_t key[32]) {
  message_t m = {0};
  memcpy(m.bytes + START, start, 32);
  memcpy(m.bytes + SALT, salt, 16);
  m.bytes[END] = 0x80;
  m.bytes[126] = END * 8 >> 8;
  m.bytes[127] = (uint8_t)(END * 8);

  void (*run)(message_t *, uint32_t, uint32_t) = plain_rounds;
#ifdef HAVE_ENGINE
  if (engine_works(&m))
    run = engine_rounds;
#endif
  bool go_on = true;
  for (uint32_t at = 0; at < rounds && go_on;) {
    uint32_t next = rounds - at > CHUNK ? at + CHUNK : rounds;
    run(&m, at, next);
    at = next;
    if (tick)
      go_on = tick((uint8_t)((uint64_t)at * 100 / rounds), arg);
  }
  memcpy(key, m.bytes + LAST, 32);
  if (!go_on)
    secure_memzero(key, 32);
  secure_memzero(&m, sizeof(m));
  return go_on;
}
