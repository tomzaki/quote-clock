#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "songs/song_types.h"

void alarm_audio_stop(void);
bool alarm_audio_is_playing(void);

void alarm_audio_play(uint8_t loops, uint8_t song_idx, uint8_t volume_pct);