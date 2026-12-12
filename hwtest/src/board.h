// Pin map of the clock, from static analysis of the stock firmware (docs/hardware.md).
#pragma once
#include <Arduino.h>

namespace board {

constexpr uint8_t PIN_KEY2 = 0;   // active low, also boot strap
constexpr uint8_t PIN_KEY1 = 2;   // active low, also boot strap
constexpr uint8_t PIN_SCL = 4;    // RX-8025T
constexpr uint8_t PIN_SDA = 5;    // RX-8025T
constexpr uint8_t PIN_SUPPLY_PWM = 9;     // tube supply, 25 kHz PWM
constexpr uint8_t PIN_SUPPLY_EN = 10;     // tube supply enable
constexpr uint8_t PIN_VFD_CLK = 12;
constexpr uint8_t PIN_VFD_STB = 13;
constexpr uint8_t PIN_VFD_DIN = 14;
constexpr uint8_t PIN_VFD_EN = 15;        // set high once by stock firmware at PT6315 init

// Stock values for the tube supply. Do not raise the duty: we do not know yet whether GPIO9
// drives the filament or the boost converter, and both can be damaged by too much.
constexpr uint32_t SUPPLY_PWM_FREQ = 25000;
constexpr uint32_t SUPPLY_PWM_RANGE = 255;
constexpr uint32_t SUPPLY_PWM_DUTY = 20;

constexpr uint8_t RTC_ADDR = 0x32;        // Epson RX-8025T, 7-bit address

}  // namespace board
