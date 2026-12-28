#include "rtc_ds3231.h"
#include "board_pins.h"
#include "config_store.h"

#include "hardware/i2c.h"

const char *const RTC_DAYS[7] = {
    "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"
};

const char *const RTC_MONTHS[13] = {
    "", "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};

const char *const RTC_ORD_SUFFIX[32] = {
    "th", "st", "nd", "rd", "th", "th", "th", "th", "th", "th", "th",
    "th", "th", "th", "th", "th", "th", "th", "th", "th", "th",
    "st", "nd", "rd", "th", "th", "th", "th", "th", "th", "th", "st"
};

static uint8_t bcd2dec(uint8_t val) { return (uint8_t)(((val >> 4) * 10) + (val & 0x0F)); }
static uint8_t dec2bcd(uint8_t val) { return (uint8_t)(((val / 10) << 4) | (val % 10)); }

bool rtc_read(rtc_datetime_t *dt) {
    uint8_t reg = 0x00;
    uint8_t buf[7];
    if (i2c_write_blocking(I2C_PORT, DS3231_ADDR, &reg, 1, true) != 1) return false;
    if (i2c_read_blocking(I2C_PORT, DS3231_ADDR, buf, 7, false) != 7) return false;

    dt->sec  = bcd2dec(buf[0] & 0x7F);
    dt->min  = bcd2dec(buf[1] & 0x7F);
    dt->hour = bcd2dec(buf[2] & 0x3F);
    dt->wday = (uint8_t)((buf[3] & 0x07) ? ((buf[3] & 0x07) - 1) : 0);
    dt->mday = bcd2dec(buf[4] & 0x3F);
    dt->mon  = bcd2dec(buf[5] & 0x1F);
    dt->year = (uint16_t)(2000 + bcd2dec(buf[6]));

    if (dt->wday > 6)  dt->wday = 0;
    if (dt->mon < 1 || dt->mon > 12) dt->mon = 1;
    if (dt->mday > 31) dt->mday = 1;

    reg = 0x11;
    uint8_t tbuf[2];
    if (i2c_write_blocking(I2C_PORT, DS3231_ADDR, &reg, 1, true) != 1) return false;
    if (i2c_read_blocking(I2C_PORT, DS3231_ADDR, tbuf, 2, false) != 2) return false;
    float temp_c = (int8_t)tbuf[0] + ((tbuf[1] >> 6) * 0.25f);
    dt->temp_f = temp_c * 9.0f / 5.0f + 32.0f;
    return true;
}

bool rtc_write(int year, int mon, int mday,
                       int hour, int min, int sec, int wday) {
    uint8_t buf[8] = {
        0x00,
        dec2bcd((uint8_t)sec),
        dec2bcd((uint8_t)min),
        dec2bcd((uint8_t)hour),
        (uint8_t)(wday & 0x07),
        dec2bcd((uint8_t)mday),
        dec2bcd((uint8_t)mon),
        dec2bcd((uint8_t)(year - 2000))
    };
    if (i2c_write_blocking(I2C_PORT, DS3231_ADDR, buf, 8, false) != 8) {
        return false;
    }
    uint8_t status[2] = { 0x0F, 0x00 };
    return i2c_write_blocking(I2C_PORT, DS3231_ADDR, status, 2, false) == 2;
}

void rtc_clear_alarm(void) {
    uint8_t status[2] = { 0x0F, 0x00 };
    i2c_write_blocking(I2C_PORT, DS3231_ADDR, status, 2, false);
    uint8_t ctrl[2] = { 0x0E, 0x04 }; // INTCN=1, A1IE=0
    i2c_write_blocking(I2C_PORT, DS3231_ADDR, ctrl, 2, false);
}

void rtc_set_daily_alarm(uint8_t hour, uint8_t min) {
    uint8_t status[2] = { 0x0F, 0x00 };
    i2c_write_blocking(I2C_PORT, DS3231_ADDR, status, 2, false);

    // Alarm 1: match sec=0, min, hour; ignore date (A1M4=1)
    uint8_t alm[5] = { 0x07, 0x00, dec2bcd(min), dec2bcd(hour), 0x80 };
    i2c_write_blocking(I2C_PORT, DS3231_ADDR, alm, 5, false);

    uint8_t ctrl[2] = { 0x0E, 0x05 }; // INTCN=1, A1IE=1
    i2c_write_blocking(I2C_PORT, DS3231_ADDR, ctrl, 2, false);
}

static int nth_sunday(int year, int mon, int n) {
    int dow_1st = rtc_day_of_week(year, mon, 1);
    int first_sun = 1 + ((7 - dow_1st) % 7);
    return first_sun + (n - 1) * 7;
}

static bool is_leap_year(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

int rtc_days_in_month(int y, int m) {
    static const uint8_t dm[13] = { 0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && is_leap_year(y)) return 29;
    return dm[m];
}

int rtc_day_of_week(int y, int m, int d) {
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static void step_date(int *y, int *m, int *d, int delta) {
    *d += delta;
    if (*d > rtc_days_in_month(*y, *m)) {
        *d = 1;
        *m += 1;
        if (*m > 12) { *m = 1; *y += 1; }
    } else if (*d < 1) {
        *m -= 1;
        if (*m < 1) { *m = 12; *y -= 1; }
        *d = rtc_days_in_month(*y, *m);
    }
}

static bool is_us_dst_at_std(int y, int m, int d, int std_hour) {
    if (m < 3 || m > 11) return false;
    if (m > 3 && m < 11) return true;
    if (m == 3) {
        int start_day = nth_sunday(y, 3, 2);
        return (d > start_day) || (d == start_day && std_hour >= 2);
    }
    int end_day = nth_sunday(y, 11, 1);
    return (d < end_day) || (d == end_day && std_hour < 1);
}

bool rtc_apply_us_dst(const rtc_datetime_t *std_dt, rtc_datetime_t *local_dt) {
    *local_dt = *std_dt;
    bool dst = false;
#if ENABLE_US_DST
    dst = is_us_dst_at_std(std_dt->year, std_dt->mon, std_dt->mday, std_dt->hour);
#endif
    if (dst) {
        int y = local_dt->year, m = local_dt->mon, d = local_dt->mday;
        int h = local_dt->hour + 1;
        if (h >= 24) {
            h = 0;
            step_date(&y, &m, &d, +1);
        }
        local_dt->year = (uint16_t)y;
        local_dt->mon  = (uint8_t)m;
        local_dt->mday = (uint8_t)d;
        local_dt->hour = (uint8_t)h;
    }
    local_dt->wday = (uint8_t)((rtc_day_of_week(local_dt->year, local_dt->mon, local_dt->mday) + 6) % 7);
    return dst;
}

uint8_t rtc_next_alarm_hour(const rtc_datetime_t *local_dt,
                            uint8_t alarm_hour, uint8_t alarm_min) {
#if !ENABLE_US_DST
    (void)local_dt;
    return alarm_hour;
#else
    int ty = local_dt->year, tm = local_dt->mon, td = local_dt->mday;
    if ((local_dt->hour * 60 + local_dt->min) >= (alarm_hour * 60 + alarm_min)) {
        step_date(&ty, &tm, &td, +1);
    }

    int cy = ty, cm = tm, cd = td, ch = alarm_hour;
    if (ch > 0) {
        ch -= 1;
    } else {
        ch = 23;
        step_date(&cy, &cm, &cd, -1);
    }
    return is_us_dst_at_std(cy, cm, cd, ch) ? (uint8_t)ch : alarm_hour;
#endif
}

bool rtc_arm_alarm_from_config(const rtc_datetime_t *local_dt_opt,
                               uint8_t *out_rtc_hour) {
    if (!g_config.alarm_enabled) {
        rtc_clear_alarm();
        return true;
    }

    rtc_datetime_t std_dt = {0}, local_dt = {0};
    const rtc_datetime_t *dt = local_dt_opt;
    if (!dt) {
        if (!rtc_read(&std_dt)) {
            return false;
        }
        rtc_apply_us_dst(&std_dt, &local_dt);
        dt = &local_dt;
    }

    uint8_t rtc_h = rtc_next_alarm_hour(dt, g_config.alarm_hour, g_config.alarm_min);
    rtc_set_daily_alarm(rtc_h, g_config.alarm_min);
    if (out_rtc_hour) {
        *out_rtc_hour = rtc_h;
    }
    return true;
}