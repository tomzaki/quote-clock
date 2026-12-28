#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint8_t  sec, min, hour, wday, mday, mon;
    uint16_t year;
    float    temp_f;
} rtc_datetime_t;

extern const char *const RTC_DAYS[7];
extern const char *const RTC_MONTHS[13];
extern const char *const RTC_ORD_SUFFIX[32];

bool    rtc_read(rtc_datetime_t *dt);
bool    rtc_write(int year, int mon, int mday,
                          int hour, int min, int sec, int wday);
void    rtc_clear_alarm(void);
void    rtc_set_daily_alarm(uint8_t hour, uint8_t min);

int     rtc_days_in_month(int y, int m);
int     rtc_day_of_week(int y, int m, int d); // 0 = Sun .. 6 = Sat

bool    rtc_apply_us_dst(const rtc_datetime_t *std_dt, rtc_datetime_t *local_dt);
uint8_t rtc_next_alarm_hour(const rtc_datetime_t *local_dt,
                            uint8_t alarm_hour, uint8_t alarm_min);

bool    rtc_arm_alarm_from_config(const rtc_datetime_t *local_dt_opt,
        uint8_t *out_rtc_hour);