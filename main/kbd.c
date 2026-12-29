#include "kbd.h"
#include <string.h>

#define UP_MS 40            // a finger is gone when not reported for this long
#define TAP_MS 40           // repeated key: down this long, and up as long
#define REPEAT_MAX_MS 60000 // it stops by itself
#define QUEUE 64

kbd_key_t kbd_keys[] = {
    {"Esc", 0, 0x29, 1}, {"F1", 0, 0x3A, 1}, {"F2", 0, 0x3B, 1}, {"F3", 0, 0x3C, 1}, {"F4", 0, 0x3D, 1},
    {"F5", 0, 0x3E, 1}, {"F6", 0, 0x3F, 1}, {"F7", 0, 0x40, 1}, {"F8", 0, 0x41, 1}, {"F9", 0, 0x42, 1},
    {"F10", 0, 0x43, 1}, {"F11", 0, 0x44, 1}, {"F12", 0, 0x45, 1}, {"Ins", 0, 0x49, 1}, {"Del", 0, KBD_DEL, 1},

    {"`", "~", 0x35, 1}, {"1", "!", 0x1E, 1}, {"2", "@", 0x1F, 1}, {"3", "#", 0x20, 1}, {"4", "$", 0x21, 1},
    {"5", "%", 0x22, 1}, {"6", "^", 0x23, 1}, {"7", "&", 0x24, 1}, {"8", "*", 0x25, 1}, {"9", "(", 0x26, 1},
    {"0", ")", 0x27, 1}, {"-", "_", 0x2D, 1}, {"=", "+", 0x2E, 1}, {"Backspace", 0, 0x2A, 2},

    {"Tab", 0, 0x2B, 1.5}, {"Q", 0, 0x14, 1}, {"W", 0, 0x1A, 1}, {"E", 0, 0x08, 1}, {"R", 0, 0x15, 1},
    {"T", 0, 0x17, 1}, {"Y", 0, 0x1C, 1}, {"U", 0, 0x18, 1}, {"I", 0, 0x0C, 1}, {"O", 0, 0x12, 1},
    {"P", 0, 0x13, 1}, {"[", "{", 0x2F, 1}, {"]", "}", 0x30, 1}, {"\\", "|", 0x31, 1.5},

    {"Caps", 0, 0x39, 1.75}, {"A", 0, 0x04, 1}, {"S", 0, 0x16, 1}, {"D", 0, 0x07, 1}, {"F", 0, 0x09, 1},
    {"G", 0, 0x0A, 1}, {"H", 0, 0x0B, 1}, {"J", 0, 0x0D, 1}, {"K", 0, 0x0E, 1}, {"L", 0, 0x0F, 1},
    {";", ":", 0x33, 1}, {"'", "\"", 0x34, 1}, {"Enter", 0, 0x28, 2.25},

    {"Shift", 0, 0xE1, 2}, {"Z", 0, 0x1D, 1}, {"X", 0, 0x1B, 1}, {"C", 0, 0x06, 1}, {"V", 0, 0x19, 1},
    {"B", 0, 0x05, 1}, {"N", 0, 0x11, 1}, {"M", 0, 0x10, 1}, {",", "<", 0x36, 1}, {".", ">", 0x37, 1},
    {"/", "?", 0x38, 1}, {"Shift", 0, 0xE5, 1}, {"↑", 0, 0x52, 1}, {"PrtSc", 0, 0x46, 1},

    {"Ctrl", 0, 0xE0, 1.25}, {"Win", 0, 0xE3, 1.25}, {"Alt", 0, 0xE2, 1.25}, {"Space", 0, 0x2C, 4.25},
    {"Home", 0, 0x4A, 1}, {"End", 0, 0x4D, 1}, {"PgUp", 0, 0x4B, 1}, {"PgDn", 0, 0x4E, 1},
    {"←", 0, 0x50, 1}, {"↓", 0, 0x51, 1}, {"→", 0, 0x4F, 1},
};
int kbd_count = sizeof(kbd_keys) / sizeof(kbd_keys[0]);

static struct { bool on; int id, key; uint32_t seen; } touch[KBD_MAX_TOUCH];
static uint8_t latched;         // tapped modifiers: they wait for the next key
static uint8_t held, used;      // modifiers under a finger; those a key was pressed with
static bool armed, tap_down;
static uint8_t rep_code, rep_mods;
static uint32_t rep_since, rep_edge;
static kbd_report_t queue[QUEUE], last;
static int q_head, q_len;

static bool is_mod(uint8_t code) { return code >= KBD_MOD; }

static void push(const kbd_report_t *r) {
    if (!memcmp(r, &last, sizeof(last)) || q_len == QUEUE) return;   // full: `last` differs still, so it comes later
    last = *r;
    queue[(q_head + q_len++) % QUEUE] = *r;
}

bool kbd_next(kbd_report_t *r) {
    if (!q_len) return false;
    *r = queue[q_head];
    q_head = (q_head + 1) % QUEUE;
    q_len--;
    return true;
}

void kbd_drop(void) { q_len = 0; memset(&last, 0, sizeof(last)); }

static void report(void) {
    kbd_report_t r = {.mods = held | latched};
    int n = 0;
    if (rep_code) {
        r.mods = rep_mods;
        if (tap_down) r.keys[0] = rep_code;
    } else {
        for (int i = 0; i < KBD_MAX_TOUCH; i++)
            if (touch[i].on && touch[i].key >= 0 && !is_mod(kbd_keys[touch[i].key].code))
                r.keys[n++] = kbd_keys[touch[i].key].code;
    }
    push(&r);
}

static void press(int key, uint32_t now) {
    if (rep_code) { kbd_repeat_stop(); return; }    // any key ends it, and does nothing else
    uint8_t code = kbd_keys[key].code;
    if (is_mod(code)) {
        uint8_t bit = 1 << (code - KBD_MOD);
        held |= bit;
        used &= ~bit;
        if (latched & bit) { latched &= ~bit; used |= bit; }   // a second tap takes it back
        return;
    }
    used |= held;
    if (armed) {
        rep_mods = held | latched;
        latched = 0;
        kbd_repeat_start(code, now);
    }
}

static void release(int key) {
    uint8_t code = kbd_keys[key].code;
    if (is_mod(code)) {
        uint8_t bit = 1 << (code - KBD_MOD);
        if ((held & bit) && !(used & bit)) latched |= bit;
        held &= ~bit;
    } else latched = 0;
}

static int hit(int x, int y) {
    for (int i = 0; i < kbd_count; i++) {
        const kbd_key_t *k = &kbd_keys[i];
        if (x >= k->x && x < k->x + k->w && y >= k->y && y < k->y + k->h) return i;
    }
    return -1;
}

void kbd_init(void) {
    const float unit = 1024 / 15.f;
    const int row_h = (600 - KBD_BAR) / 6;
    float u = 0;
    int row = 0;
    for (int i = 0; i < kbd_count; i++) {
        kbd_key_t *k = &kbd_keys[i];
        k->x = u * unit + .5f;
        k->w = (int)((u + k->units) * unit + .5f) - k->x;
        k->y = KBD_BAR + row * row_h;
        k->h = row_h;
        u += k->units;
        if (u > 14.99f) { u = 0; row++; }
    }
}

void kbd_update(const kbd_point_t *p, int n, uint32_t now) {
    for (int i = 0; i < n; i++) {
        int slot = -1, empty = -1;
        for (int t = 0; t < KBD_MAX_TOUCH; t++) {
            if (touch[t].on && touch[t].id == p[i].id) slot = t;
            if (!touch[t].on && empty < 0) empty = t;
        }
        if (slot >= 0) { touch[slot].seen = now; continue; }   // it keeps the key it came down on
        if (empty < 0) continue;
        touch[empty].on = true;
        touch[empty].id = p[i].id;
        touch[empty].seen = now;
        touch[empty].key = hit(p[i].x, p[i].y);
        if (touch[empty].key < 0) continue;
        if (rep_code) { press(touch[empty].key, now); touch[empty].key = -1; }
        else press(touch[empty].key, now);
        report();
    }
    for (int t = 0; t < KBD_MAX_TOUCH; t++)
        if (touch[t].on && now - touch[t].seen >= UP_MS) {
            touch[t].on = false;
            if (touch[t].key >= 0) release(touch[t].key);
            report();
        }
    if (rep_code) {
        if (now - rep_since >= REPEAT_MAX_MS) kbd_repeat_stop();
        else if (now - rep_edge >= TAP_MS && !q_len) {   // no faster than the host takes them
            tap_down = !tap_down;
            rep_edge = now;
        }
    }
    report();   // what changed, or what a full queue turned away before
}

bool kbd_lit(int key) {
    uint8_t code = kbd_keys[key].code;
    if (is_mod(code)) return ((held | latched | (rep_code ? rep_mods : 0)) >> (code - KBD_MOD)) & 1;
    if (rep_code) return code == rep_code;
    for (int t = 0; t < KBD_MAX_TOUCH; t++)
        if (touch[t].on && touch[t].key == key) return true;
    return false;
}

void kbd_repeat_mode(bool on) { armed = on; if (!on) kbd_repeat_stop(); }
bool kbd_repeat_armed(void) { return armed; }
uint8_t kbd_repeating(void) { return rep_code; }

void kbd_repeat_start(uint8_t code, uint32_t now) {
    if (!armed) rep_mods = 0;
    armed = false;
    rep_code = code;
    rep_since = rep_edge = now;
    tap_down = true;
    report();
}

void kbd_repeat_stop(void) {
    if (!rep_code) return;
    rep_code = rep_mods = 0;
    tap_down = false;
    for (int t = 0; t < KBD_MAX_TOUCH; t++)     // the finger that began it isn't a key press now
        if (touch[t].on && touch[t].key >= 0 && !is_mod(kbd_keys[touch[t].key].code)) touch[t].key = -1;
    report();
}
