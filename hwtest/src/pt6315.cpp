#include "pt6315.h"

namespace {
constexpr uint8_t CMD_MODE_12x16 = 0x08;    // display mode: 12 grids, 16 segments
constexpr uint8_t CMD_DATA_WRITE = 0x40;    // data setting: write display RAM, auto increment
constexpr uint8_t CMD_ADDRESS = 0xC0;       // address setting, | address
constexpr uint8_t CMD_DISPLAY = 0x80;       // display control, | 0x08 on | brightness 0..7
constexpr uint8_t DISPLAY_ON = 0x08;
}  // namespace

void PT6315::shiftOut8(uint8_t value) {
    // LSB first, data latched on the rising edge of CLK.
    for (uint8_t i = 0; i < 8; i++) {
        digitalWrite(din_, value & 1);
        digitalWrite(clk_, LOW);
        delayMicroseconds(1);
        digitalWrite(clk_, HIGH);
        delayMicroseconds(1);
        value >>= 1;
    }
}

void PT6315::command(uint8_t cmd) {
    digitalWrite(stb_, LOW);
    delayMicroseconds(1);
    shiftOut8(cmd);
    digitalWrite(stb_, HIGH);
    delayMicroseconds(1);
}

void PT6315::begin(uint8_t brightness) {
    pinMode(clk_, OUTPUT);
    pinMode(stb_, OUTPUT);
    pinMode(din_, OUTPUT);
    digitalWrite(clk_, HIGH);
    digitalWrite(stb_, HIGH);

    command(CMD_MODE_12x16);
    command(CMD_DATA_WRITE);
    const uint16_t blank[GRIDS] = {};
    write(blank);
    display(true, brightness);
}

void PT6315::display(bool on, uint8_t brightness) {
    command(CMD_DISPLAY | (on ? DISPLAY_ON : 0) | (brightness & 7));
}

void PT6315::write(const uint16_t grids[GRIDS]) {
    digitalWrite(stb_, LOW);
    delayMicroseconds(1);
    shiftOut8(CMD_ADDRESS | 0);
    for (uint8_t g = 0; g < GRIDS; g++) {
        shiftOut8(grids[g] & 0xFF);
        shiftOut8(grids[g] >> 8);
        shiftOut8(0);               // segments 17..24, unused in 12x16 mode
    }
    digitalWrite(stb_, HIGH);
    delayMicroseconds(1);
}
