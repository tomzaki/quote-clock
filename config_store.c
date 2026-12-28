#include "config_store.h"
#include "songs/song_registry.h"

#include <string.h>
#include <stddef.h>
#include "hardware/flash.h"
#include "hardware/sync.h"

#define CONFIG_FLASH_OFFSET     (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)
#define CONFIG_FLASH_MAGIC      0x43464732u // "CFG2"

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t seq;
    uint16_t crc16;
    uint8_t  alarm_hour;
    uint8_t  alarm_min;
    uint8_t  alarm_enabled;
    uint8_t  alarm_loops;
    uint8_t  alarm_volume;
    uint8_t  alarm_song;
    uint16_t bday_year;
    uint8_t  bday_month;
    uint8_t  bday_day;
    uint16_t bday_msg_len;
    char     bday_msg[BDAY_MSG_MAX_LEN + 1];
    uint8_t  reserved[137]; // Total = 256 bytes (FLASH_PAGE_SIZE)
} config_flash_rec_t;

_Static_assert(sizeof(config_flash_rec_t) == FLASH_PAGE_SIZE, "config_flash_rec_t must be 256 bytes");

app_config_t g_config = {
    .alarm_hour    = DEFAULT_ALARM_HOUR,
    .alarm_min     = DEFAULT_ALARM_MIN,
    .alarm_enabled = DEFAULT_ALARM_ENABLED,
    .alarm_loops   = DEFAULT_ALARM_LOOPS,
    .alarm_volume  = DEFAULT_ALARM_VOLUME,
    .alarm_song    = DEFAULT_ALARM_SONG,
    .bday_year     = DEFAULT_BIRTHDAY_YEAR,
    .bday_month    = DEFAULT_BIRTHDAY_MONTH,
    .bday_day      = DEFAULT_BIRTHDAY_DAY,
    .bday_msg      = "Happy Birthday, Jamie! <3 Tom",
};

static uint32_t g_config_seq = 0;

static uint16_t config_crc16(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

bool config_store_load(void) {
    const config_flash_rec_t *rec = (const config_flash_rec_t *)(XIP_BASE + CONFIG_FLASH_OFFSET);
    if (rec->magic != CONFIG_FLASH_MAGIC) {
        return false;
    }
    const size_t crc_offset = offsetof(config_flash_rec_t, alarm_hour);
    const size_t crc_len    = sizeof(config_flash_rec_t) - crc_offset;
    uint16_t calc = config_crc16(((const uint8_t *)rec) + crc_offset, crc_len);
    if (calc != rec->crc16) {
        return false;
    }
    if (rec->alarm_hour > 23 || rec->alarm_min > 59 ||
        rec->alarm_loops < ALARM_LOOPS_MIN || rec->alarm_loops > ALARM_LOOPS_MAX ||
        rec->alarm_volume > ALARM_VOL_MAX ||
        rec->alarm_song >= SONG_COUNT ||
        rec->bday_year < 1900 || rec->bday_year > 2100 ||
        rec->bday_month < 1 || rec->bday_month > 12 ||
        rec->bday_day < 1 || rec->bday_day > 31 ||
        rec->bday_msg_len > BDAY_MSG_MAX_LEN ||
        rec->bday_msg[rec->bday_msg_len] != '\0') {
        return false;
    }

    g_config_seq           = rec->seq;
    g_config.alarm_hour    = rec->alarm_hour;
    g_config.alarm_min     = rec->alarm_min;
    g_config.alarm_enabled = rec->alarm_enabled != 0;
    g_config.alarm_loops   = rec->alarm_loops;
    g_config.alarm_volume  = rec->alarm_volume;
    g_config.alarm_song    = rec->alarm_song;
    g_config.bday_year     = rec->bday_year;
    g_config.bday_month    = rec->bday_month;
    g_config.bday_day      = rec->bday_day;
    memcpy(g_config.bday_msg, rec->bday_msg, rec->bday_msg_len + 1);
    return true;
}

bool config_store_save(void) {
    size_t msg_len = strlen(g_config.bday_msg);
    if (msg_len > BDAY_MSG_MAX_LEN) return false;

    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof(page));

    config_flash_rec_t rec;
    memset(&rec, 0, sizeof(rec));
    rec.magic         = CONFIG_FLASH_MAGIC;
    rec.seq           = g_config_seq + 1u;
    rec.alarm_hour    = g_config.alarm_hour;
    rec.alarm_min     = g_config.alarm_min;
    rec.alarm_enabled = g_config.alarm_enabled ? 1u : 0u;
    rec.alarm_loops   = g_config.alarm_loops;
    rec.alarm_volume  = g_config.alarm_volume;
    rec.alarm_song    = g_config.alarm_song;
    rec.bday_year     = g_config.bday_year;
    rec.bday_month    = g_config.bday_month;
    rec.bday_day      = g_config.bday_day;
    rec.bday_msg_len  = (uint16_t)msg_len;
    memcpy(rec.bday_msg, g_config.bday_msg, msg_len + 1);

    const size_t crc_offset = offsetof(config_flash_rec_t, alarm_hour);
    const size_t crc_len    = sizeof(config_flash_rec_t) - crc_offset;
    rec.crc16 = config_crc16(((const uint8_t *)&rec) + crc_offset, crc_len);

    memcpy(page, &rec, sizeof(rec));

    uint32_t ints = save_and_disable_interrupts();
    flash_range_erase(CONFIG_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(CONFIG_FLASH_OFFSET, page, FLASH_PAGE_SIZE);
    restore_interrupts(ints);

    g_config_seq = rec.seq;
    return true;
}