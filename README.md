# Quote Clock

A low-power e-ink alarm clock powered by an **Adafruit Feather RP2040 ThinkInk**, a **DS3231 RTC**, and a **400×300 SSD1683 e-ink display**. It displays a literary quote that mentions and highlights the current time of day (highlighted in red for B/W/R panels or gray on B/W panels).

Includes a zero-install web-based **Companion Interface** for syncing time, managing daily alarms, previewing alarm melodies & birthday messages, and viewing live battery and temperature readouts directly from a Chromium-based browser.

## Features

* **Literary Timekeeping:** Picks a quote matching the current minute of the day with the time phrase highlighted in the accent color. Whole-word-only smart truncation ensures the time phrase is always visible.

* **Dual Display Support:**

  * **3-Color (B/W/R):** `ZJY400300-042CABMFGN-R` (native red accent, factory OTP refresh).

  * **B/W 4-Gray (Fast):** `GDEY042T81` (custom 233-byte 4-gray LUT with partial updates for snappy menus and live previews).

* **4-Voice Chiptune Alarm:** PWM-driven polyphonic tracker supporting 4 simultaneous channels (melody + 3 chords), per-voice volume, and staccato gaps.

* **Ultra-Low-Power Dormant Sleep:** Halts XOSC and powers down external peripherals between updates. Wakes via DS3231 `INT/SQW`, the Snooze button, or the Menu (`ENTER`) button.

* **On-Device Settings Menu:** 4-button modal UI (`BACK`, `UP`, `DOWN`, `ENTER`) to configure date, time, alarm, loops, volume, song, and birthday with a 15-second inactivity auto-cancel. Requires fast partial updates so currently only works with B/W display.

* **Automatic US DST:** Stores Standard Time in the DS3231 and automatically applies US Daylight Saving Time rules (2nd Sunday of March to 1st Sunday of November) for both display and alarm arming.

* **Persistent Flash Storage:** Saves configuration in a CRC-16 protected 256-byte flash record (`CFG2`).

* **Birthday Reminders:** Displays a custom accent-colored message on the configured month and day.

* **Web Companion Interface:** Hosted static site (`quote-clock/`) using the Web Serial API (115200 baud) with a live pixel-accurate simulated e-ink canvas, expandable lightbox, alarm audio test, birthday message test, and a built-in **Preview Mode** for testing without hardware.

## Hardware & Wiring

Target board: **Adafruit Feather RP2040 ThinkInk**

| Peripheral | Signal | RP2040 GPIO / Pin | Notes | 
| ----- | ----- | ----- | ----- | 
| **DS3231 RTC** | `SDA` | `GP2` (`i2c1`) | 400 kHz I²C, addr `0x68` | 
|  | `SCL` | `GP3` (`i2c1`) |  | 
|  | `INT/SQW` | `GP12` (`D12`) | Active-low wake interrupt | 
| **Battery / Power** | `VBAT ADC` | `GP26` (`A0` / `ADC0`) | Voltage divider reading | 
|  | `CHRG` | `GP11` (`D11`) | Charge status input | 
| **Buzzers (PWM)** | Melody | `GP5` (`D5`) | PWM2 B | 
|  | Chord 1 | `GP6` (`D6`) | PWM3 A | 
|  | Chord 2 | `GP9` (`D9`) | PWM4 B | 
|  | Chord 3 | `GP10` (`D10`) | PWM5 A | 
| **Buttons** | Snooze | `GP13` (`D13`) | Active-high (onboard red LED) | 
|  | Back | `GP27` (`A1`) | Active-low, internal pull-up | 
|  | Up | `GP28` (`A2`) | Active-low, internal pull-up | 
|  | Down | `GP29` (`A3`) | Active-low, internal pull-up | 
|  | Enter / Menu | `GP24` (`D24`) | Active-low, internal pull-up, wake trigger | 
| **E-Ink (SSD1683)** | `SCK` / `MOSI` | `GP22` / `GP23` (`spi0`) | 10 MHz SPI + DMA | 
|  | `CS` / `DC` | `GP19` / `GP18` |  | 
|  | `RST` / `BUSY` | `GP17` / `GP16` |  | 

## Project Structure

```
quote_clock/
├── CMakeLists.txt
├── main.c                  # Boot flow, battery ADC, dormant sleep, unified event loop
├── board_pins.h            # Pin definitions and ENABLE_US_DST flag
├── config_store.{c,h}      # CRC-16 protected RP2040 flash persistence
├── rtc_ds3231.{c,h}        # DS3231 I²C driver, US DST math, alarm arming
├── alarm_audio.{c,h}       # 4-voice PWM tracker playback engine
├── quote_render.{c,h}      # Quote selection, header/footer layout, birthday preview
├── epd_gfx.{c,h}           # Bitmap font rendering, word-wrap, dithering, primitives
├── ssd1683.{c,h}           # SSD1683 SPI/DMA driver (B/W/R and 4-gray LUT)
├── buttons.{c,h}           # Debounced 4-button polling
├── menu.{c,h}              # On-device settings modal UI
├── serial_cli.{c,h}        # Non-blocking TinyUSB CDC command interface
├── songs/
│   ├── song_types.h        # tracker_row_t and song_t definitions
│   ├── song_registry.{c,h} # Registered alarm tracks
│   └── ...                 # Individual song headers and notes.h
├── generated_headers/      # Generated quotes, Creep2 font, battery sprite assets
└── quote-clock/            # Web Serial companion app
    ├── index.html
    ├── styles.css
    ├── app.js              # UI state, shared FIFO serial queue, event wiring
    ├── serial_protocol.js  # Serial parsing, polling, Preview Mode simulation
    ├── epd_renderer.js     # Pixel-accurate 400×300 canvas renderer
    └── time_utils.js       # DST conversion, word formatting, command builders

```

## Building the Firmware

### Prerequisites

* [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk) (`2.3.1` configured in `CMakeLists.txt`)

* CMake `3.13+` and ARM GCC toolchain (`15_2_Rel1` or compatible)

* Generated headers placed in `generated_headers/` (`quotes.h`, `font_creep2.h`, `battery_sprite.h`)

### Compile

```
mkdir build && cd build

# Default: B/W fast-refresh GDEY042T81 display
cmake ..
cmake --build .

# Optional: Build for 3-color B/W/R ZJY400300-042CABMFGN-R display
cmake -DAAA_DISPLAY_MODE_GDEY042T81=OFF ..
cmake --build .

```

Hold **BOOTSEL** on the Feather RP2040, connect via USB, and copy `build/quote_clock.uf2` onto the `RPI-RP2` drive.

### Configuration Flags

* `AAA_DISPLAY_MODE_GDEY042T81` (CMake option, default `ON`): Switches between the fast-refresh B/W 4-gray panel (`1`) and the 3-color B/W/R panel (`0`).

* `ENABLE_US_DST` (`board_pins.h`, default `1`): Enable or disable automatic US Daylight Saving Time conversion.

## Web Companion Interface

The companion interface lives in `quote-clock/` and communicates over USB CDC at **115200 baud** using the Web Serial API (Chrome, Edge, or Opera).

1. Serve `quote-clock/` locally (or host it on GitHub Pages):

   ```
   cd quote-clock
   python3 -m http.server 8000
   
   ```

2. Open `http://localhost:8000` in a Chromium-based browser.

3. Plug in the clock via USB (tap **Snooze** to wake it if asleep) and click **Connect Clock**.

4. No hardware attached? Click **Try Preview Mode** to explore the full UI and simulated serial log.

## Serial CLI Reference

Commands are newline-terminated (`\n` or `\r`) at `115200` baud.

| Command | Description | 
| ----- | ----- | 
| `TYYYY-MM-DD HH:MM:SS W` | Sync DS3231 Standard Time (`W` = `1`..`7`, Mon..Sun) and refresh display | 
| `A?` | Query alarm status, local time, and next DS3231 trigger | 
| `AHH:MM` | Set daily alarm time (local 24-hour format) | 
| `AON` / `AOFF` | Enable or disable the daily alarm | 
| `AP [<song> [<vol>]]` | Preview alarm song (1 loop); omit args to use saved config | 
| `AS` | Stop alarm audio playback | 
| `L?` / `L <1-10>` | Get or set alarm loop count | 
| `V?` / `V <0-100>` | Get or set master alarm volume (%) | 
| `SL?` | List available alarm songs | 
| `S?` / `S <idx>` | Get or set alarm song index | 
| `B?` / `BYYYY-MM-DD` / `BMM-DD` | Get or set birthday date | 
| `M?` / `M <msg>` | Get or set birthday message (max 96 chars, no `|`) | 
| `BP [<msg>]` | Preview birthday message on screen; omit `<msg>` to clear preview | 
| `Q?` | Return the currently displayed quote (`Q:first|highlight|last|title|author`) | 
| `K?` | Read DS3231 temperature (°F) | 
| `P?` | Read battery percentage | 
| `D?` | Query display mode (`BW` or `BWR`) | 
| `W?` | Query last wake reason (`RTC`, `SNOOZE`, `MENU`, `USB`, `COLD`) | 
| `C` | Run a full black/white/white screen clear cycle | 

## License

This project is licensed under the MIT License - see the \[LICENSE\](LICENSE) file for details.
