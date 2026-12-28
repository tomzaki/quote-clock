#pragma once

#include <stdint.h>

typedef enum {
    BTN_NONE = 0,
    BTN_BACK,
    BTN_UP,
    BTN_DOWN,
    BTN_ENTER
} btn_event_t;

void buttons_init(void);
btn_event_t buttons_poll(void);
btn_event_t buttons_wait_event(uint32_t timeout_ms);
