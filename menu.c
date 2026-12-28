#include "menu.h"
#include "config_store.h"
#include "rtc_ds3231.h"
#include "ssd1683.h"
#include "epd_gfx.h"
#include "serial_cli.h"
#include "songs/song_registry.h"

#include <stdio.h>
#include <string.h>
#include "hardware/structs/watchdog.h"

// Modal pop-up layout (400 x 300 px) — sized for 8 scale=2 rows + buttons + footer
#define MODAL_X          16
#define MODAL_Y          12
#define MODAL_W          368
#define MODAL_H          276
#define MODAL_SHADOW     4
#define MODAL_HDR_H      30
#define MODAL_FTR_H      26
#define MODAL_CENTER_X   (MODAL_X + MODAL_W / 2)

#define MENU_PAD_LEFT    (MODAL_X + 12)
#define MENU_PAD_RIGHT   (MODAL_X + 12)
#define MENU_RIGHT_EDGE  (MODAL_X + MODAL_W - 12)
#define MENU_TITLE_Y     (MODAL_Y + 6)
#define MENU_LIST_Y      (MODAL_Y + MODAL_HDR_H + 8)
#define MENU_ROW_STEP    22

typedef enum {
    MENU_ITEM_CLOCK_DATE = 0,
    MENU_ITEM_CLOCK_TIME,
    MENU_ITEM_ALARM_TIME,
    MENU_ITEM_ALARM_EN,
    MENU_ITEM_LOOPS,
    MENU_ITEM_VOLUME,
    MENU_ITEM_SONG,
    MENU_ITEM_BIRTHDAY,
    MENU_ITEM_SAVE_EXIT,
    MENU_ITEM_CANCEL,
    MENU_ITEM_COUNT
} menu_item_t;

static menu_state_t s_state     = MENU_STATE_CLOSED;
static menu_item_t  s_selected  = MENU_ITEM_CLOCK_DATE;
static uint8_t      s_sub_field = 0; // Date/Bday: 0=Y,1=M,2=D | Clock/Alarm: 0=H,1=M

// Working copies
static bool     s_clock_dirty;
static uint16_t s_clk_year;
static uint8_t  s_clk_mon, s_clk_mday, s_clk_hour, s_clk_min, s_clk_wday;

static bool     s_alarm_enabled;
static uint8_t  s_alarm_hour;
static uint8_t  s_alarm_min;
static uint8_t  s_alarm_loops;
static uint8_t  s_alarm_volume;
static uint8_t  s_alarm_song;
static uint16_t s_bday_year;
static uint8_t  s_bday_month;
static uint8_t  s_bday_day;

static void menu_load_working_copy(void) {
    s_alarm_enabled = g_config.alarm_enabled;
    s_alarm_hour    = g_config.alarm_hour;
    s_alarm_min     = g_config.alarm_min;
    s_alarm_loops   = g_config.alarm_loops;
    s_alarm_volume  = g_config.alarm_volume;
    s_alarm_song    = (g_config.alarm_song < SONG_COUNT) ? g_config.alarm_song : 0;
    s_bday_year     = g_config.bday_year;
    s_bday_month    = g_config.bday_month;
    s_bday_day      = g_config.bday_day;
    s_clock_dirty   = false;

    rtc_datetime_t std_dt = {0};
    if (rtc_read(&std_dt)) {
        s_clk_year = std_dt.year;
        s_clk_mon  = std_dt.mon;
        s_clk_mday = std_dt.mday;
        s_clk_hour = std_dt.hour;
        s_clk_min  = std_dt.min;
        s_clk_wday = std_dt.wday;
    } else {
        s_clk_year = 2026;
        s_clk_mon  = 12;
        s_clk_mday = 27;
        s_clk_hour = 12;
        s_clk_min  = 0;
        s_clk_wday = rtc_day_of_week(s_clk_year, s_clk_mon, s_clk_mday) + 1;
    }
}

static void menu_commit_and_arm(void) {
    if (s_clock_dirty) {
        s_clk_wday = rtc_day_of_week(s_clk_year, s_clk_mon, s_clk_mday) + 1;
        if (!rtc_write(s_clk_year, s_clk_mon, s_clk_mday,
                               s_clk_hour, s_clk_min, 0, s_clk_wday)) {
            serial_printf("[MENU] ERR: Failed to write DS3231 date/time\n");
        } else {
            serial_printf("[MENU] Clock updated to %04u-%02u-%02u %02u:%02u\n",
                          s_clk_year, s_clk_mon, s_clk_mday, s_clk_hour, s_clk_min);
        }
    }

    g_config.alarm_enabled = s_alarm_enabled;
    g_config.alarm_hour    = s_alarm_hour;
    g_config.alarm_min     = s_alarm_min;
    g_config.alarm_loops   = s_alarm_loops;
    g_config.alarm_volume  = s_alarm_volume;
    g_config.alarm_song    = s_alarm_song;
    g_config.bday_year     = s_bday_year;
    g_config.bday_month    = s_bday_month;
    g_config.bday_day      = s_bday_day;

    if (!config_store_save()) {
        serial_printf("[MENU] ERR: Failed to save config to flash\n");
    } else {
        serial_printf("[MENU] Saved config to flash\n");
    }
    serial_flush();

    if (g_config.alarm_enabled) {
        watchdog_hw->scratch[1] = 0u; // Allow alarm to fire again today after saving changes
    }
    if (!rtc_arm_alarm_from_config(NULL, NULL)) {
        serial_printf("[MENU] ERR: Failed to read DS3231 to arm alarm\n");
    }
}

static uint8_t step_alarm_min_15(uint8_t cur, int delta) {
    if (delta > 0) {
        int next = ((int)cur / 15 + 1) * 15;
        return (uint8_t)(next >= 60 ? 0 : next);
    } else {
        if (cur % 15 == 0) {
            return (uint8_t)(cur == 0 ? 45 : cur - 15);
        }
        return (uint8_t)((cur / 15) * 15);
    }
}

static void adjust_date_field(uint16_t *y, uint8_t *m, uint8_t *d,
                              uint8_t sub_field, int delta,
                              int min_y, int max_y) {
    int ny = *y;
    int nm = *m;
    int nd = *d;

    if (sub_field == 0) {
        ny += delta;
        if (ny < min_y) ny = max_y;
        if (ny > max_y) ny = min_y;
    } else if (sub_field == 1) {
        nm += delta;
        if (nm < 1) nm = 12;
        if (nm > 12) nm = 1;
    } else {
        int max_d = rtc_days_in_month(ny, nm);
        nd += delta;
        if (nd < 1) nd = max_d;
        if (nd > max_d) nd = 1;
    }

    int max_d = rtc_days_in_month(ny, nm);
    if (nd > max_d) nd = max_d;

    *y = (uint16_t)ny;
    *m = (uint8_t)nm;
    *d = (uint8_t)nd;
}

static void menu_adjust_value(int delta) {
    switch (s_selected) {
        case MENU_ITEM_CLOCK_DATE:
            s_clock_dirty = true;
            adjust_date_field(&s_clk_year, &s_clk_mon, &s_clk_mday,
                              s_sub_field, delta, 2000, 2099);
            break;

        case MENU_ITEM_CLOCK_TIME:
            s_clock_dirty = true;
            if (s_sub_field == 0) {
                s_clk_hour = (uint8_t)(((int)s_clk_hour + delta + 24) % 24);
            } else {
                s_clk_min = (uint8_t)(((int)s_clk_min + delta + 60) % 60);
            }
            break;

        case MENU_ITEM_ALARM_TIME:
            if (s_sub_field == 0) {
                s_alarm_hour = (uint8_t)((s_alarm_hour + delta + 24) % 24);
            } else {
                s_alarm_min = step_alarm_min_15(s_alarm_min, delta);
            }
            break;

        case MENU_ITEM_ALARM_EN:
            s_alarm_enabled = !s_alarm_enabled;
            break;

        case MENU_ITEM_LOOPS: {
            int v = (int)s_alarm_loops + delta;
            if (v < ALARM_LOOPS_MIN) v = ALARM_LOOPS_MAX;
            if (v > ALARM_LOOPS_MAX) v = ALARM_LOOPS_MIN;
            s_alarm_loops = (uint8_t)v;
            break;
        }

        case MENU_ITEM_VOLUME: {
            int v = (int)s_alarm_volume + (delta * 10);
            if (v < ALARM_VOL_MIN) v = ALARM_VOL_MIN;
            if (v > ALARM_VOL_MAX) v = ALARM_VOL_MAX;
            s_alarm_volume = (uint8_t)v;
            break;
        }

        case MENU_ITEM_SONG: {
            int s = ((int)s_alarm_song + delta + (int)SONG_COUNT) % (int)SONG_COUNT;
            s_alarm_song = (uint8_t)s;
            break;
        }

        case MENU_ITEM_BIRTHDAY:
            adjust_date_field(&s_bday_year, &s_bday_month, &s_bday_day,
                              s_sub_field, delta, 1900, 2100);
            break;

        default:
            break;
    }
}

static void menu_format_row(menu_item_t item, char *label, size_t label_len,
                            char *value, size_t value_len) {
    value[0] = '\0';
    switch (item) {
        case MENU_ITEM_CLOCK_DATE:
            snprintf(label, label_len, "Date");
            if (s_state == MENU_STATE_EDIT && s_selected == item) {
                if (s_sub_field == 0) {
                    snprintf(value, value_len, "[%04u]-%02u-%02u", s_clk_year, s_clk_mon, s_clk_mday);
                } else if (s_sub_field == 1) {
                    snprintf(value, value_len, "%04u-[%02u]-%02u", s_clk_year, s_clk_mon, s_clk_mday);
                } else {
                    snprintf(value, value_len, "%04u-%02u-[%02u]", s_clk_year, s_clk_mon, s_clk_mday);
                }
            } else {
                snprintf(value, value_len, "%04u-%02u-%02u", s_clk_year, s_clk_mon, s_clk_mday);
            }
            break;

        case MENU_ITEM_CLOCK_TIME:
            snprintf(label, label_len, "Clock");
            if (s_state == MENU_STATE_EDIT && s_selected == item) {
                snprintf(value, value_len, s_sub_field == 0 ? "[%02u]:%02u" : "%02u:[%02u]",
                         s_clk_hour, s_clk_min);
            } else {
                snprintf(value, value_len, "%02u:%02u", s_clk_hour, s_clk_min);
            }
            break;

        case MENU_ITEM_ALARM_TIME:
            snprintf(label, label_len, "Alarm Time");
            if (s_state == MENU_STATE_EDIT && s_selected == item) {
                snprintf(value, value_len, s_sub_field == 0 ? "[%02u]:%02u" : "%02u:[%02u]",
                         s_alarm_hour, s_alarm_min);
            } else {
                snprintf(value, value_len, "%02u:%02u", s_alarm_hour, s_alarm_min);
            }
            break;

        case MENU_ITEM_ALARM_EN:
            snprintf(label, label_len, "Alarm");
            snprintf(value, value_len, "%s", s_alarm_enabled ? "ON" : "OFF");
            break;

        case MENU_ITEM_LOOPS:
            snprintf(label, label_len, "Loops");
            snprintf(value, value_len, "%u", s_alarm_loops);
            break;

        case MENU_ITEM_VOLUME:
            snprintf(label, label_len, "Volume");
            snprintf(value, value_len, "%u%%", s_alarm_volume);
            break;

        case MENU_ITEM_SONG:
            snprintf(label, label_len, "Song");
            snprintf(value, value_len, "%s", SONG_LIST[s_alarm_song].name);
            break;

        case MENU_ITEM_BIRTHDAY:
            snprintf(label, label_len, "Bday");
            if (s_state == MENU_STATE_EDIT && s_selected == item) {
                if (s_sub_field == 0) {
                    snprintf(value, value_len, "[%04u]-%02u-%02u", s_bday_year, s_bday_month, s_bday_day);
                } else if (s_sub_field == 1) {
                    snprintf(value, value_len, "%04u-[%02u]-%02u", s_bday_year, s_bday_month, s_bday_day);
                } else {
                    snprintf(value, value_len, "%04u-%02u-[%02u]", s_bday_year, s_bday_month, s_bday_day);
                }
            } else {
                snprintf(value, value_len, "%04u-%02u-%02u", s_bday_year, s_bday_month, s_bday_day);
            }
            break;

        default:
            label[0] = '\0';
            break;
    }
}

static void draw_action_button(int x, int y, const char *label, bool selected) {
    int pad_x   = 6;
    int open_w  = epd_measure_utf8_px("[", 2);
    int label_w = epd_measure_utf8_px(label, 2);
    int close_w = epd_measure_utf8_px("]", 2);
    int total_w = open_w + label_w + close_w;

    if (selected) {
        // 6px dithered ribbon centered behind the button (matches your header aesthetic)
        epd_draw_dither_rect(x + pad_x + 4, y + 9, total_w - 8, 6, EPD_COLOR_BLACK);
    }

    int cur_x = x + pad_x;
    epd_draw_utf8_text(cur_x, y - 1, "[", 2, EPD_COLOR_BLACK);
    cur_x += open_w;

    epd_draw_utf8_text(cur_x, y, label, 2, EPD_COLOR_BLACK);
    cur_x += label_w;

    epd_draw_utf8_text(cur_x, y - 1, "]", 2, EPD_COLOR_BLACK);
}

static void menu_render(bool full_refresh) {
    epd_init();
    epd_clear_buffers(EPD_COLOR_WHITE);

    // 1. Pop-up light-gray dithered drop shadow (right + bottom)
    epd_draw_dither_rect(MODAL_X + MODAL_SHADOW, MODAL_Y + MODAL_SHADOW,
                     MODAL_W, MODAL_H, EPD_COLOR_BLACK);

    // 2. White modal background
    epd_draw_filled_rect(MODAL_X, MODAL_Y, MODAL_W, MODAL_H, EPD_COLOR_WHITE);

    // 3. Dithered header bar with 2px black border around it
    epd_draw_dither_rect(MODAL_X + 2, MODAL_Y + 2,
                     MODAL_W - 4, MODAL_HDR_H - 2, EPD_COLOR_BLACK);
    epd_draw_rect_outline(MODAL_X, MODAL_Y, MODAL_W, MODAL_HDR_H + 2, 2, EPD_COLOR_BLACK);

    const char *title = (s_state == MENU_STATE_EDIT) ? "SETTINGS (EDIT)" : "SETTINGS";
    int title_w = epd_measure_utf8_px(title, 2);
    int title_x = MODAL_CENTER_X - (title_w / 2);

    // Clean white backing pad so "SETTINGS" stays razor-sharp over the dither
    epd_draw_filled_rect(title_x - 10, MENU_TITLE_Y + 8, title_w + 17, 6, EPD_COLOR_WHITE);
    epd_draw_centered_text(MODAL_CENTER_X, MENU_TITLE_Y, title, 2, EPD_COLOR_BLACK);

    // Outer 2px border around the whole modal
    epd_draw_rect_outline(MODAL_X, MODAL_Y, MODAL_W, MODAL_H, 2, EPD_COLOR_BLACK);

    // 4. Standard settings rows (items 0 .. MENU_ITEM_BIRTHDAY)
    char label[32], value[32];
    for (int i = 0; i <= MENU_ITEM_BIRTHDAY; i++) {
        int y = MENU_LIST_Y + i * MENU_ROW_STEP;
        menu_format_row((menu_item_t)i, label, sizeof(label), value, sizeof(value));

        bool is_sel = (i == s_selected);
        const char *cursor = is_sel ? (s_state == MENU_STATE_EDIT ? "*" : ">") : " ";
        epd_color_t row_color = (is_sel && s_state == MENU_STATE_EDIT)
                                ? EPD_ACCENT_COLOR : EPD_COLOR_BLACK;

        char left_buf[40];
        snprintf(left_buf, sizeof(left_buf), "%s %s", cursor, label);
        epd_draw_utf8_text(MENU_PAD_LEFT, y, left_buf, 2, row_color);

        if (value[0] != '\0') {
            int val_w = epd_measure_utf8_px(value, 2);
            epd_draw_utf8_text(MENU_RIGHT_EDGE - val_w, y, value, 2, row_color);
        }
    }

    // 5. Footer divider y-position
    int ftr_y = MODAL_Y + MODAL_H - MODAL_FTR_H;

    // 6. Action row: [ Save ]   [ Cancel ] — centered vertically & horizontally
    const char *save_lbl   = " Save ";
    const char *cancel_lbl = " Cancel ";
    int btn_h     = 24;
    int btn_gap   = 24;
    int brackets_w = epd_measure_utf8_px("[", 2) + epd_measure_utf8_px("]", 2);
    int save_w    = brackets_w + epd_measure_utf8_px(save_lbl, 2) + 12;
    int cancel_w  = brackets_w + epd_measure_utf8_px(cancel_lbl, 2) + 12;
    int total_w   = save_w + btn_gap + cancel_w;
    int start_x   = MODAL_CENTER_X - (total_w / 2);

    int bday_bottom = MENU_LIST_Y + (MENU_ITEM_BIRTHDAY + 1) * MENU_ROW_STEP;
    int btn_y       = bday_bottom + ((ftr_y - bday_bottom - btn_h) / 2);

    draw_action_button(start_x, btn_y, save_lbl,
                       s_selected == MENU_ITEM_SAVE_EXIT);
    draw_action_button(start_x + save_w + btn_gap, btn_y, cancel_lbl,
                       s_selected == MENU_ITEM_CANCEL);

    // 7. Footer divider + centered, evenly spaced hints (Back -> Up -> Down -> Enter)
    epd_draw_filled_rect(MODAL_X + 8, ftr_y, MODAL_W - 16, 1, EPD_COLOR_BLACK);

    const char *hint = (s_state == MENU_STATE_EDIT)
        ? "Back: Done | Up/Dn: Adjust | Enter: Next"
        : "Back: Exit | Up/Dn: Move | Enter: Select/Edit";
    epd_draw_centered_text(MODAL_CENTER_X, ftr_y + 8, hint, 1, EPD_COLOR_BLACK);

    if (full_refresh) {
        epd_update();
    } else {
        epd_update_partial();
    }
    epd_deep_sleep();
}

bool menu_is_open(void) {
    return s_state != MENU_STATE_CLOSED;
}

void menu_open(void) {
    menu_load_working_copy();
    s_selected  = MENU_ITEM_CLOCK_DATE;
    s_sub_field = 0;
    s_state     = MENU_STATE_LIST;
    menu_render(true);
}

void menu_cancel(void) {
    s_sub_field   = 0;
    s_clock_dirty = false;
    s_state       = MENU_STATE_CLOSED;
}

bool menu_handle_event(btn_event_t ev) {
    if (s_state == MENU_STATE_CLOSED || ev == BTN_NONE) {
        return false;
    }

    if (s_state == MENU_STATE_LIST) {
        switch (ev) {
            case BTN_UP:
                s_selected = (menu_item_t)((s_selected + MENU_ITEM_COUNT - 1) % MENU_ITEM_COUNT);
                menu_render(false);
                break;
            case BTN_DOWN:
                s_selected = (menu_item_t)((s_selected + 1) % MENU_ITEM_COUNT);
                menu_render(false);
                break;
            case BTN_ENTER:
                if (s_selected == MENU_ITEM_SAVE_EXIT) {
                    menu_commit_and_arm();
                    s_state = MENU_STATE_CLOSED;
                    return true;
                }
                if (s_selected == MENU_ITEM_CANCEL) {
                    s_state = MENU_STATE_CLOSED;
                    return true;
                }
                s_sub_field = 0;
                s_state = MENU_STATE_EDIT;
                menu_render(false);
                break;
            case BTN_BACK:
                s_state = MENU_STATE_CLOSED;
                return true;
            default:
                break;
        }
    } else if (s_state == MENU_STATE_EDIT) {
        uint8_t max_sub = 0;
        if (s_selected == MENU_ITEM_CLOCK_DATE || s_selected == MENU_ITEM_BIRTHDAY) {
            max_sub = 2; // Year, Month, Day
        } else if (s_selected == MENU_ITEM_CLOCK_TIME || s_selected == MENU_ITEM_ALARM_TIME) {
            max_sub = 1; // Hour, Min
        }

        switch (ev) {
            case BTN_UP:
                menu_adjust_value(+1);
                menu_render(false);
                break;
            case BTN_DOWN:
                menu_adjust_value(-1);
                menu_render(false);
                break;
            case BTN_ENTER:
                if (s_sub_field < max_sub) {
                    s_sub_field++;
                } else {
                    s_sub_field = 0;
                    s_state = MENU_STATE_LIST;
                }
                menu_render(false);
                break;
            case BTN_BACK:
                s_sub_field = 0;
                s_state = MENU_STATE_LIST;
                menu_render(false);
                break;
            default:
                break;
        }
    }

    return false;
}