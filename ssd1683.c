#include "ssd1683.h"
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"

// Exact Feather RP2040 ThinkInk pins
#define EPD_SPI_PORT spi0
#define PIN_EPD_SCK  22
#define PIN_EPD_MOSI 23
#define PIN_EPD_CS   19
#define PIN_EPD_DC   18
#define PIN_EPD_RST  17
#define PIN_EPD_BUSY 16

static uint8_t prev_bw_buf[EPD_BUF_LEN];
static uint8_t bw_buf[EPD_BUF_LEN];  // 1 = White, 0 = Black (or Red on 3-color)
static uint8_t red_buf[EPD_BUF_LEN]; // 1 = Accent (Red on 3-color / Gray on GDEY042T81), 0 = normal B/W

static int  dma_tx_chan    = -1;
static bool hw_initialized = false;

#if DISPLAY_MODE_GDEY042T81
// 233-byte SSD1683 4-gray LUT for GDEY042T81
// Bytes 0..226: 0x32 LUT | 227: 0x3F (EOPT) | 228: 0x03 (VGH) | 229..231: 0x04 (VSH1/VSH2/VSL) | 232: 0x2C (VCOM)
static const uint8_t GDEY042T81_LUT_4GRAY[233] = {
    // Group 0 (42 bytes)
    0x01, 0x03, 0x08, 0x05, 0x02, 0x01, 0x01,
    0x01, 0x06, 0x01, 0x06, 0x01, 0x01, 0x01,
    0x01, 0x08, 0x03, 0x02, 0x04, 0x01, 0x01,
    0x01, 0x04, 0x04, 0x02, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,

    // Group 1 (42 bytes)
    0x01, 0x03, 0x08, 0x05, 0x02, 0x01, 0x01,
    0x01, 0x46, 0x01, 0x86, 0x01, 0x01, 0x01,
    0x01, 0x48, 0x03, 0x82, 0x84, 0x01, 0x01,
    0x01, 0x84, 0x84, 0x82, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,

    // Group 2 (42 bytes)
    0x01, 0x03, 0x08, 0x85, 0x02, 0x01, 0x01,
    0x01, 0x46, 0x01, 0x86, 0x01, 0x01, 0x01,
    0x01, 0x48, 0x83, 0x82, 0x04, 0x01, 0x01,
    0x01, 0x04, 0x04, 0x02, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,

    // Group 3 (42 bytes)
    0x01, 0x83, 0x08, 0x85, 0x02, 0x01, 0x01,
    0x01, 0x46, 0x01, 0x86, 0x01, 0x01, 0x01,
    0x01, 0x48, 0x83, 0x02, 0x04, 0x01, 0x01,
    0x01, 0x04, 0x04, 0x02, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,

    // Group 4 (42 bytes)
    0x01, 0x83, 0x88, 0x85, 0x02, 0x01, 0x01,
    0x01, 0x46, 0x01, 0x86, 0x01, 0x01, 0x01,
    0x01, 0x48, 0x03, 0x42, 0x04, 0x01, 0x01,
    0x01, 0x04, 0x04, 0x42, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,

    // Reserved + Frame Rate / Repeat (17 bytes)
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00,

    // Tail registers (6 bytes: EOPT, VGH, VSH1, VSH2, VSL, VCOM)
    0x22, 0x17, 0x41, 0xA8, 0x32, 0x3C
};
#endif

static void epd_wait_busy(void) {
    while (gpio_get(PIN_EPD_BUSY)) {
        watchdog_update();
        tight_loop_contents();
    }
}

static void epd_cmd(uint8_t cmd) {
    gpio_put(PIN_EPD_DC, 0);
    gpio_put(PIN_EPD_CS, 0);
    spi_write_blocking(EPD_SPI_PORT, &cmd, 1);
    gpio_put(PIN_EPD_CS, 1);
}

static void epd_data(const uint8_t *data, size_t len) {
    gpio_put(PIN_EPD_DC, 1);
    gpio_put(PIN_EPD_CS, 0);
    if (len >= 64 && dma_tx_chan >= 0) {
        dma_channel_config c = dma_channel_get_default_config(dma_tx_chan);
        channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
        channel_config_set_dreq(&c, spi_get_dreq(EPD_SPI_PORT, true));
        channel_config_set_read_increment(&c, true);
        channel_config_set_write_increment(&c, false);
        dma_channel_configure(dma_tx_chan, &c, &spi_get_hw(EPD_SPI_PORT)->dr, data, len, true);
        dma_channel_wait_for_finish_blocking(dma_tx_chan);
        while (spi_is_busy(EPD_SPI_PORT)) tight_loop_contents();
    } else {
        spi_write_blocking(EPD_SPI_PORT, data, len);
    }
    gpio_put(PIN_EPD_CS, 1);
}

static void epd_data_byte(uint8_t b) {
    epd_data(&b, 1);
}

static void epd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    uint8_t x_win[2] = { (uint8_t)(x0 / 8), (uint8_t)(x1 / 8) };
    epd_cmd(0x44);
    epd_data(x_win, 2);

    uint8_t y_win[4] = {
        (uint8_t)(y0 & 0xFF), (uint8_t)(y0 >> 8),
        (uint8_t)(y1 & 0xFF), (uint8_t)(y1 >> 8)
    };
    epd_cmd(0x45);
    epd_data(y_win, 4);

    epd_cmd(0x4E);
    epd_data_byte((uint8_t)(x0 / 8));

    uint8_t y_cnt[2] = { (uint8_t)(y0 & 0xFF), (uint8_t)(y0 >> 8) };
    epd_cmd(0x4F);
    epd_data(y_cnt, 2);
}

#if DISPLAY_MODE_GDEY042T81
static void ssd1683_load_lut_233(const uint8_t lut[233]) {
    epd_cmd(0x32);
    epd_data(lut, 227);      // Bytes 0..226: LUTC + color LUTs + FR + XON

    epd_cmd(0x3F);
    epd_data_byte(lut[227]); // EOPT

    epd_cmd(0x03);
    epd_data_byte(lut[228]); // VGH

    epd_cmd(0x04);
    epd_data(&lut[229], 3);  // VSH1, VSH2, VSL

    epd_cmd(0x2C);
    epd_data_byte(lut[232]); // VCOM
}
#endif

void epd_init(void) {
    if (!hw_initialized) {
        spi_init(EPD_SPI_PORT, 10 * 1000 * 1000); // 10 MHz (~12 ms per 15 KB plane)
        gpio_set_function(PIN_EPD_SCK, GPIO_FUNC_SPI);
        gpio_set_function(PIN_EPD_MOSI, GPIO_FUNC_SPI);

        gpio_init(PIN_EPD_CS);   gpio_set_dir(PIN_EPD_CS, GPIO_OUT);   gpio_put(PIN_EPD_CS, 1);
        gpio_init(PIN_EPD_DC);   gpio_set_dir(PIN_EPD_DC, GPIO_OUT);
        gpio_init(PIN_EPD_RST);  gpio_set_dir(PIN_EPD_RST, GPIO_OUT);
        gpio_init(PIN_EPD_BUSY); gpio_set_dir(PIN_EPD_BUSY, GPIO_IN);

        dma_tx_chan = dma_claim_unused_channel(true);
        hw_initialized = true;
    }

    // Hardware reset (also wakes controller out of deep sleep)
    gpio_put(PIN_EPD_RST, 0);
    sleep_ms(10);
    gpio_put(PIN_EPD_RST, 1);
    sleep_ms(10);
    epd_wait_busy();

    epd_cmd(0x12); // Software reset
    epd_wait_busy();

    // Driver output control: 300 gates (0x012B = 299)
    epd_cmd(0x01);
    uint8_t drv[3] = { 0x2B, 0x01, 0x00 };
    epd_data(drv, 3);

    epd_cmd(0x11); // Data entry mode: X inc, Y inc
    epd_data_byte(0x03);

    epd_cmd(0x3C); // Border waveform: white
    epd_data_byte(0x05);

    epd_cmd(0x21); // Display update control 1: normal BW & RED RAM
    uint8_t ctrl1[2] = { 0x00, 0x00 };
    epd_data(ctrl1, 2);

    epd_cmd(0x18); // Internal temperature sensor
    epd_data_byte(0x80);

    epd_set_window(0, 0, EPD_WIDTH - 1, EPD_HEIGHT - 1);
    epd_clear_buffers(EPD_COLOR_WHITE);
}

void epd_clear_buffers(epd_color_t color) {
    memset(bw_buf,  (color == EPD_COLOR_WHITE) ? 0xFF : 0x00, EPD_BUF_LEN);
    memset(red_buf, (color == EPD_COLOR_RED)   ? 0xFF : 0x00, EPD_BUF_LEN);
}

void epd_draw_pixel(int x, int y, epd_color_t color) {
    if (x < 0 || x >= EPD_WIDTH || y < 0 || y >= EPD_HEIGHT) return;
    size_t idx = ((size_t)y * (EPD_WIDTH / 8)) + (size_t)(x >> 3);
    uint8_t mask = (uint8_t)(0x80 >> (x & 7));

#if !DISPLAY_MODE_GDEY042T81
    if (color == EPD_COLOR_BLACK) {
        bw_buf[idx]  &= ~mask; // BW = 0
        red_buf[idx] &= ~mask; // R  = 0
    } else if (color == EPD_COLOR_RED) {
        bw_buf[idx]  &= ~mask; // BW = 0
        red_buf[idx] |= mask;  // R  = 1 (native red accent)
    } else {
        bw_buf[idx]  |= mask;  // BW = 1
        red_buf[idx] &= ~mask; // R  = 0
    }
#else
    if (color == EPD_COLOR_BLACK) {
        bw_buf[idx]  &= ~mask; // BW = 0
        red_buf[idx] &= ~mask; // R  = 0
    } else if (color == EPD_COLOR_RED) {
        bw_buf[idx]  |= mask;  // BW = 1
        red_buf[idx] |= mask;  // R  = 1 (gray accent)
    } else {
        bw_buf[idx]  |= mask;  // BW = 1
        red_buf[idx] &= ~mask; // R  = 0
    }
#endif
}

void epd_clear_screen_full(void) {
    epd_cmd(0x3C);
    epd_data_byte(0x05); // White border

    epd_cmd(0x21);
    uint8_t ctrl1[2] = { 0x00, 0x00 };
    epd_data(ctrl1, 2);

    // Pass 1: Drive all pixels from WHITE (0x26=0xFF) -> BLACK (0x24=0x00)
    epd_set_window(0, 0, EPD_WIDTH - 1, EPD_HEIGHT - 1);
    memset(bw_buf, 0xFF, EPD_BUF_LEN);
    epd_cmd(0x26); epd_data(bw_buf, EPD_BUF_LEN);
    memset(bw_buf, 0x00, EPD_BUF_LEN);
    epd_cmd(0x24); epd_data(bw_buf, EPD_BUF_LEN);
    epd_cmd(0x22); epd_data_byte(0xFF); // Mode 2 (B/W)
    epd_cmd(0x20);
    epd_wait_busy();

    // Pass 2: Drive all pixels from BLACK (0x26=0x00) -> WHITE (0x24=0xFF)
    epd_set_window(0, 0, EPD_WIDTH - 1, EPD_HEIGHT - 1);
    memset(bw_buf, 0x00, EPD_BUF_LEN);
    epd_cmd(0x26); epd_data(bw_buf, EPD_BUF_LEN);
    memset(bw_buf, 0xFF, EPD_BUF_LEN);
    epd_cmd(0x24); epd_data(bw_buf, EPD_BUF_LEN);
    epd_cmd(0x22); epd_data_byte(0xFF); // Mode 2 (B/W)
    epd_cmd(0x20);
    epd_wait_busy();
}

void epd_update(void) {
    epd_set_window(0, 0, EPD_WIDTH - 1, EPD_HEIGHT - 1);

    epd_cmd(0x21);
    uint8_t ctrl1[2] = { 0x00, 0x00 };
    epd_data(ctrl1, 2);

#if !DISPLAY_MODE_GDEY042T81
    // Original 3-color display: ZJY400300-042CABMFGN-R (SSD1683)
    // Always full 3-color factory OTP refresh (red accent)
    epd_cmd(0x3C);
    epd_data_byte(0x05); // White border

    epd_cmd(0x24);
    epd_data(bw_buf, EPD_BUF_LEN);
    epd_cmd(0x26);
    epd_data(red_buf, EPD_BUF_LEN);

    epd_cmd(0x22);
    epd_data_byte(0xF7); // Full factory 3-color OTP refresh
#else
    // New B/W 4-gray display: GDEY042T81 (SSD1683)
    // Single-pass native 4-gray refresh (gray accent)
    epd_cmd(0x3C);
    epd_data_byte(0x03); // high-Z

    ssd1683_load_lut_233(GDEY042T81_LUT_4GRAY);

    // 2-bit gray mapping per pixel (0x24 = BW RAM, 0x26 = RED RAM):
    //   Black  (bw=0, red=0) -> 0x24=0, 0x26=0
    //   Accent (bw=1, red=1) -> 0x24=1, 0x26=0  (Dark Gray)
    //   White  (bw=1, red=0) -> 0x24=1, 0x26=1
    epd_cmd(0x24);
    epd_data(bw_buf, EPD_BUF_LEN);

    for (size_t i = 0; i < EPD_BUF_LEN; i++) {
        prev_bw_buf[i] = (uint8_t)(bw_buf[i] & ~red_buf[i]);
    }
    epd_cmd(0x26);
    epd_data(prev_bw_buf, EPD_BUF_LEN);

    epd_cmd(0x22);
    epd_data_byte(0xCF); // Execute custom 4-gray LUT in Display Mode 1

    memcpy(prev_bw_buf, bw_buf, EPD_BUF_LEN); // save for partial updates
#endif

    epd_cmd(0x20); // Master activation
    epd_wait_busy();
}

void epd_deep_sleep(void) {
    epd_cmd(0x10);
    epd_data_byte(0x01); // Deep sleep mode 1 (retains RAM)
    sleep_ms(10);        // Allow SSD1683 to latch deep sleep before parking SPI
}

void epd_power_down_pins(void) {
    if (hw_initialized) {
        spi_deinit(EPD_SPI_PORT);
        hw_initialized = false;
    }

    const uint high_pins[2] = { PIN_EPD_CS, PIN_EPD_RST };
    for (int i = 0; i < 2; i++) {
        gpio_set_function(high_pins[i], GPIO_FUNC_SIO);
        gpio_set_dir(high_pins[i], GPIO_OUT);
        gpio_put(high_pins[i], 1);
        gpio_disable_pulls(high_pins[i]);
    }

    const uint low_pins[3] = { PIN_EPD_SCK, PIN_EPD_MOSI, PIN_EPD_DC };
    for (int i = 0; i < 3; i++) {
        gpio_set_function(low_pins[i], GPIO_FUNC_SIO);
        gpio_set_dir(low_pins[i], GPIO_OUT);
        gpio_put(low_pins[i], 0);
        gpio_disable_pulls(low_pins[i]);
    }

    gpio_set_function(PIN_EPD_BUSY, GPIO_FUNC_SIO);
    gpio_set_dir(PIN_EPD_BUSY, GPIO_IN);
    gpio_disable_pulls(PIN_EPD_BUSY);
}

void epd_update_partial(void) {
#if DISPLAY_MODE_GDEY042T81
    epd_set_window(0, 0, EPD_WIDTH - 1, EPD_HEIGHT - 1);

    epd_cmd(0x3C);
    epd_data_byte(0x80); // Border follows during partial

    epd_cmd(0x21);
    uint8_t ctrl1[2] = { 0x00, 0x00 };
    epd_data(ctrl1, 2);

    // Explicitly tell SSD1683 what the OLD frame was (0x26) and NEW frame is (0x24)
    epd_cmd(0x26);
    epd_data(prev_bw_buf, EPD_BUF_LEN);

    epd_cmd(0x24);
    epd_data(bw_buf, EPD_BUF_LEN);

    epd_cmd(0x22);
    epd_data_byte(0xFF); // Partial B/W update
    epd_cmd(0x20);
    epd_wait_busy();

    // Update saved baseline for the next button press
    memcpy(prev_bw_buf, bw_buf, EPD_BUF_LEN);
#else
    epd_update();
#endif
}
