#pragma once

#include <stdint.h>
#include "rtc_ds3231.h"
#include "generated_headers/quotes.h"

const Quote *pick_quote_for_minute(uint16_t target_min);
void render_quote(const rtc_datetime_t *dt, float batt_pct, uint8_t batt_tile, const Quote *q);

void quote_render_set_bday_preview(const char *msg);
