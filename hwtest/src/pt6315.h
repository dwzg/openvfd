// Minimal bit-banged driver for the PT6315 VFD controller in 12 grid × 16 segment mode.
#pragma once
#include <Arduino.h>

class PT6315 {
public:
    static constexpr uint8_t GRIDS = 12;

    PT6315(uint8_t clk, uint8_t stb, uint8_t din) : clk_(clk), stb_(stb), din_(din) {}

    void begin(uint8_t brightness);
    // brightness 0..7, on = display on/off (the controller keeps its RAM either way)
    void display(bool on, uint8_t brightness);
    // Send 12 grids of 16 segment bits each (bit n = segment SGn+1).
    void write(const uint16_t grids[GRIDS]);

private:
    void command(uint8_t cmd);
    void shiftOut8(uint8_t value);

    uint8_t clk_, stb_, din_;
};
