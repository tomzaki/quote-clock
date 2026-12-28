#pragma once

#include "hardware/i2c.h"

// Exact Feather RP2040 ThinkInk pins
#define I2C_PORT         i2c1
#define PIN_SDA          2
#define PIN_SCL          3
#define DS3231_ADDR      0x68

#define PIN_BATT_ADC     26 // A0 = ADC0
#define PIN_CHRG         11 // D11
#define PIN_RTC_INT      12 // D12 (Active-Low from DS3231 INT/SQW)
#define PIN_SNOOZE       13 // D13 (Active-High button; also onboard red LED)

#define PIN_BUZZ_MEL     5  // D5  -> PWM2 B
#define PIN_BUZZ_C1      6  // D6  -> PWM3 A
#define PIN_BUZZ_C2      9  // D9  -> PWM4 B
#define PIN_BUZZ_C3      10 // D10 -> PWM5 A

#define PIN_BTN_BACK     27 // A1  = Back  Button
#define PIN_BTN_UP       28 // A2  = Up    Button
#define PIN_BTN_DOWN     29 // A3  = Down  Button
#define PIN_BTN_ENTER    24 // D24 = Enter Button

#define ENABLE_US_DST    1  // 1 = automatic US DST (2nd Sun Mar -> 1st Sun Nov)