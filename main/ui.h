#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { ST_WAIT, ST_READY, ST_WRONG_PORT, ST_WAIT_FS } ui_state_t;
typedef enum { UI_NONE, UI_SWITCH_PORT } ui_action_t;
void ui_build(void);
void ui_refresh(ui_state_t st, bool caps);
// A new finger on the bar: true if it hit a button.
ui_action_t ui_bar_touch(int x, int y, ui_state_t st, uint32_t now_ms);
