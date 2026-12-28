#include "epd_gfx.h"

#include <stdio.h>
#include <stdbool.h>
#include <string.h>

void epd_draw_battery_sprite(int x, int y, uint8_t tile_idx) {
    if (tile_idx >= BATTERY_TILE_COUNT) tile_idx = 0;
    for (int row = 0; row < BATTERY_TILE_H; row++) {
        for (int col = 0; col < BATTERY_TILE_W; col++) {
            uint8_t px = BATTERY_TILES[tile_idx][row][col];
            epd_color_t c = (px == 2) ? EPD_COLOR_RED :
                            (px == 1) ? EPD_COLOR_BLACK : EPD_COLOR_WHITE;
            epd_draw_pixel(x + col, y + row, c);
        }
    }
}

static uint32_t utf8_next(const char **str) {
    const uint8_t *s = (const uint8_t *)(*str);
    if (!*s) return 0;

    uint32_t cp;
    if (*s < 0x80) {
        cp = *s;
        *str += 1;
    } else if ((*s & 0xE0) == 0xC0 && s[1]) {
        cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        *str += 2;
    } else if ((*s & 0xF0) == 0xE0 && s[1] && s[2]) {
        cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        *str += 3;
    } else {
        cp = '?';
        *str += 1;
    }
    return cp;
}

static const font_glyph_t *font_find_glyph(uint32_t cp) {
    size_t lo = 0, hi = FONT_CREEP2_GLYPH_COUNT;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (FONT_CREEP2_GLYPHS[mid].codepoint < cp) lo = mid + 1;
        else hi = mid;
    }
    if (lo < FONT_CREEP2_GLYPH_COUNT && FONT_CREEP2_GLYPHS[lo].codepoint == cp) {
        return &FONT_CREEP2_GLYPHS[lo];
    }
    return &FONT_CREEP2_GLYPHS[0]; // Fallback to space
}

static int epd_draw_glyph_scaled(int x, int y_top, uint32_t cp, uint8_t scale, epd_color_t fg) {
    const font_glyph_t *g = font_find_glyph(cp);
    int stride = (g->width + 7) / 8;
    int baseline_y = y_top + FONT_CREEP2_ASCENT * scale;

    for (int row = 0; row < g->height; row++) {
        const uint8_t *row_ptr = &FONT_CREEP2_BITMAPS[g->bitmap_offset + row * stride];
        for (int col = 0; col < g->width; col++) {
            if (row_ptr[col >> 3] & (0x80 >> (col & 7))) {
                int px = x + (g->x_offset + col) * scale;
                int py = baseline_y - (g->ascent - row) * scale;
                for (int sy = 0; sy < scale; sy++) {
                    for (int sx = 0; sx < scale; sx++) {
                        epd_draw_pixel(px + sx, py + sy, fg);
                    }
                }
            }
        }
    }
    return g->x_advance * scale;
}

int epd_measure_utf8_px(const char *s, uint8_t scale) {
    int w = 0;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        w += font_find_glyph(cp)->x_advance * scale;
    }
    return w;
}

void epd_draw_utf8_text(int x, int y, const char *s, uint8_t scale, epd_color_t fg) {
    int cx = x;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        if (cp == '\n') {
            cx = x;
            y += FONT_CREEP2_LINE_HEIGHT * scale;
            continue;
        }
        cx += epd_draw_glyph_scaled(cx, y, cp, scale, fg);
    }
}

// Measures one word starting at text[idx]; returns end index and pixel width.
static size_t measure_word(const char *text, size_t idx, uint8_t scale, int *out_width) {
    size_t word_end = idx;
    int word_w = 0;
    while (text[word_end] && text[word_end] != ' ' && text[word_end] != '\n') {
        const char *tmp = &text[word_end];
        uint32_t cp = utf8_next(&tmp);
        word_w += font_find_glyph(cp)->x_advance * scale;
        word_end = (size_t)(tmp - text);
    }
    *out_width = word_w;
    return word_end;
}

static bool epd_quote_fits(const char *text, int max_w, int max_lines, uint8_t scale) {
    int cx = 0, line = 0;
    size_t idx = 0;
    int sp_w = font_find_glyph(' ')->x_advance * scale;

    while (text[idx]) {
        int word_w = 0;
        size_t word_end = measure_word(text, idx, scale, &word_w);

        if (cx > 0 && cx + word_w > max_w) {
            cx = 0;
            line++;
            if (line >= max_lines) return false;
        }

        cx += word_w;
        idx = word_end;

        if (text[idx] == ' ') {
            if (cx + sp_w <= max_w) cx += sp_w;
            idx++;
        } else if (text[idx] == '\n') {
            cx = 0;
            line++;
            idx++;
            if (line >= max_lines && text[idx] != '\0') return false;
        }
    }
    return true;
}

static const char *drop_first_word(const char *s) {
    while (*s == ' ' || *s == '\n') s++;
    while (*s && *s != ' ' && *s != '\n') s++;
    while (*s == ' ' || *s == '\n') s++;
    return s;
}

static size_t drop_last_word(const char *s, size_t len) {
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\n')) len--;
    while (len > 0 && s[len - 1] != ' ' && s[len - 1] != '\n') len--;
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\n')) len--;
    return len;
}

// Word-wraps and draws the quote with guaranteed visibility of `time_case` (in red)
// and whole-word-only truncation on both sides.
void epd_draw_quote_wrapped(int x, int y, int max_w, int max_lines, uint8_t scale,
                            const char *first, const char *time_case, const char *last) {
    if (!first) first = "";
    if (!time_case) time_case = "";
    if (!last) last = "";

    const char *f_ptr = first;
    size_t l_len = strlen(last);
    bool trim_front = false;
    bool trim_back  = false;

    char full[1024];
    size_t red_start = 0, red_end = 0;

    while (true) {
        char l_buf[512];
        size_t copy_len = l_len < sizeof(l_buf) - 1 ? l_len : sizeof(l_buf) - 1;
        memcpy(l_buf, last, copy_len);
        l_buf[copy_len] = '\0';

        int n = snprintf(full, sizeof(full), "\"%s%s%s%s%s\"",
                         trim_front ? "..." : "",
                         f_ptr,
                         time_case,
                         l_buf,
                         trim_back ? "..." : "");
        if (n < 0) return;

        red_start = 1 + (trim_front ? 3 : 0) + strlen(f_ptr);
        red_end   = red_start + strlen(time_case);

        if (n < (int)sizeof(full) && epd_quote_fits(full, max_w, max_lines, scale)) {
            break;
        }

        size_t f_len = strlen(f_ptr);
        if (f_len == 0 && l_len == 0) {
            break; // Never truncate `time_case` itself
        }

        if (f_len >= l_len && f_len > 0) {
            f_ptr = drop_first_word(f_ptr);
            trim_front = true;
        } else if (l_len > 0) {
            l_len = drop_last_word(last, l_len);
            trim_back = true;
        }
    }

    int cx = x, cy = y, line = 0;
    size_t idx = 0;
    int sp_w = font_find_glyph(' ')->x_advance * scale;

    while (full[idx] && line < max_lines) {
        int word_w = 0;
        size_t word_end = measure_word(full, idx, scale, &word_w);

        if (cx > x && cx + word_w > x + max_w) {
            cx = x;
            cy += FONT_CREEP2_LINE_HEIGHT * scale;
            line++;
            if (line >= max_lines) break;
        }

        while (idx < word_end) {
            epd_color_t color = (idx >= red_start && idx < red_end)
                                ? EPD_COLOR_RED : EPD_COLOR_BLACK;
            const char *tmp = &full[idx];
            uint32_t cp = utf8_next(&tmp);
            cx += epd_draw_glyph_scaled(cx, cy, cp, scale, color);
            idx = (size_t)(tmp - full);
        }

        if (full[idx] == ' ') {
            if (cx + sp_w <= x + max_w) cx += sp_w;
            idx++;
        } else if (full[idx] == '\n') {
            cx = x;
            cy += FONT_CREEP2_LINE_HEIGHT * scale;
            line++;
            idx++;
        }
    }
}

void epd_draw_filled_rect(int x, int y, int w, int h, epd_color_t color) {
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++) {
            epd_draw_pixel(col, row, color);
        }
    }
}

// Draws a 50% checkerboard light-gray dither (looks crisp and stays stable on partial refreshes)
void epd_draw_dither_rect(int x, int y, int w, int h, epd_color_t color) {
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++) {
            if (((row + col) & 1) == 0) {
                epd_draw_pixel(col, row, color);
            }
        }
    }
}

void epd_draw_rect_outline(int x, int y, int w, int h, int thickness, epd_color_t color) {
    epd_draw_filled_rect(x, y, w, thickness, color);                 // top
    epd_draw_filled_rect(x, y + h - thickness, w, thickness, color); // bottom
    epd_draw_filled_rect(x, y, thickness, h, color);                 // left
    epd_draw_filled_rect(x + w - thickness, y, thickness, h, color); // right
}

void epd_draw_centered_text(int cx, int y, const char *text, uint8_t scale, epd_color_t color) {
    int text_w = epd_measure_utf8_px(text, scale);
    epd_draw_utf8_text(cx - (text_w / 2), y, text, scale, color);
}