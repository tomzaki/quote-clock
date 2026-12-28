#include "alarm_audio.h"
#include "board_pins.h"
#include "config_store.h"
#include "songs/notes.h"
#include "songs/song_registry.h"

#include "pico/stdlib.h"
#include "pico/time.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"

static const uint BUZZ_PINS[4] = { PIN_BUZZ_MEL, PIN_BUZZ_C1, PIN_BUZZ_C2, PIN_BUZZ_C3 };

static const song_t *s_song       = NULL;
static uint8_t       s_loops_left = 0;
static uint8_t       s_volume_pct = 100;
static size_t        s_row_idx    = 0;
static uint16_t      s_elapsed_ms = 0;
static bool          s_playing    = false;
static alarm_id_t    s_alarm_id   = -1;

static uint16_t      s_active_hz[4] = { 0, 0, 0, 0 };

static uint8_t scale_voice_volume(uint8_t base_vol, uint8_t master_pct) {
    if (master_pct > 100) master_pct = 100;
    return (uint8_t)(((uint16_t)base_vol * master_pct) / 100u);
}

static void pwm_set_freq_vol(uint gpio, uint32_t freq_hz, uint8_t volume) {
    uint slice = pwm_gpio_to_slice_num(gpio);
    uint chan  = pwm_gpio_to_channel(gpio);
    if (freq_hz == 0 || freq_hz >= 20000 || volume == 0) {
        pwm_set_chan_level(slice, chan, 0);
        return;
    }
    if (volume > 100) volume = 100;

    float divider = (freq_hz < 125) ? 250.0f : 16.0f;
    uint32_t period = (uint32_t)((125000000.0f / divider) / (float)freq_hz);
    if (period > 65536) period = 65536;
    if (period < 2)     period = 2;

    uint32_t level = (period * volume) / 200; // 0..100 -> 0..50% duty cycle
    pwm_set_clkdiv(slice, divider);
    pwm_set_wrap(slice, (uint16_t)(period - 1));
    pwm_set_chan_level(slice, chan, (uint16_t)level);
    pwm_set_enabled(slice, true);
}

static void apply_row(const tracker_row_t *row) {
    for (int v = 0; v < 4; v++) {
        uint16_t note = row->v[v];
        if (note == HOLD) {
            continue;
        }
        s_active_hz[v] = note;
        uint8_t vol = scale_voice_volume(s_song->voice_vol[v], s_volume_pct);
        pwm_set_freq_vol(BUZZ_PINS[v], note, vol);
    }
}

static void mute_staccato_gaps(size_t next_row_idx) {
    const tracker_row_t *next = &s_song->rows[next_row_idx];
    for (int v = 0; v < 4; v++) {
        uint16_t gap = s_song->voice_gap_ms[v];
        if (gap == 0) continue;
        if (next->v[v] != HOLD && s_active_hz[v] != 0) {
            pwm_set_freq_vol(BUZZ_PINS[v], 0, 0);
        }
    }
}

static uint16_t song_max_gap(const song_t *song)
{ 
    uint16_t max_gap = 0;

    for (int v = 0; v < 4; v++) {
        if (song->voice_gap_ms[v] > max_gap) max_gap = song->voice_gap_ms[v];
    }

    return max_gap;
}

static int64_t tracker_tick_cb(alarm_id_t id, void *user_data) {
    (void)id;
    (void)user_data;

    if (!s_playing || !s_song) return 0;

    if (gpio_get(PIN_SNOOZE)) {
        alarm_audio_stop();
        return 0;
    }

    uint16_t max_gap = song_max_gap(s_song);

    if (s_elapsed_ms == 0 && max_gap > 0 && max_gap < s_song->step_ms) {
        s_elapsed_ms = s_song->step_ms - max_gap;
        size_t nr = (s_row_idx + 1 < s_song->row_count) ? (s_row_idx + 1) : 0;
        mute_staccato_gaps(nr);
        return (int64_t)max_gap * 1000;
    }

    s_elapsed_ms = 0;
    s_row_idx++;
    if (s_row_idx >= s_song->row_count) {
        s_row_idx = 0;
        if (s_loops_left <= 1) {
            alarm_audio_stop();
            return 0;
        }
        s_loops_left--;
    }

    apply_row(&s_song->rows[s_row_idx]);
    uint16_t next_delay = (max_gap > 0 && max_gap < s_song->step_ms)
                              ? (s_song->step_ms - max_gap)
                              : s_song->step_ms;
    return (int64_t)next_delay * 1000;
}

void alarm_audio_stop(void) {
    s_playing = false;
    if (s_alarm_id >= 0) {
        cancel_alarm(s_alarm_id);
        s_alarm_id = -1;
    }
    for (int i = 0; i < 4; i++) {
        pwm_set_freq_vol(BUZZ_PINS[i], 0, 0);
        pwm_set_enabled(pwm_gpio_to_slice_num(BUZZ_PINS[i]), false);
        s_active_hz[i] = 0;
    }
}

bool alarm_audio_is_playing(void) {
    return s_playing;
}

void alarm_audio_play(uint8_t loops, uint8_t song_idx, uint8_t volume_pct) {
    size_t idx = (song_idx < SONG_COUNT) ? (size_t)song_idx : 0u;
    const song_t *song = SONG_LIST[idx].song;

    alarm_audio_stop();
    if (!song || song->row_count == 0 || loops == 0) return;

    for (int i = 0; i < 4; i++) {
        gpio_set_function(BUZZ_PINS[i], GPIO_FUNC_PWM);
        s_active_hz[i] = 0;
    }

    s_song       = song;
    s_loops_left = loops;
    s_volume_pct = (volume_pct > 100) ? 100 : volume_pct;
    s_row_idx    = 0;
    s_elapsed_ms = 0;
    s_playing    = true;

    apply_row(&s_song->rows[0]);

    uint16_t max_gap = song_max_gap(s_song);
    uint16_t first_delay = (max_gap > 0 && max_gap < s_song->step_ms)
                               ? (s_song->step_ms - max_gap)
                               : s_song->step_ms;
    s_alarm_id = add_alarm_in_ms(first_delay, tracker_tick_cb, NULL, true);

}