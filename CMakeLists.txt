# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD adafruit_feather_rp2040 CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(quote_clock C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

option(AAA_DISPLAY_MODE_GDEY042T81 "Build for B/W fast-refresh GDEY042T81 display" ON)

# Add executable. Default name is the project name, version 0.1
add_executable(quote_clock
    main.c
    config_store.c
    rtc_ds3231.c
    songs/song_registry.c
    alarm_audio.c
    quote_render.c
    serial_cli.c
    ssd1683.c
    epd_gfx.c
    buttons.c
    menu.c
    stdio_usb_descriptors.c
)

pico_set_program_name(quote_clock "quote_clock")
pico_set_program_version(quote_clock "0.2")

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(quote_clock 0)
pico_enable_stdio_usb(quote_clock 1)

# Add the standard library to the build
target_link_libraries(quote_clock
        pico_stdlib
        pico_rand
        hardware_spi
        hardware_dma
        hardware_i2c
        hardware_adc
        hardware_pwm
        hardware_gpio
        hardware_sync
        hardware_clocks
        hardware_pll
        hardware_xosc
        hardware_watchdog
        hardware_irq
        hardware_flash
)

# Add the standard include files to the build
target_include_directories(quote_clock PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/generated_headers
)

target_compile_definitions(quote_clock PRIVATE
    PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS=0
    DISPLAY_MODE_GDEY042T81=$<IF:$<BOOL:${AAA_DISPLAY_MODE_GDEY042T81}>,1,0>
)

pico_add_extra_outputs(quote_clock)
