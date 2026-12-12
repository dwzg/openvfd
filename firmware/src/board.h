// Pin map of the clock, verified on hardware (docs/hardware.md).
#pragma once

#define PIN_KEY2        0    // active low, boot strap
#define PIN_KEY1        2    // active low, boot strap
#define PIN_SCL         4    // RX-8025T
#define PIN_SDA         5    // RX-8025T
#define PIN_SUPPLY_PWM  9    // tube supply, 25 kHz PWM, duty 20/255 (stock values)
#define PIN_SUPPLY_EN   10   // tube supply enable
#define PIN_VFD_CLK     12
#define PIN_VFD_STB     13
#define PIN_VFD_DIN     14
#define PIN_VFD_EN      15   // set high by stock firmware at PT6315 init

#define RTC_ADDR        0x32 // Epson RX-8025T, 7-bit
