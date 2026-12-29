#pragma once
// The keyboard without the hardware: which key is where, and what a set of
// fingers makes of it. The host test runs this same file.
#include <stdbool.h>
#include <stdint.h>
#define KBD_BAR 64          // the status bar's height
#define KBD_MAX_TOUCH 5
typedef struct { const char *main, *shift; uint8_t code; float units; int16_t x, y, w, h; } kbd_key_t;
typedef struct { uint8_t mods, reserved, keys[6]; } kbd_report_t;
typedef struct { int id, x, y; } kbd_point_t;
enum { KBD_MOD = 0xE0, KBD_DEL = 0x4C };
extern kbd_key_t kbd_keys[];
extern int kbd_count;
void kbd_init(void);
// Every few ms: the fingers on the glass now. Queues what the host must get.
void kbd_update(const kbd_point_t *p, int n, uint32_t now_ms);
bool kbd_next(kbd_report_t *r);        // the oldest report not sent yet
void kbd_drop(void);                   // no host: forget them
bool kbd_lit(int key);                 // held, latched or being repeated
void kbd_repeat_mode(bool on);         // the next key is tapped again and again
bool kbd_repeat_armed(void);
void kbd_repeat_start(uint8_t code, uint32_t now_ms);
uint8_t kbd_repeating(void);           // its code, 0 for none
void kbd_repeat_stop(void);
