// openVFD hardware test firmware.
//
// Verifies the facts extracted from the stock firmware (docs/hardware.md): tube supply sequence,
// PT6315 pins and commands, segment map, buttons, light sensor and RTC.
//
// Key1 (GPIO2): next test.  Key2 (GPIO0): pause/resume.
// Serial 115200: n = next test, p = pause, 0..7 = brightness, o / O = tube supply off / on,
//                r = read RTC and light sensor, ? = help.
#include <Arduino.h>
#include <Wire.h>

#include "board.h"
#include "face.h"
#include "pt6315.h"

using namespace board;

namespace {

PT6315 vfd(PIN_VFD_CLK, PIN_VFD_STB, PIN_VFD_DIN);
face::Frame frame;

enum class Test : uint8_t { All, Outer, Inner, Raw, Clock, Sweep, Count };
const char *const TEST_NAMES[] = {"all segments", "outer ring walk", "inner ring walk",
                                  "raw bit walk", "clock (RTC)", "hand sweep"};

Test test = Test::All;
bool paused = false;
bool supplyOn = false;
uint8_t brightness = 7;
uint32_t step = 0;
uint32_t lastStep = 0;

// ---- tube supply (stock sequence: PWM, 500 ms, enable; off in reverse) ----

void supply(bool on) {
    if (on == supplyOn) return;
    if (on) {
        analogWriteRange(SUPPLY_PWM_RANGE);
        analogWriteFreq(SUPPLY_PWM_FREQ);
        analogWrite(PIN_SUPPLY_PWM, SUPPLY_PWM_DUTY);
        delay(500);
        digitalWrite(PIN_SUPPLY_EN, HIGH);
    } else {
        digitalWrite(PIN_SUPPLY_EN, LOW);
        delay(500);
        analogWrite(PIN_SUPPLY_PWM, 0);
        digitalWrite(PIN_SUPPLY_PWM, LOW);
    }
    supplyOn = on;
    Serial.printf("tube supply %s\n", on ? "on" : "off");
}

// ---- RTC (Epson RX-8025T): read only, never written by this firmware ----

uint8_t bcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

bool readRtc(int &h, int &m, int &s) {
    Wire.beginTransmission(RTC_ADDR);
    Wire.write(0x00);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(RTC_ADDR, static_cast<uint8_t>(7)) != 7) return false;
    uint8_t r[7];
    for (auto &b : r) b = Wire.read();
    s = bcd(r[0] & 0x7F);
    m = bcd(r[1] & 0x7F);
    h = bcd(r[2] & 0x3F);
    Serial.printf("RTC: 20%02u-%02u-%02u %02u:%02u:%02u (weekday bits 0x%02x)\n", bcd(r[6]),
                  bcd(r[5] & 0x1F), bcd(r[4] & 0x3F), h, m, s, r[3]);
    return h < 24 && m < 60 && s < 60;
}

void i2cScan() {
    Serial.print("I2C scan (SDA=5, SCL=4):");
    uint8_t found = 0;
    for (uint8_t a = 1; a < 127; a++) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) {
            Serial.printf(" 0x%02x", a);
            found++;
        }
    }
    Serial.println(found ? "" : " nothing");
}

void report() {
    int h, m, s;
    if (!readRtc(h, m, s)) Serial.println("RTC: no valid answer at 0x32");
    Serial.printf("light sensor (A0): %d -> stock brightness %d\n", analogRead(A0),
                  min(analogRead(A0) / 50, 7));
}

// ---- tests ----

void selectTest(Test t) {
    test = t;
    step = 0;
    lastStep = 0;
    Serial.printf("\n== test %u: %s\n", static_cast<unsigned>(t), TEST_NAMES[static_cast<int>(t)]);
}

uint32_t interval() {
    switch (test) {
        case Test::Outer:
        case Test::Inner: return 400;
        case Test::Raw: return 1000;
        case Test::Sweep: return 80;
        default: return 1000;
    }
}

void runStep() {
    face::clear(frame);
    switch (test) {
        case Test::All:
            for (auto &g : frame) g = 0xFFFF;
            if (step == 0) Serial.println("every bit of every grid on");
            break;
        case Test::Outer:
        case Test::Inner: {
            const int p = step % 60;
            face::setPos(frame, p, test == Test::Outer ? face::Ring::Outer : face::Ring::Inner);
            Serial.printf("pos %2d\n", p);
            break;
        }
        case Test::Raw: {
            const uint8_t g = (step / 16) % PT6315::GRIDS, s = step % 16;
            frame[g] = 1u << s;
            Serial.printf("G%u seg %u\n", g + 1, s);
            break;
        }
        case Test::Clock: {
            int h, m, sec;
            if (!readRtc(h, m, sec)) {   // fall back to a fixed demo time that advances
                const uint32_t t = 10 * 3600 + 8 * 60 + 30 + millis() / 1000;
                h = t / 3600 % 24, m = t / 60 % 60, sec = t % 60;
            }
            face::clock(frame, h, m, sec, true);
            break;
        }
        case Test::Sweep: {
            const int minutes = step % 720;
            face::clock(frame, minutes / 60, minutes % 60, 0, false);
            break;
        }
        default: break;
    }
    vfd.write(frame);
    step++;
}

// ---- input ----

struct Key {
    uint8_t pin;
    bool down = false;
    uint32_t since = 0;
    bool pressed() {   // true once per press, 50 ms debounce
        const bool now = digitalRead(pin) == LOW;
        if (now != down && millis() - since > 50) {
            down = now;
            since = millis();
            return now;
        }
        return false;
    }
};
Key key1{PIN_KEY1}, key2{PIN_KEY2};

void help() {
    Serial.println("Key1: next test   Key2: pause");
    Serial.println("serial: n next  p pause  0-7 brightness  o/O supply  r report  s<seg> g<grid> b<grid>,<seg>  ? help");
}

// Manual frames: s<seg> = segment in all grids, g<grid> = whole grid (1..12),
// b<grid>,<seg> = single bit. Pauses the running test.
void manualFrame(char cmd) {
    const long a = Serial.parseInt();
    long b = 0;
    if (cmd == 'b') b = Serial.parseInt();
    face::clear(frame);
    if (cmd == 's' && a >= 0 && a < 16) {
        for (auto &g : frame) g = 1u << a;
        Serial.printf("manual: segment %ld in all grids\n", a);
    } else if (cmd == 'g' && a >= 1 && a <= 12) {
        frame[a - 1] = 0xFFFF;
        Serial.printf("manual: all segments of G%ld\n", a);
    } else if (cmd == 'b' && a >= 1 && a <= 12 && b >= 0 && b < 16) {
        frame[a - 1] = 1u << b;
        Serial.printf("manual: G%ld seg %ld\n", a, b);
    } else {
        Serial.println("manual: bad arguments");
        return;
    }
    paused = true;
    vfd.write(frame);
}

void handleSerial() {
    while (Serial.available()) {
        const char c = Serial.read();
        if (c == 's' || c == 'g' || c == 'b') manualFrame(c);
        else if (c == 'n') selectTest(static_cast<Test>((static_cast<int>(test) + 1) % static_cast<int>(Test::Count)));
        else if (c == 'p') Serial.println((paused = !paused) ? "paused" : "running");
        else if (c >= '0' && c <= '7') {
            brightness = c - '0';
            vfd.display(true, brightness);
            Serial.printf("brightness %u\n", brightness);
        } else if (c == 'o') supply(false);
        else if (c == 'O') supply(true);
        else if (c == 'r') report();
        else if (c == '?') help();
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.printf("\n\nopenVFD hardware test, reset reason: %s\n", ESP.getResetReason().c_str());

    pinMode(PIN_KEY1, INPUT_PULLUP);
    pinMode(PIN_KEY2, INPUT_PULLUP);
    pinMode(PIN_SUPPLY_EN, OUTPUT);
    digitalWrite(PIN_SUPPLY_EN, LOW);
    pinMode(PIN_SUPPLY_PWM, OUTPUT);
    digitalWrite(PIN_SUPPLY_PWM, LOW);

    // Stock order: GPIO15 high, then PT6315 init (mode, data setting, clear, display on).
    pinMode(PIN_VFD_EN, OUTPUT);
    digitalWrite(PIN_VFD_EN, HIGH);
    vfd.begin(brightness);

    Wire.begin(PIN_SDA, PIN_SCL);
    i2cScan();
    report();

    supply(true);
    help();
    selectTest(Test::All);
}

void loop() {
    handleSerial();
    if (key1.pressed()) selectTest(static_cast<Test>((static_cast<int>(test) + 1) % static_cast<int>(Test::Count)));
    if (key2.pressed()) Serial.println((paused = !paused) ? "paused" : "running");

    if (!paused && (lastStep == 0 || millis() - lastStep >= interval())) {
        lastStep = millis();
        runStep();
    }
    delay(5);
}
