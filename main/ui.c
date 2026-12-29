#include "ui.h"
#include "kbd.h"
#include "lvgl.h"
#include <stdio.h>
#include <string.h>
LV_FONT_DECLARE(font_kr_20);
LV_FONT_DECLARE(font_kr_26);

#define BG lv_color_hex(0x101418)
#define KEY lv_color_hex(0x2A323B)
#define SIDE lv_color_hex(0x1D242B)
#define LIT lv_color_hex(0x1F7AE0)
#define TXT lv_color_hex(0xF2F5F7)
#define DIM lv_color_hex(0x9AA7B3)
#define BTN_W 150
#define BTN_H 48

static lv_obj_t *keys[100], *status, *btn[3], *btn_text[3];
static bool shown[100];
static const int btn_x[3] = {1024 - 3 * (BTN_W + 8), 1024 - 2 * (BTN_W + 8), 1024 - (BTN_W + 8)};

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t c) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, 8, 0);
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *f, lv_color_t c) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_text(l, s);
    return l;
}

static lv_color_t key_color(int i) { return strlen(kbd_keys[i].main) == 1 || kbd_keys[i].code == 0x2C ? KEY : SIDE; }

void ui_build(void) {
    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    status = text(scr, "", &font_kr_20, TXT);
    lv_obj_set_pos(status, 14, 20);
    for (int i = 0; i < 3; i++) {
        btn[i] = box(scr, btn_x[i], 8, BTN_W, BTN_H, SIDE);
        btn_text[i] = text(btn[i], "", &font_kr_20, TXT);
    }
    for (int i = 0; i < kbd_count; i++) {
        const kbd_key_t *k = &kbd_keys[i];
        keys[i] = box(scr, k->x + 3, k->y + 3, k->w - 6, k->h - 6, key_color(i));
        lv_obj_t *l = text(keys[i], k->main, strlen(k->main) <= 1 || (k->main[0] & 0x80) ? &font_kr_26 : &font_kr_20, TXT);
        if (k->shift) {
            lv_obj_align(l, LV_ALIGN_CENTER, 0, 14);
            lv_obj_align(text(keys[i], k->shift, &font_kr_20, DIM), LV_ALIGN_CENTER, 0, -18);
        } else lv_obj_center(l);
    }
}

static void set_text(lv_obj_t *l, const char *s) {
    if (!strcmp(lv_label_get_text(l), s)) return;
    lv_label_set_text(l, s);
}

void ui_refresh(ui_state_t st, bool caps) {
    for (int i = 0; i < kbd_count; i++) {
        bool lit = kbd_lit(i) || (caps && kbd_keys[i].code == 0x39);
        if (lit == shown[i]) continue;
        shown[i] = lit;
        lv_obj_set_style_bg_color(keys[i], lit ? LIT : key_color(i), 0);
    }
    char s[96];
    const char *name = "";
    for (int i = 0; i < kbd_count; i++) if (kbd_keys[i].code == kbd_repeating()) name = kbd_keys[i].main;
    if (kbd_repeating()) snprintf(s, sizeof(s), "%s 연타 중. 아무 키나 누르면 멈춤", name);
    else if (kbd_repeat_armed()) snprintf(s, sizeof(s), "연타할 키를 누르세요 (예: F7)");
    else if (st == ST_READY) snprintf(s, sizeof(s), "● 연결됨");
    else if (st == ST_WRONG_PORT) snprintf(s, sizeof(s), "옆의 다른 USB-C 포트에 꽂아 주세요");
    else snprintf(s, sizeof(s), "○ 컴퓨터 연결 대기 중");
    set_text(status, s);
    const char *t[3] = {"Del 연타", "다른 키 연타", st == ST_WAIT_FS ? "포트 되돌리기" : "이 포트 사용"};
    bool on[3] = {kbd_repeating() == KBD_DEL, kbd_repeat_armed(), false};
    for (int i = 0; i < 3; i++) {
        set_text(btn_text[i], t[i]);
        lv_obj_center(btn_text[i]);
        lv_obj_set_style_bg_color(btn[i], on[i] ? LIT : SIDE, 0);
    }
    // Only where it helps: plugged in at the flashing port, or already moved there.
    bool port = st == ST_WRONG_PORT || st == ST_WAIT_FS;
    if (lv_obj_has_flag(btn[2], LV_OBJ_FLAG_HIDDEN) == port) {
        if (port) lv_obj_remove_flag(btn[2], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(btn[2], LV_OBJ_FLAG_HIDDEN);
    }
}

ui_action_t ui_bar_touch(int x, int y, ui_state_t st, uint32_t now) {
    if (y >= KBD_BAR) return UI_NONE;
    if (x >= btn_x[0] && x < btn_x[1]) {
        bool was = kbd_repeating() == KBD_DEL;
        kbd_repeat_mode(false);
        if (!was) kbd_repeat_start(KBD_DEL, now);
    } else if (x >= btn_x[1] && x < btn_x[2]) {
        bool on = !kbd_repeat_armed();
        kbd_repeat_stop();
        kbd_repeat_mode(on);
    } else if (x >= btn_x[2] && (st == ST_WRONG_PORT || st == ST_WAIT_FS)) return UI_SWITCH_PORT;
    return UI_NONE;
}
