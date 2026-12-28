#include "buttons.h"
#include "board_pins.h"
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"

#define BTN_DEBOUNCE_MS 40

static const uint BTN_PINS[4] = {
    PIN_BTN_BACK,
    PIN_BTN_UP,
    PIN_BTN_DOWN,
    PIN_BTN_ENTER
};

static const btn_event_t BTN_EVENTS[4] = {
    BTN_BACK,
    BTN_UP,
    BTN_DOWN,
    BTN_ENTER
};

static const char *BTN_NAMES[4] = {
    "BACK",
    "UP",
    "DOWN",
    "ENTER"
};

static uint32_t last_change_ms[4] = { 0, 0, 0, 0 };
static bool     last_released[4]  = { true, true, true, true };

void buttons_init(void) {
    for (int i = 0; i < 4; i++) {
        gpio_init(BTN_PINS[i]);
        gpio_set_dir(BTN_PINS[i], GPIO_IN);
        gpio_pull_up(BTN_PINS[i]);
    }
    printf("[BTN] Initialized: BACK=GP%d, UP=GP%d, DOWN=GP%d, ENTER=GP%d\r\n",
           PIN_BTN_BACK, PIN_BTN_UP, PIN_BTN_DOWN, PIN_BTN_ENTER);
}

btn_event_t buttons_poll(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());

    for (int i = 0; i < 4; i++) {
        bool pressed = !gpio_get(BTN_PINS[i]); // Active low
        if (pressed && last_released[i] && (now - last_change_ms[i] >= BTN_DEBOUNCE_MS)) {
            last_change_ms[i] = now;
            last_released[i]  = false;
            printf("[BTN] %s (GP%d) PRESSED  @ %lu ms\r\n",
                   BTN_NAMES[i], BTN_PINS[i], (unsigned long)now);
            return BTN_EVENTS[i];
        } else if (!pressed && !last_released[i] && (now - last_change_ms[i] >= BTN_DEBOUNCE_MS)) {
            last_change_ms[i] = now;
            last_released[i]  = true;
            printf("[BTN] %s (GP%d) RELEASED @ %lu ms\r\n",
                   BTN_NAMES[i], BTN_PINS[i], (unsigned long)now);
        }
    }
    return BTN_NONE;
}

btn_event_t buttons_wait_event(uint32_t timeout_ms) {
    uint32_t start = to_ms_since_boot(get_absolute_time());
    while (true) {
        watchdog_update();
        btn_event_t ev = buttons_poll();
        if (ev != BTN_NONE) {
            return ev;
        }
        if (timeout_ms > 0 && (to_ms_since_boot(get_absolute_time()) - start >= timeout_ms)) {
            return BTN_NONE;
        }
        sleep_ms(5);
    }
}