# Hardware reference

A VFD "analog" clock sold on AliExpress: a round VFD tube with 60 positions in two rings
(hands) and the numerals 1–12, driven by an ESP8285 module. The tube sits on the back of the
PCB, all components on the front. Power comes from USB-C (power only, no USB data).

Everything below was derived by static analysis of the stock firmware and confirmed on the
clock, unless marked otherwise.

## Components

| Part | Function |
|---|---|
| ESP-12H module (ESP8285N08) | MCU with 1 MB embedded flash (DOUT, 40 MHz), 26 MHz crystal |
| Princeton PT6315 | VFD controller, 3-wire serial, 12 grids × 16 segments, 8 brightness steps |
| Epson RX-8025T | I²C real-time clock, temperature compensated, CR1220 backup cell |
| LDR (R11) | ambient light, on the ADC |
| STK17 3.3 (U5) | 3.3 V regulator |
| "1208" SOIC-8 + 2 × 10 µH | tube supply (filament and high voltage), not identified |
| Key1, Key2 | push buttons; Key2 is the one next to the PT6315 |

## GPIO map

| GPIO | Function |
|---|---|
| 0 | Key2, active low; boot strap (held low at reset = serial bootloader) |
| 1, 3 | UART0 TX, RX (programming header) |
| 2 | Key1, active low |
| 4, 5 | I²C SCL, SDA: RX-8025T at address 0x32 |
| 9 | tube supply PWM, 25 kHz, duty 20/255 |
| 10 | tube supply enable, active high |
| 12, 13, 14 | PT6315 CLK, STB (active low), DIN |
| 15 | set high before the PT6315 is initialized (purpose unknown) |
| A0 | LDR |

GPIO9 and GPIO10 are not on the programming header. GPIO9 is the third pad from the left in
the module's bottom row (antenna up).

## Programming header

J5, top left, pin 1 = square pad. Logic level 3.3 V.

| Pin | Signal |
|---|---|
| 1 | 5 V (connect only when USB-C is unplugged) |
| 2 | GND |
| 3 | RST |
| 4 | ESP RX |
| 5 | ESP TX |
| 6 | GPIO0 |

Serial bootloader: hold Key2, power-cycle the clock, release Key2. Adapter notes are in
[firmware.md](firmware.md#serial-flashing).

## VFD: PT6315

- Bus: LSB first, data latched on the rising CLK edge, STB low for the duration of a command.
- Init: `0x08` (display mode: 12 grids × 16 segments), `0x40` (write data, auto-increment),
  `0x88 | level` (display on, brightness 0–7).
- Frame: `0xC0` (address 0), then 3 bytes per grid G1..G12; 16 segment bits used per grid.

### Segment map

Position `p = 0..59` counts clockwise from 12 o'clock. Each position has an **outer** and an
**inner** segment: hour hand = inner only, minute and second hands = inner + outer.
The inner segment is always the outer segment + 7.

```
q = (p − 3) mod 60;   k = q / 10;   j = q mod 10
E = G(2k+1)   O = G(2k+2)   prev = G(2k), or G12 for k = 0   next = G(2k+3), or G1 for k = 5

j        0          1     2     3     4          5          6     7     8     9
outer    prev,E .2  E.8   E.7   E.6   E,O .5     E,O .4     O.8   O.7   O.6   O,next .3
```

Positions with two grids listed (`j` = 0, 4, 5, 9) lie between two grids: set the bit in both,
otherwise the segment is dim. The full table is in [segmap.json](segmap.json).

Other bits:

| Bit | Element |
|---|---|
| segment 1 in all grids | numerals 1–12 |
| G1 segment 0 | dot between 12 and 1 |
| segment 0 in G2–G12 | not connected |

The small dashes and the rectangles along the edges stay dark with all bits set; they are not
reachable in 12 × 16 mode.

## Tube supply

The stock firmware drives GPIO9 with 25 kHz PWM at duty 20/255 (7.8 %) and switches GPIO10.

| Action | Sequence |
|---|---|
| On | PWM on, 500 ms, GPIO10 high |
| Off | GPIO10 low, 500 ms, PWM off (the display fades out) |

Most likely GPIO9 drives the filament (5 V × √(20/255) ≈ 1.4 V RMS) and GPIO10 enables the
high voltage. This is inferred from the duty cycle and the order, not measured. A GPIO9 stuck
high would put 5 V DC on the filament; the firmware is built so that this cannot happen (see
[firmware.md](firmware.md#tube-supply)).

## RTC: RX-8025T

Registers 0x00–0x06 hold seconds to year in BCD (weekday one-hot, bit 0 = Sunday). Flag register
0x0E bit 1 (VLF) marks the time invalid after the oscillator stopped. Writing the time restarts
the RTC's sub-second counter, so a write at a second boundary keeps the RTC in phase.

The clock arrived with the RTC running but about six years behind: the stock firmware never set
it from NTP.

## Light sensor

The LDR is read on the ADC (0–1023); higher means brighter. Readings seen indoors: about
80–480. The stock firmware sets brightness = min(adc / 50, 7).
