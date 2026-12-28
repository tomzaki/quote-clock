#pragma once

#include <stdint.h>
#include "ssd1683.h"
#include "generated_headers/battery_sprite.h"
#include "generated_headers/font_creep2.h"

void epd_draw_battery_sprite(int x, int y, uint8_t tile_idx);
int  epd_measure_utf8_px(const char *s, uint8_t scale);
void epd_draw_utf8_text(int x, int y, const char *s, uint8_t scale, epd_color_t fg);
void epd_draw_quote_wrapped(int x, int y, int max_w, int max_lines, uint8_t scale,
                            const char *first, const char *time_case, const char *last);

void epd_draw_filled_rect(int x, int y, int w, int h, epd_color_t color);
void epd_draw_dither_rect(int x, int y, int w, int h, epd_color_t color);
void epd_draw_rect_outline(int x, int y, int w, int h, int thickness, epd_color_t color);
void epd_draw_centered_text(int cx, int y, const char *text, uint8_t scale, epd_color_t color);