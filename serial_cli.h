#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "generated_headers/quotes.h"

typedef struct {
    void (*read_battery)(float *out_pct, uint8_t *out_tile, bool *out_chrg);
} serial_cli_ctx_t;

bool serial_is_usb_host_active(void);
void serial_printf(const char *fmt, ...);
void serial_flush(void);
void serial_send_quote(const Quote *q);

// Call once when entering an interactive session (after waking/drawing)
void serial_cli_session_begin(const Quote *current_quote, const serial_cli_ctx_t *ctx);

// Non-blocking poll; returns true if a command triggered a screen refresh
bool serial_cli_poll_step(void);

// Redraws the display immediately on B/W (GDEY042T81) panels only
void app_redraw_now(void);

const char *app_wake_reason_str(void);