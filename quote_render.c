#include "quote_render.h"
#include "board_pins.h"
#include "config_store.h"
#include "ssd1683.h"
#include "epd_gfx.h"

#include <stdio.h>
#include <math.h>
#include "pico/rand.h"

// --- Screen layout (400 x 300 px) ---
#define LAYOUT_PAD_TOP          40
#define LAYOUT_PAD_LEFT         30
#define LAYOUT_PAD_RIGHT        30

#define LAYOUT_CONTENT_WIDTH    (EPD_WIDTH - LAYOUT_PAD_LEFT - LAYOUT_PAD_RIGHT)
#define LAYOUT_RIGHT_EDGE       (EPD_WIDTH - LAYOUT_PAD_RIGHT)

#define LAYOUT_HEADER_Y         LAYOUT_PAD_TOP
#define LAYOUT_BIRTHDAY_Y       (LAYOUT_HEADER_Y + FONT_CREEP2_LINE_HEIGHT)
#define LAYOUT_HEADER_BATT_GAP  5
#define LAYOUT_HEADER_GROUP_GAP 10
#define LAYOUT_BATT_Y_OFFSET    (((FONT_CREEP2_LINE_HEIGHT - BATTERY_TILE_H) / 2) + 1)

#define LAYOUT_QUOTE_Y          (LAYOUT_HEADER_Y + 40)
#define LAYOUT_QUOTE_SCALE      2
#define LAYOUT_QUOTE_MAX_LINES  7
#define LAYOUT_TITLE_Y          (LAYOUT_HEADER_Y + 215)
#define LAYOUT_AUTHOR_GAP       4
#define LAYOUT_AUTHOR_Y         (LAYOUT_TITLE_Y + FONT_CREEP2_LINE_HEIGHT + LAYOUT_AUTHOR_GAP)

const Quote *pick_quote_for_minute(uint16_t target_min) {
    size_t lo = 0, hi = QUOTE_COUNT;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (QUOTES[mid].minute_of_day < target_min) lo = mid + 1;
        else hi = mid;
    }
    if (lo < QUOTE_COUNT && QUOTES[lo].minute_of_day == target_min) {
        size_t end = lo;
        while (end < QUOTE_COUNT && QUOTES[end].minute_of_day == target_min) end++;
        return &QUOTES[lo + (get_rand_32() % (end - lo))];
    }
    return &QUOTES[0];
}

static int draw_right_aligned_pair(int right_x, int y,
                                   const char *value, const char *unit,
                                   epd_color_t value_color, epd_color_t unit_color) {
    int val_w  = epd_measure_utf8_px(value, 1);
    int unit_w = epd_measure_utf8_px(unit, 1);
    int start_x = right_x - (val_w + unit_w);

    epd_draw_utf8_text(start_x, y, value, 1, value_color);
    epd_draw_utf8_text(start_x + val_w, y, unit, 1, unit_color);
    return start_x;
}

static const char *s_bday_preview_msg = NULL;

void quote_render_set_bday_preview(const char *msg) {
    s_bday_preview_msg = msg; // pass NULL to disable preview
}

static void render_header(const rtc_datetime_t *dt, float batt_pct, uint8_t batt_tile) {
    char date_str[80];
    snprintf(date_str, sizeof(date_str), "Today is %s, %s %d%s, %d",
             RTC_DAYS[dt->wday], RTC_MONTHS[dt->mon], dt->mday, RTC_ORD_SUFFIX[dt->mday], dt->year);
    epd_draw_utf8_text(LAYOUT_PAD_LEFT, LAYOUT_HEADER_Y, date_str, 1, EPD_COLOR_BLACK);

    if (s_bday_preview_msg && s_bday_preview_msg[0] != '\0') {
        epd_draw_utf8_text(LAYOUT_PAD_LEFT, LAYOUT_BIRTHDAY_Y,
                           s_bday_preview_msg, 1, EPD_ACCENT_COLOR);
    } else if (dt->mon == g_config.bday_month && dt->mday == g_config.bday_day) {
        epd_draw_utf8_text(LAYOUT_PAD_LEFT, LAYOUT_BIRTHDAY_Y,
                           g_config.bday_msg, 1, EPD_ACCENT_COLOR);
    }

    int cursor_x = LAYOUT_RIGHT_EDGE;

    long pct_int = lroundf(batt_pct * 100.0f);
    char batt_num[16];
    snprintf(batt_num, sizeof(batt_num), "%ld", pct_int);
    epd_color_t batt_color = (pct_int <= 20) ? EPD_ACCENT_COLOR : EPD_COLOR_BLACK;
    cursor_x = draw_right_aligned_pair(cursor_x, LAYOUT_HEADER_Y,
                                       batt_num, "%",
                                       batt_color, EPD_COLOR_BLACK);

    cursor_x -= (LAYOUT_HEADER_BATT_GAP + BATTERY_TILE_W);
    epd_draw_battery_sprite(cursor_x, LAYOUT_HEADER_Y + LAYOUT_BATT_Y_OFFSET, batt_tile);

    char temp_num[16];
    snprintf(temp_num, sizeof(temp_num), "%ld", lroundf(dt->temp_f));
    cursor_x -= LAYOUT_HEADER_GROUP_GAP;
    draw_right_aligned_pair(cursor_x, LAYOUT_HEADER_Y,
                            temp_num, "\xC2\xB0" "F",
                            EPD_ACCENT_COLOR, EPD_COLOR_BLACK);
}

static void render_footer(const Quote *q) {
    epd_draw_utf8_text(LAYOUT_PAD_LEFT, LAYOUT_TITLE_Y,  q->title,  1, EPD_COLOR_BLACK);
    epd_draw_utf8_text(LAYOUT_PAD_LEFT, LAYOUT_AUTHOR_Y, q->author, 1, EPD_COLOR_BLACK);

    unsigned int hour_12 = g_config.alarm_hour % 12;
    if (hour_12 == 0) {
        hour_12 = 12;
    }
    const char *ampm = (g_config.alarm_hour >= 12) ? "PM" : "AM";

    char alarm_str[28];
    epd_color_t alarm_color;
    if (g_config.alarm_enabled) {
        snprintf(alarm_str, sizeof(alarm_str), "Alarm ON · %u:%02u %s", hour_12, g_config.alarm_min, ampm);
        alarm_color = EPD_ACCENT_COLOR;
    } else {
        snprintf(alarm_str, sizeof(alarm_str), "Alarm OFF · %u:%02u %s", hour_12, g_config.alarm_min, ampm);
        alarm_color = EPD_COLOR_BLACK;
    }

    int alarm_w = epd_measure_utf8_px(alarm_str, 1);
    epd_draw_utf8_text(LAYOUT_RIGHT_EDGE - alarm_w, LAYOUT_AUTHOR_Y,
                       alarm_str, 1, alarm_color);
}

void render_quote(const rtc_datetime_t *dt, float batt_pct, uint8_t batt_tile, const Quote *q) {
    epd_clear_buffers(EPD_COLOR_WHITE);
    render_header(dt, batt_pct, batt_tile);
    epd_draw_quote_wrapped(LAYOUT_PAD_LEFT, LAYOUT_QUOTE_Y,
                           LAYOUT_CONTENT_WIDTH,
                           LAYOUT_QUOTE_MAX_LINES, LAYOUT_QUOTE_SCALE,
                           q->first, q->time_case, q->last);
    render_footer(q);
}
