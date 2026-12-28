#pragma once

#include "hardware/watchdog.h"

#define EPD_WIDTH   400
#define EPD_HEIGHT  300
#define EPD_BUF_LEN ((EPD_WIDTH / 8) * EPD_HEIGHT) // 15,000 bytes per plane

typedef enum {
    EPD_COLOR_WHITE = 0,
    EPD_COLOR_BLACK = 1,
    EPD_COLOR_RED   = 2  // Red on ZJY400300-042CABMFGN-R, Gray on GDEY042T81
} epd_color_t;

#if DISPLAY_MODE_GDEY042T81
#define EPD_ACCENT_COLOR EPD_COLOR_BLACK
#else
#define EPD_ACCENT_COLOR EPD_COLOR_RED
#endif

void epd_init(void);
void epd_clear_buffers(epd_color_t color);
void epd_draw_pixel(int x, int y, epd_color_t color);
void epd_clear_screen_full(void);
void epd_update(void);
void epd_deep_sleep(void);
void epd_power_down_pins(void);
void epd_update_partial(void);
