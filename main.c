#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/clocks.h"
#include "hardware/pll.h"
#include "hardware/xosc.h"
#include "hardware/watchdog.h"
#include "hardware/structs/usb.h"
#include "hardware/regs/usb.h"
#include "hardware/structs/adc.h"
#include "hardware/structs/watchdog.h"
#include "hardware/regs/adc.h"

#include "board_pins.h"
#include "config_store.h"
#include "rtc_ds3231.h"
#include "alarm_audio.h"
#include "quote_render.h"
#include "serial_cli.h"
#include "ssd1683.h"
#include "buttons.h"
#include "menu.h"

#define WAKE_REASON_COLD    0x00000000u
#define WAKE_REASON_RTC     0x52544321u // "RTC!"
#define WAKE_REASON_SNOOZE  0x534E4F5Au // "SNOZ"
#define WAKE_REASON_MENU    0x4D454E55u // "MENU"
#define WAKE_REASON_USB     0x55534221u // "USB!"

#define MENU_IDLE_MS        15000u

static uint32_t s_last_wake_reason = WAKE_REASON_COLD;

const char *app_wake_reason_str(void) {
    switch (s_last_wake_reason) {
        case WAKE_REASON_RTC:    return "RTC";
        case WAKE_REASON_SNOOZE: return "SNOOZE";
        case WAKE_REASON_MENU:   return "MENU";
        case WAKE_REASON_USB:    return "USB";
        default:                 return "COLD";
    }
}

// Used to track the last time the alarm was played
// Packs YYYY-MM-DD into a single uint32_t (e.g. 20261228)
static inline uint32_t pack_date(const rtc_datetime_t *dt) {
    return ((uint32_t)dt->year * 10000u) +
           ((uint32_t)dt->mon  * 100u)   +
           (uint32_t)dt->mday;
}

// Used to track the last quote displayed
static const Quote *s_last_quote = NULL; 

static void read_battery(float *out_pct, uint8_t *out_tile, bool *out_chrg) {
    adc_select_input(0);
    uint32_t sum = 0;
    for (int i = 0; i < 100; i++) {
        sum += adc_read();
        sleep_us(500);
    }
    float avg_volts = 2.0f * (3.3f * (sum / 100.0f) / 4096.0f);
    float pct = (5.0f / 3.0f) * (avg_volts / 2.0f) - 2.5f;

    if (pct < 0.0f) pct = 0.0f;
    if (pct > 1.0f) pct = 1.0f;
    *out_pct = pct;

    int tile = (int)ceilf(pct * 5.0f) - 1;
    if (tile < 0) tile = 0;
    if (tile > 4) tile = 4;

    bool chrg = gpio_get(PIN_CHRG);
    if (chrg) tile += 5;

    *out_tile = (uint8_t)tile;
    *out_chrg = chrg;
    serial_printf("Battery: %.3fV pct=%.1f%% chrg=%d tile=%d\n", avg_volts, pct * 100.0f, chrg, tile);
    serial_flush();
}

static void arm_or_clear_alarm(const rtc_datetime_t *local_dt) {
    if (!g_config.alarm_enabled) {
        rtc_arm_alarm_from_config(local_dt, NULL);
        serial_printf("Alarm: OFF\n");
        serial_flush();
        return;
    }
    uint8_t rtc_h = 0;
    rtc_arm_alarm_from_config(local_dt, &rtc_h);
    serial_printf("Next alarm: %02u:%02u local -> DS3231 %02u:%02u ST\n",
                  g_config.alarm_hour, g_config.alarm_min, rtc_h, g_config.alarm_min);
    serial_flush();
}

static void enter_dormant_sleep_and_reboot(void) {
    // Wait until snooze AND enter are released so we don't immediately re-wake
    while (gpio_get(PIN_SNOOZE) || !gpio_get(PIN_BTN_ENTER)) {
        watchdog_update();
        sleep_ms(20);
    }
    sleep_ms(50);

    if (!gpio_get(PIN_RTC_INT)) {
        serial_printf("WARNING: RTC INT (GPIO%d) is still LOW after clearing alarm! Retrying in 5s...\n",
                      PIN_RTC_INT);
        serial_flush();
        sleep_ms(5000);
        return;
    }

    serial_printf("Entering DORMANT deep sleep (RTC GPIO%d low or snooze GPIO%d high)...\n",
                  PIN_RTC_INT, PIN_SNOOZE);
    serial_flush();
    sleep_ms(50);

    // Power down external peripherals to minimize quiescent draw
    epd_power_down_pins();

    i2c_deinit(I2C_PORT);
    gpio_set_function(PIN_SDA, GPIO_FUNC_SIO);
    gpio_set_dir(PIN_SDA, GPIO_IN);
    gpio_disable_pulls(PIN_SDA);
    gpio_set_function(PIN_SCL, GPIO_FUNC_SIO);
    gpio_set_dir(PIN_SCL, GPIO_IN);
    gpio_disable_pulls(PIN_SCL);

    gpio_disable_pulls(PIN_CHRG);

    const uint buzz_pins[4] = { PIN_BUZZ_MEL, PIN_BUZZ_C1, PIN_BUZZ_C2, PIN_BUZZ_C3 };
    for (int i = 0; i < 4; i++) {
        gpio_set_function(buzz_pins[i], GPIO_FUNC_SIO);
        gpio_set_dir(buzz_pins[i], GPIO_OUT);
        gpio_put(buzz_pins[i], 0);
        gpio_disable_pulls(buzz_pins[i]);
    }

    adc_set_temp_sensor_enabled(false);
    hw_clear_bits(&adc_hw->cs, ADC_CS_EN_BITS);

    // Disconnect USB pull-up cleanly
    hw_clear_bits(&usb_hw->sie_ctrl, USB_SIE_CTRL_PULLUP_EN_BITS);

    // Clear stale IRQ latches and arm LEVEL-only dormant wake triggers
    gpio_acknowledge_irq(PIN_RTC_INT,   GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE |
                                        GPIO_IRQ_LEVEL_LOW | GPIO_IRQ_LEVEL_HIGH);
    gpio_acknowledge_irq(PIN_SNOOZE,    GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE |
                                        GPIO_IRQ_LEVEL_LOW | GPIO_IRQ_LEVEL_HIGH);
    gpio_acknowledge_irq(PIN_BTN_ENTER, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE |
                                        GPIO_IRQ_LEVEL_LOW | GPIO_IRQ_LEVEL_HIGH);

    gpio_set_dormant_irq_enabled(PIN_RTC_INT,   GPIO_IRQ_LEVEL_LOW,  true);
    gpio_set_dormant_irq_enabled(PIN_SNOOZE,    GPIO_IRQ_LEVEL_HIGH, true);
    gpio_set_dormant_irq_enabled(PIN_BTN_ENTER, GPIO_IRQ_LEVEL_LOW,  true);

    // Switch clk_ref and clk_sys to 12 MHz XOSC before halting XOSC
    clock_configure(clk_ref, CLOCKS_CLK_REF_CTRL_SRC_VALUE_XOSC_CLKSRC, 0, 12 * MHZ, 12 * MHZ);
    clock_configure(clk_sys, CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLK_REF, 0, 12 * MHZ, 12 * MHZ);

    // Stop peripheral clocks (leave ROSC alone so watchdog_reboot is safe)
    clock_stop(clk_usb);
    clock_stop(clk_adc);
    clock_stop(clk_rtc);
    clock_stop(clk_peri);

    pll_deinit(pll_sys);
    pll_deinit(pll_usb);

    // Halt XOSC until PIN_RTC_INT goes LOW or PIN_SNOOZE goes HIGH
    xosc_dormant();

    // Woke up! Capture wake reason before disarming & rebooting
    uint32_t reason = WAKE_REASON_COLD;
    if (!gpio_get(PIN_BTN_ENTER)) {
        reason = WAKE_REASON_MENU;
    } else if (gpio_get(PIN_SNOOZE)) {
        reason = WAKE_REASON_SNOOZE;
    } else if (!gpio_get(PIN_RTC_INT)) {
        reason = WAKE_REASON_RTC;
    }

    gpio_set_dormant_irq_enabled(PIN_RTC_INT,   GPIO_IRQ_LEVEL_LOW,  false);
    gpio_set_dormant_irq_enabled(PIN_SNOOZE,    GPIO_IRQ_LEVEL_HIGH, false);
    gpio_set_dormant_irq_enabled(PIN_BTN_ENTER, GPIO_IRQ_LEVEL_LOW,  false);
    gpio_acknowledge_irq(PIN_RTC_INT,   GPIO_IRQ_LEVEL_LOW);
    gpio_acknowledge_irq(PIN_SNOOZE,    GPIO_IRQ_LEVEL_HIGH);
    gpio_acknowledge_irq(PIN_BTN_ENTER, GPIO_IRQ_LEVEL_LOW);

    watchdog_hw->scratch[0] = reason;
    watchdog_reboot(0, 0, 0);

    while (true) {
        tight_loop_contents();
    }
}


void app_redraw_now(void) {
#if DISPLAY_MODE_GDEY042T81
    rtc_datetime_t std_dt = {0};
    if (!rtc_read(&std_dt)) {
        return;
    }
    rtc_datetime_t local_dt = {0};
    rtc_apply_us_dst(&std_dt, &local_dt);

    float batt_pct = 0.0f;
    uint8_t batt_tile = 0;
    bool chrg = false;
    read_battery(&batt_pct, &batt_tile, &chrg);

    const Quote *q = s_last_quote
        ? s_last_quote
        : pick_quote_for_minute((uint16_t)(local_dt.hour * 60 + local_dt.min));
    s_last_quote = q;

    epd_init();
    render_quote(&local_dt, batt_pct, batt_tile, q);
    epd_update();
    epd_deep_sleep();
#endif
}

int main(void) {
    stdio_init_all();

    if (serial_is_usb_host_active()) {
        sleep_ms(3000); // add some delay to allow the usb serial connection to catch up
        serial_printf("Feather RP2040 ThinkInk Quote Clock booted.\n");
        serial_flush();
    }    

    gpio_init(PIN_CHRG);    gpio_set_dir(PIN_CHRG, GPIO_IN);
    gpio_init(PIN_RTC_INT); gpio_set_dir(PIN_RTC_INT, GPIO_IN); gpio_pull_up(PIN_RTC_INT);
    gpio_init(PIN_SNOOZE);  gpio_set_dir(PIN_SNOOZE, GPIO_IN);  gpio_pull_down(PIN_SNOOZE);

    i2c_init(I2C_PORT, 400 * 1000);
    gpio_set_function(PIN_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PIN_SDA);
    gpio_pull_up(PIN_SCL);

    adc_init();
    adc_gpio_init(PIN_BATT_ADC);

    if (config_store_load()) {
        serial_printf("Loaded config: alarm %s %02u:%02u (%u loops, song %u, vol %u%%), bday %04u-%02u-%02u\n",
              g_config.alarm_enabled ? "ON" : "OFF", g_config.alarm_hour, g_config.alarm_min,
              g_config.alarm_loops, g_config.alarm_song, g_config.alarm_volume,
              g_config.bday_year, g_config.bday_month, g_config.bday_day);
    } else {
        serial_printf("No valid flash config found; using defaults.\n");
    }
    serial_flush();

    serial_cli_ctx_t cli_ctx = {
        .read_battery = read_battery,
    };

    buttons_init();
    
    s_last_wake_reason = watchdog_hw->scratch[0];
    bool start_in_menu = (s_last_wake_reason == WAKE_REASON_MENU);
    watchdog_hw->scratch[0] = WAKE_REASON_COLD;

    if (s_last_wake_reason == WAKE_REASON_COLD && serial_is_usb_host_active()) {
        s_last_wake_reason = WAKE_REASON_USB;
    }

    if (serial_is_usb_host_active()) {
        serial_printf("Wake source: %s\n", app_wake_reason_str());
        serial_flush();
    }

    while (true) {
        rtc_clear_alarm();

        rtc_datetime_t std_dt = {0};
        if (!rtc_read(&std_dt)) {
            serial_printf("ERROR: Failed to read DS3231 over i2c1!\n");
            serial_flush();
            sleep_ms(2000);
            continue;
        }

        rtc_datetime_t local_dt = {0};
        bool dst_active = rtc_apply_us_dst(&std_dt, &local_dt);
        serial_printf("Time: %04d-%02d-%02d %02d:%02d:%02d (%s, RTC=%02d:%02d:%02d ST, %.1f F)\n",
                      local_dt.year, local_dt.mon, local_dt.mday,
                      local_dt.hour, local_dt.min, local_dt.sec,
                      dst_active ? "DST" : "ST",
                      std_dt.hour, std_dt.min, std_dt.sec,
                      local_dt.temp_f);
        serial_flush();

        float batt_pct = 0.0f;
        uint8_t batt_tile = 0;
        bool chrg = false;
        read_battery(&batt_pct, &batt_tile, &chrg);

        const Quote *current_quote = pick_quote_for_minute((uint16_t)(local_dt.hour * 60 + local_dt.min));
        s_last_quote = current_quote;

        uint32_t today = pack_date(&local_dt);
        bool is_alarm_time = false;

        if (start_in_menu) {
            start_in_menu = false;
            menu_open();
        } else {
            epd_init();
            render_quote(&local_dt, batt_pct, batt_tile, current_quote);
                        
            is_alarm_time = g_config.alarm_enabled &&
                            (local_dt.hour == g_config.alarm_hour) &&
                            (local_dt.min  == g_config.alarm_min)  &&
                            (watchdog_hw->scratch[1] != today);

            epd_update();
            epd_deep_sleep();
        }        

        if (is_alarm_time) {
            watchdog_hw->scratch[1] = today; // Silence for the rest of today
            alarm_audio_play(g_config.alarm_loops, g_config.alarm_song, g_config.alarm_volume);
            while (alarm_audio_is_playing()) {
                watchdog_update();
                if (gpio_get(PIN_SNOOZE) || buttons_poll() != BTN_NONE) {
                    alarm_audio_stop();
                    break;
                }
                sleep_ms(5);
            }
        }

        arm_or_clear_alarm(&local_dt);

        // --- Unified Interactive Loop (USB + Menu + 15s inactivity timer) ---
        serial_cli_session_begin(current_quote, &cli_ctx);
        absolute_time_t idle_deadline = make_timeout_time_ms(MENU_IDLE_MS);
        bool usb_lost = !serial_is_usb_host_active();
        absolute_time_t usb_lost_deadline = usb_lost ? make_timeout_time_ms(0) : nil_time;
        bool redraw_needed = false;

        while (true) {
            watchdog_update();

            // 1. Poll USB serial
            if (serial_cli_poll_step()) {
                redraw_needed = true;
                break;
            }

            // Track USB presence independently with 500ms disconnect debounce
            if (serial_is_usb_host_active()) {
                usb_lost = false;
            } else if (!usb_lost) {
                usb_lost = true;
                usb_lost_deadline = make_timeout_time_ms(500);
            }
            bool usb_active = !usb_lost || !time_reached(usb_lost_deadline);

            // 2. Poll buttons & menu
            btn_event_t ev = buttons_poll();
            if (ev != BTN_NONE) {
                serial_flush();
                idle_deadline = make_timeout_time_ms(MENU_IDLE_MS); // reset 15s timer on any press
                if (!menu_is_open()) {
                    if (ev == BTN_ENTER) {
                        s_last_wake_reason = WAKE_REASON_MENU;
                        menu_open();
                    }
                } else if (menu_handle_event(ev)) {
                    redraw_needed = true; // Save / Cancel / Back closed the menu
                    break;
                }
            }

            // 3. Hardware wake triggers (RTC alarm or Snooze)
            if (!gpio_get(PIN_RTC_INT) || gpio_get(PIN_SNOOZE)) {
                s_last_wake_reason = !gpio_get(PIN_RTC_INT) ? WAKE_REASON_RTC : WAKE_REASON_SNOOZE;
                if (menu_is_open()) menu_cancel();
                redraw_needed = true;
                break;
            }

            // 4. 15s inactivity timeout: cancel unsaved menu changes & redraw last quote before sleep
            if (!usb_active && time_reached(idle_deadline)) {
                if (menu_is_open()) {
                    menu_cancel();
                    epd_init();
                    render_quote(&local_dt, batt_pct, batt_tile, current_quote);
                    epd_update();
                    epd_deep_sleep();
                }
                break; // Proceed to dormant sleep
            }

            sleep_us(200);
        }

        if (redraw_needed) {
            continue;
        }

        enter_dormant_sleep_and_reboot();
    }
}