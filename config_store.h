#pragma once

#include <stdint.h>
#include <stdbool.h>

#define DEFAULT_ALARM_HOUR      5
#define DEFAULT_ALARM_MIN       0
#define DEFAULT_ALARM_ENABLED   true
#define DEFAULT_ALARM_LOOPS     5
#define DEFAULT_ALARM_VOLUME    100
#define DEFAULT_ALARM_SONG      0
#define DEFAULT_BIRTHDAY_YEAR   1992
#define DEFAULT_BIRTHDAY_MONTH  3
#define DEFAULT_BIRTHDAY_DAY    2

#define ALARM_LOOPS_MIN         1
#define ALARM_LOOPS_MAX         10
#define ALARM_VOL_MIN           0
#define ALARM_VOL_MAX           100
#define BDAY_MSG_MAX_LEN        96

typedef struct {
    uint8_t  alarm_hour;
    uint8_t  alarm_min;
    bool     alarm_enabled;
    uint8_t  alarm_loops;
    uint8_t  alarm_volume;
    uint8_t  alarm_song;
    uint16_t bday_year;
    uint8_t  bday_month;
    uint8_t  bday_day;
    char     bday_msg[BDAY_MSG_MAX_LEN + 1];
} app_config_t;

extern app_config_t g_config;

bool config_store_load(void);
bool config_store_save(void);