#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint16_t v[4]; // { MEL, C1, C2, C3 } — frequency in Hz, REST (0), or HOLD (0xFFFF)
} tracker_row_t;

typedef struct {
    const tracker_row_t *rows;
    size_t   row_count;
    uint16_t step_ms;        // duration of one row in ms (e.g., 125 ms = 1/8 note @ 240 BPM or 1/16 @ 120)
    uint8_t  voice_vol[4];   // per-voice volume 0..100 (maps to 0..50% PWM duty cycle)
    uint16_t voice_gap_ms[4];// per-voice staccato gap in ms (0 = legato)
} song_t;