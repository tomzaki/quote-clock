#include "serial_cli.h"
#include "board_pins.h"
#include "config_store.h"
#include "rtc_ds3231.h"
#include "ssd1683.h"
#include "alarm_audio.h"
#include "quote_render.h"
#include "songs/song_registry.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <tusb.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/structs/watchdog.h"

#define SERIAL_TX_TIMEOUT_MS 40

typedef struct {
    const char *prefix;
    bool (*handler)(const char *line);
    bool triggers_refresh;
} serial_cmd_t;

static const Quote *s_current_quote = NULL;
static const serial_cli_ctx_t *s_ctx = NULL;

// --- Non-blocking TinyUSB CDC helpers ---
bool serial_is_usb_host_active(void) {
    return tud_mounted() && !tud_suspended();
}

static inline bool serial_is_ready(void) {
    return serial_is_usb_host_active() && tud_cdc_connected();
}

static bool serial_write_bytes(const char *data, size_t len) {
    if (!serial_is_ready() || len == 0) return false;
    absolute_time_t deadline = make_timeout_time_ms(SERIAL_TX_TIMEOUT_MS);
    size_t sent = 0;

    while (sent < len) {
        if (!serial_is_ready()) return false;
        uint32_t avail = tud_cdc_write_available();
        if (avail > 0) {
            size_t chunk = len - sent;
            if (chunk > avail) chunk = avail;
            sent += tud_cdc_write(data + sent, (uint32_t)chunk);
        }
        tud_task();
        if (sent < len && time_reached(deadline)) {
            return false;
        }
    }
    return true;
}

void serial_flush(void) {
    if (!serial_is_ready()) return;
    tud_cdc_write_flush();
    tud_task();
}

static void serial_putchar(char c) {
    serial_write_bytes(&c, 1);
}

void serial_printf(const char *fmt, ...) {
    if (!serial_is_ready()) return;
    char buf[256];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (n <= 0) return;
    size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
    serial_write_bytes(buf, len);
}

static void serial_write_escaped(const char *s) {
    if (!s || !serial_is_ready()) return;
    for (; *s; s++) {
        if (*s == '\n') {
            if (!serial_write_bytes("\\n", 2)) return;
        } else if (*s == '\r') {
            continue;
        } else if (*s == '\\') {
            if (!serial_write_bytes("\\\\", 2)) return;
        } else {
            if (!serial_write_bytes(s, 1)) return;
        }
    }
}

static int serial_read_char_nonblocking(void) {
    if (!serial_is_ready()) return PICO_ERROR_TIMEOUT;
    tud_task();
    if (!tud_cdc_available()) return PICO_ERROR_TIMEOUT;
    int32_t ch = tud_cdc_read_char();
    return (ch >= 0) ? (int)ch : PICO_ERROR_TIMEOUT;
}

void serial_send_quote(const Quote *q) {
    if (!serial_is_ready()) return;
    if (!q) {
        serial_printf("Q:||||\n");
        serial_flush();
        return;
    }
    serial_write_bytes("Q:", 2);
    serial_write_escaped(q->first     ? q->first     : "");
    serial_putchar('|');
    serial_write_escaped(q->time_case ? q->time_case : "");
    serial_putchar('|');
    serial_write_escaped(q->last      ? q->last      : "");
    serial_putchar('|');
    serial_write_escaped(q->title     ? q->title     : "");
    serial_putchar('|');
    serial_write_escaped(q->author    ? q->author    : "");
    serial_putchar('\n');
    serial_flush();
}

// --- Command Handlers ---
static bool cmd_rtc_sync(const char *line) {
    int year, mon, mday, hour, min, sec, wday;
    if (sscanf(line, "T%d-%d-%d %d:%d:%d %d",
               &year, &mon, &mday, &hour, &min, &sec, &wday) != 7) {
        serial_printf("ERR: Expected TYYYY-MM-DD HH:MM:SS W (got '%s')\n", line);
        return false;
    }
    if (year < 2000 || year > 2099 || mon < 1 || mon > 12 || mday < 1 || mday > 31 ||
        hour < 0 || hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 59 ||
        wday < 1 || wday > 7) {
        serial_printf("ERR: Date/time field out of range\n");
        return false;
    }
    if (rtc_write(year, mon, mday, hour, min, sec, wday)) {
        serial_printf("OK: %04d-%02d-%02d %02d:%02d:%02d (%s)\n",
                      year, mon, mday, hour, min, sec, RTC_DAYS[wday - 1]);
        return true;
    }
    serial_printf("ERR: I2C write to DS3231 failed\n");
    return false;
}

static bool cmd_alarm_get(const char *line) {
    (void)line;
    rtc_datetime_t std_dt = {0}, local_dt = {0};
    if (!g_config.alarm_enabled) {
        serial_printf("OK: Alarm OFF (stored %02u:%02u local)\n", g_config.alarm_hour, g_config.alarm_min);
    } else if (rtc_read(&std_dt)) {
        rtc_apply_us_dst(&std_dt, &local_dt);
        uint8_t rtc_h = rtc_next_alarm_hour(&local_dt, g_config.alarm_hour, g_config.alarm_min);
        serial_printf("OK: Alarm ON at %02u:%02u local (next DS3231 %02u:%02u ST)\n",
                      g_config.alarm_hour, g_config.alarm_min, rtc_h, g_config.alarm_min);
    } else {
        serial_printf("OK: Alarm ON at %02u:%02u local (RTC read failed)\n",
                      g_config.alarm_hour, g_config.alarm_min);
    }
    return true;
}

static bool cmd_alarm_off(const char *line) {
    (void)line;
    g_config.alarm_enabled = false;
    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }
    rtc_clear_alarm();
    app_redraw_now();
    serial_printf("OK: Alarm disabled (stored %02u:%02u kept)\n",
                  g_config.alarm_hour, g_config.alarm_min);
    return true;
}

static bool cmd_alarm_on(const char *line) {
    (void)line;    
    rtc_datetime_t std_dt = {0}, local_dt = {0};
    if (!rtc_read(&std_dt)) {
        serial_printf("ERR: Alarm Not Enabled (RTC Read Failed)\n");
        return false;
    }
    g_config.alarm_enabled = true;
    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }

    watchdog_hw->scratch[1] = 0u;

    uint8_t rtc_h = 0;
    if (!rtc_arm_alarm_from_config(NULL, &rtc_h)) {
        serial_printf("ERR: Alarm saved ON, RTC read failed to arm Alarm 1\n");
        return false;
    }
    
    app_redraw_now();
    serial_printf("OK: Alarm ON at %02u:%02u local (next DS3231 %02u:%02u ST)\n",
                g_config.alarm_hour, g_config.alarm_min, rtc_h, g_config.alarm_min);
    return true;
}

static bool cmd_alarm_set(const char *line) {
    int hour = 0, min = 0;
    char trail = '\0';
    if (sscanf(line, "A%d:%d%c", &hour, &min, &trail) != 2 ||
        hour < 0 || hour > 23 || min < 0 || min > 59) {
        serial_printf("ERR: Expected AHH:MM, AON, AOFF, or A? (got '%s')\n", line);
        return false;
    }
    g_config.alarm_hour = (uint8_t)hour;
    g_config.alarm_min  = (uint8_t)min;
    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }

    if (!g_config.alarm_enabled) {
        rtc_arm_alarm_from_config(NULL, NULL);
        serial_printf("OK: Alarm time updated to %02u:%02u local (alarm remains OFF)\n",
                    g_config.alarm_hour, g_config.alarm_min);
        return true;
    }
    watchdog_hw->scratch[1] = 0u;
    uint8_t rtc_h = 0;
    if (!rtc_arm_alarm_from_config(NULL, &rtc_h)) {
        serial_printf("OK: Alarm saved (%02u:%02u), ERR: RTC read failed to arm Alarm 1\n",
                    g_config.alarm_hour, g_config.alarm_min);
        return false;
    }
    
    app_redraw_now();
    serial_printf("OK: Alarm set to %02u:%02u local (next DS3231 %02u:%02u ST)\n",
                g_config.alarm_hour, g_config.alarm_min, rtc_h, g_config.alarm_min);
    return true;
}

static bool cmd_loops_get(const char *line) {
    (void)line;
    serial_printf("OK: Loops %u\n", g_config.alarm_loops);
    return true;
}

static bool cmd_loops_set(const char *line) {
    int loops = 0;
    char trail = '\0';
    if (sscanf(line + 2, "%d%c", &loops, &trail) != 1 ||
        loops < ALARM_LOOPS_MIN || loops > ALARM_LOOPS_MAX) {
        serial_printf("ERR: Expected L <%d-%d>\n", ALARM_LOOPS_MIN, ALARM_LOOPS_MAX);
        return false;
    }
    g_config.alarm_loops = (uint8_t)loops;
    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }
    serial_printf("OK: Loops set to %u\n", g_config.alarm_loops);
    return true;
}

static bool cmd_vol_get(const char *line) {
    (void)line;
    serial_printf("OK: Volume %u\n", g_config.alarm_volume);
    return true;
}

static bool cmd_vol_set(const char *line) {
    int vol = 0;
    char trail = '\0';
    if (sscanf(line + 2, "%d%c", &vol, &trail) != 1 ||
        vol < ALARM_VOL_MIN || vol > ALARM_VOL_MAX) {
        serial_printf("ERR: Expected V <%d-%d>\n", ALARM_VOL_MIN, ALARM_VOL_MAX);
        return false;
    }
    g_config.alarm_volume = (uint8_t)vol;
    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }
    serial_printf("OK: Volume set to %u\n", g_config.alarm_volume);
    return true;
}

static bool cmd_song_list(const char *line) {
    (void)line;
    serial_printf("OK: Songs");
    for (size_t i = 0; i < SONG_COUNT; i++) {
        serial_printf(" %u=%s%s", (unsigned)i, SONG_LIST[i].name,
                      (i + 1 < SONG_COUNT) ? "|" : "");
    }
    serial_printf("\n");
    return true;
}

static bool cmd_song_get(const char *line) {
    (void)line;
    uint8_t idx = (g_config.alarm_song < SONG_COUNT) ? g_config.alarm_song : 0;
    serial_printf("OK: Song %u (%s)\n", idx, SONG_LIST[idx].name);
    return true;
}

static bool cmd_song_set(const char *line) {
    int idx = 0;
    char trail = '\0';
    if (sscanf(line + 2, "%d%c", &idx, &trail) != 1 ||
        idx < 0 || idx >= (int)SONG_COUNT) {
        serial_printf("ERR: Expected S <0-%u>\n", (unsigned)(SONG_COUNT - 1));
        return false;
    }
    g_config.alarm_song = (uint8_t)idx;
    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }
    serial_printf("OK: Song set to %u (%s)\n", g_config.alarm_song, SONG_LIST[idx].name);
    return true;
}

static bool cmd_bday_get(const char *line) {
    (void)line;
    serial_printf("OK: Birthday %04u-%02u-%02u\n",
                  g_config.bday_year, g_config.bday_month, g_config.bday_day);
    return true;
}

static bool cmd_bday_set(const char *line) {
    int year = 0, mon = 0, day = 0;
    char trail = '\0';
    if (sscanf(line, "B%d-%d-%d%c", &year, &mon, &day, &trail) == 3) {
        if (year < 1900 || year > 2100 || mon < 1 || mon > 12 ||
            day < 1 || day > rtc_days_in_month(year, mon)) {
            serial_printf("ERR: Birthday date out of range\n");
            return false;
        }
        g_config.bday_year  = (uint16_t)year;
        g_config.bday_month = (uint8_t)mon;
        g_config.bday_day   = (uint8_t)day;
    } else if (sscanf(line, "B%d-%d%c", &mon, &day, &trail) == 2 &&
               mon >= 1 && mon <= 12 && day >= 1 && day <= rtc_days_in_month(g_config.bday_year, mon)) {
        g_config.bday_month = (uint8_t)mon;
        g_config.bday_day   = (uint8_t)day;
    } else {
        serial_printf("ERR: Expected BYYYY-MM-DD, BMM-DD, or B? (got '%s')\n", line);
        return false;
    }

    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }
    
    app_redraw_now();
    serial_printf("OK: Birthday set to %04u-%02u-%02u\n",
                  g_config.bday_year, g_config.bday_month, g_config.bday_day);
    return true;
}

static bool cmd_msg_get(const char *line) {
    (void)line;
    serial_printf("OK: BirthdayMsg \"%s\"\n", g_config.bday_msg);
    return true;
}

static bool cmd_msg_set(const char *line) {
    const char *msg = line + 2;
    while (*msg == ' ') msg++;
    if (*msg == '\0') {
        serial_printf("ERR: Birthday message cannot be empty\n");
        return false;
    }
    if (strpbrk(msg, "\r\n|") != NULL) {
        serial_printf("ERR: Invalid characters in message\n");
        return false;
    }
    if (strlen(msg) > BDAY_MSG_MAX_LEN) {
        serial_printf("ERR: Message too long (max %d chars)\n", BDAY_MSG_MAX_LEN);
        return false;
    }
    strncpy(g_config.bday_msg, msg, BDAY_MSG_MAX_LEN);
    g_config.bday_msg[BDAY_MSG_MAX_LEN] = '\0';
    if (!config_store_save()) {
        serial_printf("ERR: Failed to save config to flash\n");
        return false;
    }
    
    app_redraw_now();
    serial_printf("OK: BirthdayMsg set to %s\n", g_config.bday_msg);
    return true;
}

static bool cmd_quote_get(const char *line) {
    (void)line;
    serial_send_quote(s_current_quote);
    return true;
}

static bool cmd_temp_get(const char *line) {
    (void)line;
    rtc_datetime_t dt = {0};
    if (rtc_read(&dt)) {
        serial_printf("OK: Temp %.1f F\n", dt.temp_f);
        return true;
    }
    serial_printf("ERR: Failed to read DS3231 temperature\n");
    return false;
}

static bool cmd_batt_get(const char *line) {
    (void)line;
    if (!s_ctx || !s_ctx->read_battery) {
        serial_printf("ERR: Battery reader unavailable\n");
        return false;
    }
    float batt_pct = 0.0f;
    uint8_t batt_tile = 0;
    bool chrg = false;
    s_ctx->read_battery(&batt_pct, &batt_tile, &chrg);
    serial_printf("OK: Battery %.0f%%\n", batt_pct * 100.0f);
    return true;
}

static bool cmd_clear_dsp(const char *line) {
    (void)line;
    serial_printf("OK: Clearing display...\n");
    serial_flush();
    epd_init();
    epd_clear_screen_full();
    epd_deep_sleep();
    serial_printf("OK: Display cleared\n");
    return true;
}

static bool cmd_dsp_get(const char *line) {
    (void)line;
#if DISPLAY_MODE_GDEY042T81
    serial_printf("OK: Display BW\n");
#else
    serial_printf("OK: Display BWR\n");
#endif
    return true;
}

static bool cmd_alarm_play(const char *line) {
    int song_idx = g_config.alarm_song;
    int vol_pct  = g_config.alarm_volume;

    // Optional args: "AP <song_idx> <volume_pct>" (or just "AP" to use saved config)
    const char *args = line + 2;
    while (*args == ' ') args++;
    if (*args != '\0') {
        int parsed_song = 0, parsed_vol = 0;
        int n = sscanf(args, "%d %d", &parsed_song, &parsed_vol);
        if (n < 1 || parsed_song < 0 || parsed_song >= (int)SONG_COUNT) {
            serial_printf("ERR: Expected PLAY [<song 0-%u> [<vol 0-100>]]\n",
                          (unsigned)(SONG_COUNT - 1));
            return false;
        }
        song_idx = parsed_song;
        if (n >= 2) {
            if (parsed_vol < ALARM_VOL_MIN || parsed_vol > ALARM_VOL_MAX) {
                serial_printf("ERR: Volume must be 0-100\n");
                return false;
            }
            vol_pct = parsed_vol;
        }
    }

    alarm_audio_play(1, (uint8_t)song_idx, (uint8_t)vol_pct); // 1 loop preview
    serial_printf("OK: Playing song %d (%s) at %d%%\n",
                  song_idx, SONG_LIST[song_idx].name, vol_pct);
    return true;
}

static bool cmd_alarm_stop(const char *line) {
    (void)line;
    alarm_audio_stop();
    serial_printf("OK: Audio stopped\n");
    return true;
}

static bool cmd_bday_prev(const char *line) {
    const char *args = line + 2;
    while (*args == ' ') args++;

    if (*args == '\0') {
        quote_render_set_bday_preview(NULL);
        app_redraw_now();
        serial_printf("OK: Birthday preview cleared\n");
        return true;
    }

    static char preview_buf[BDAY_MSG_MAX_LEN + 1];
    snprintf(preview_buf, sizeof(preview_buf), "%s", args);
    quote_render_set_bday_preview(preview_buf);
    app_redraw_now();
    serial_printf("OK: Previewing birthday message\n");
    return true;
}

static bool cmd_wake_get(const char *line) {
    (void)line;
    serial_printf("OK: Wake %s\n", app_wake_reason_str());
    return true;
}

// --- Dispatch Table (put longer prefixes before shorter ones!) ---
static const serial_cmd_t CMD_TABLE[] = {
    { "T",    cmd_rtc_sync,   true  },
    { "A?",   cmd_alarm_get,  false },
    { "AON",  cmd_alarm_on,   false },
    { "AOFF", cmd_alarm_off,  false },    
    { "AP",   cmd_alarm_play, false },
    { "AS",   cmd_alarm_stop, false },
    { "A",    cmd_alarm_set,  false },
    { "L?",   cmd_loops_get,  false },
    { "L ",   cmd_loops_set,  false },
    { "V?",   cmd_vol_get,    false },
    { "V ",   cmd_vol_set,    false },
    { "SL?",  cmd_song_list,  false },
    { "S?",   cmd_song_get,   false },
    { "S ",   cmd_song_set,   false },
    { "B?",   cmd_bday_get,   false },
    { "BP",   cmd_bday_prev,  false },
    { "B",    cmd_bday_set,   false },
    { "M?",   cmd_msg_get,    false },
    { "M ",   cmd_msg_set,    false },
    { "Q?",   cmd_quote_get,  false },
    { "K?",   cmd_temp_get,   false },
    { "P?",   cmd_batt_get,   false },
    { "C",    cmd_clear_dsp,  false },
    { "D?",   cmd_dsp_get,    false },
    { "W?",   cmd_wake_get,   false },
};

static bool dispatch_command(const char *line) {
    for (size_t i = 0; i < sizeof(CMD_TABLE) / sizeof(CMD_TABLE[0]); i++) {
        size_t plen = strlen(CMD_TABLE[i].prefix);
        if (strncmp(line, CMD_TABLE[i].prefix, plen) == 0) {
            bool ok = CMD_TABLE[i].handler(line);
            serial_flush();
            return ok && CMD_TABLE[i].triggers_refresh;
        }
    }
    serial_printf("ERR: Unknown command '%s'\n", line);
    serial_flush();
    return false;
}

static char s_line[128];
static size_t s_line_pos = 0;
static bool s_discard_until_eol = false;

void serial_cli_session_begin(const Quote *current_quote, const serial_cli_ctx_t *ctx) {
    s_current_quote = current_quote;
    s_ctx = ctx;
    s_line_pos = 0;
    s_discard_until_eol = false;

    while (serial_read_char_nonblocking() != PICO_ERROR_TIMEOUT) {
        // discard stale bytes
    }

    if (serial_is_usb_host_active()) {
        serial_send_quote(current_quote);
        serial_printf("USB active: serial ready (T... | A... | L... | V... | S... | B... | M... | Q? | K? | P?)...\n");
        serial_flush();
    }
}

bool serial_cli_poll_step(void) {
    tud_task();
    if (!serial_is_usb_host_active()) {
        return false;
    }

    int ch;
    while ((ch = serial_read_char_nonblocking()) != PICO_ERROR_TIMEOUT) {
        if (ch == '\r' || ch == '\n') {
            if (s_discard_until_eol) {
                s_discard_until_eol = false;
                s_line_pos = 0;
                continue;
            }
            if (s_line_pos > 0) {
                s_line[s_line_pos] = '\0';
                s_line_pos = 0;
                if (dispatch_command(s_line)) {
                    sleep_ms(50);
                    return true;
                }
            }
        } else if (s_discard_until_eol) {
            continue;
        } else if (s_line_pos < sizeof(s_line) - 1) {
            s_line[s_line_pos++] = (char)ch;
        } else {
            s_discard_until_eol = true;
            s_line_pos = 0;
        }
    }
    return false;
}