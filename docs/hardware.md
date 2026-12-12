# Hardware notes

AliExpress VFD "analog" clock. VFD tube on the back of the PCB, all components on the front.

## Parts

| Ref | Part | Notes |
|---|---|---|
| — | ESP-12H (ESP8285MOD) | ESP8285N08: 1 MB embedded flash (ID 5e/3214), DOUT, 40 MHz, 26 MHz crystal |
| — | PT6315 (LQFP-44) | VFD controller, 3-wire serial (CLK/DIN/STB, DOUT), 4–12 grids, 8 dimming steps, key scan, 4 LED outputs |
| — | Epson RX-8025T | I²C RTC, temperature compensated, CR1220 backup |
| R11 | LDR | likely on ADC (A0) |
| U5 | STK17 3.3 | 3.3 V LDO |
| — | "1208" SOIC-8 + 2× 10 µH | HV / filament supply, not identified |
| — | 2 tactile buttons | Key2 (next to PT6315) = GPIO0 |
| — | USB-C | power only (no USB-UART chip) |

## Programming header (J5, top left, pin 1 = square pad)

| Pin | Signal | Connect to USB-UART adapter |
|---|---|---|
| 1 | 5V | adapter 5V **only if** USB-C is unplugged |
| 2 | GND | GND |
| 3 | RST | (optional) |
| 4 | ESP RX | adapter TX |
| 5 | ESP TX | adapter RX |
| 6 | GPIO0 | (optional, Key2 does the same) |

Adapter logic level must be 3.3 V.

Preferred adapter: Raspberry Pi Pico W running `debugprobe_on_pico.uf2` (raspberrypi/debugprobe
v2.3.1), 3.3 V logic, shows up as `/dev/ttyACM0`:

| Pico pin | Signal | Clock header |
|---|---|---|
| 6 (GP4) | UART1 TX | 4 (ESP RX) |
| 7 (GP5) | UART1 RX | 5 (ESP TX) |
| 3 / 8 (GND) | GND | 2 (GND) |

Fallback adapter: black CH341A MiniProgrammer, jumper on 2–3 (UART, `1a86:5523`).
Its TXD idles at **5 V** (measured), so it goes through a divider:
CH341A TXD → 1 kΩ → ESP RX, ESP RX → 2 kΩ → GND (≈3.3 V).
CH341A RXD ← ESP TX directly.

Bootloader: hold Key2, pulse RST to GND (or power-cycle), release Key2.

## GPIO map

"RE" = static analysis of the stock firmware (Ghidra, see `tools/re/`). "HW" = confirmed on the
clock with the test firmware in `hwtest/` (2026-12-12).

| GPIO | Function | Source |
|---|---|---|
| 0 | Key2, active low (boot strap, input at runtime) | continuity + RE + HW |
| 1 | UART TX | continuity |
| 2 | Key1, active low | RE + HW |
| 3 | UART RX | continuity |
| 4 | I²C SCL, RX-8025T at 0x32 | RE + HW |
| 5 | I²C SDA, RX-8025T at 0x32 | RE + HW |
| 9 | PWM 25 kHz, duty 20/255 — tube supply, most likely filament (see below); ESP-12H bottom pad 3 | RE + HW |
| 10 | output, high = on — tube supply | RE + HW |
| 12 | PT6315 CLK (data latched on rising edge) | RE + HW |
| 13 | PT6315 STB (active low) | RE + HW |
| 14 | PT6315 DIN (LSB first) | RE + HW |
| 15 | output, set high once at init (purpose unknown, test firmware copies it) | RE + HW |
| A0 | LDR: brightness = min(adc / 50, 7) (read 204 indoors) | RE + HW |

PT6315 DOUT is not read by the stock firmware.

## Stock firmware behaviour (RE)

- PT6315 init: `0x08` (mode: 12 grids × 16 segments), `0x40` (write, auto-increment),
  clear, then `0x88 | level` (display on, brightness 0–7).
- Refresh: STB low, `0xc0` (address 0), 12 × 24 bits (16 used per grid), STB high.
- Tube power at boot (`setup`): `GPIO10 = 1`, then `analogWriteFreq(25000)`, `analogWrite(9, 20)`.
  Wake by button: `analogWrite(9, 20)`, 500 ms, `GPIO10 = 1`. Off: `GPIO10 = 0`, 500 ms, PWM off.
  The test firmware uses the wake order; it works (HW). What GPIO9/10 switch is still unknown.
- Scheduled night-off: display off at (off-hour − 1):59:59, on at on-hour:00:00.
- Buttons: 100 ms debounce, action on release; any key turns the display back on.
- Segment mapping is computed (bit shuffle over two 60-bit masks, `FUN_40205174`), not a table.
- Arduino ESP8266 core 3.x (analogWriteRange default 255), NONOS SDK 2.2.2-dev(38a443e).

## Stock firmware

Backed up 2026-12-12 to `backup/stock.bin` (not in git, may contain WiFi credentials).
SHA-256 `ac9485e5a335e82b772c9f3d6afaf24cb1a87ebf16ded924e3e75df24778c912`.
Arduino ESP8266 core (eboot at 0x4010f000), web config page with NTP server selection,
plus leftover strings of Espressif AT firmware.

Restore: bootloader mode, then
`.venv/bin/esptool --port /dev/ttyACM0 --before no-reset write-flash 0 backup/stock.bin`

## Segment map (RE, `tools/re/segmap.py`, table in `docs/segmap.json`)

Derived from a literal Python port of the stock render function `FUN_402053f4`, probed one bit
at a time. Confirmed on the tube (HW): position 0 = 12 o'clock, clockwise, hands correct. Grids G1..G12 = PT6315 address 0..11 (3 bytes each,
16 segments used).

Position p = 0..59 (minute value; 0 = 12 o'clock, clockwise). Each position has two segments:
**outer** (lit for minute and second hand) and **inner** (lit for hour, minute and second hand),
so the hour hand is short and minute/second hands are long. `inner segment = outer segment + 7`.

```
q = (p - 3) mod 60;  k = q / 10;  j = q % 10
E = G(2k+1)   O = G(2k+2)   prev = G(2k) (G12 for k = 0)   next = G(2k+3) (G1 for k = 5)

j : 0          1    2    3    4          5          6    7    8    9
    prev,E .2  E.8  E.7  E.6  E,O .5     E,O .4     O.8  O.7  O.6  O,next .3
```

Boundary positions (j = 0, 4, 5, 9) are lit in both adjacent grids. HW: the spike lies mostly
under one grid; the other bit alone lights it faintly. Set both for even brightness.

Other bits:
- seg 1 in all 12 grids: the numerals 1–12 (HW)
- G1 seg 0: the dot between 12 and 1 (HW); stock uses it as status flag (`param_4`)
- seg 0 in G2..G12: not connected (HW)
- The small dashes and the rectangles along the top and bottom edge stay dark with every bit on:
  not reachable in 12 × 16 mode (HW).

Hour hand position: `round((h % 12) * 5 + m * 5 / 60 + s * 5 / 3600) % 60`.
Seconds hand is optional (setting at `0x3ffe85c8`, default on).

## RTC state

The RX-8025T held 2020-06-04 ~21:00 (weekday bit consistent) on 2026-12-12: it runs from the
CR1220, but the stock firmware never wrote NTP time back to it.

Own firmware (`firmware/src/rtc.c`, bit-banged I²C): the RTC holds **UTC**. It is read at boot
and shown until SNTP answers; SNTP time is written at the first sync and every 6 h after,
at the SNTP second edge. Measured 2026-12-12:

- First read: 2020-06-04 23:16:06 UTC (rejected: before 2026), then set.
- A write restarts the RTC's sub-second divider: the next second followed 1046 / 1047 ms after
  the write (50 ms poll granularity), so the RTC is in phase with SNTP within ~50 ms.
- Power cut ~10 s: time shown immediately from the RTC, 0 s off when SNTP answered 6 s later.

## Tube supply PWM (own firmware, `firmware/src/supply.c`)

Measured 2026-12-12 on ESP-12H bottom row pad 3 (antenna up, counted from the left) against
header pin 2, with GPIO10 low:

| Wait loop | Self-measured high time | Meter, frequency | Meter, DC |
|---|---|---|---|
| 250 ticks, no compensation | 296 ticks (3.70 µs) | 25.00 kHz | 0.30 V |
| 204 ticks (overhead 46) | 242 ticks (3.03 µs) | 25.00 kHz | 0.2527 V |
| 212 ticks (overhead 38) | 260 ticks (3.25 µs) | — | — |

Target: 250 ticks = 3.125 µs = 0.258 V. The self-measurement agrees with the meter within ~1 %.
The wait loop has ~18-tick steps; the firmware uses 242 ticks (−3 %, cooler side).

First light with the own firmware on 2026-12-12: tube supply on/off in stock order works, the
display fades out on switch-off (GPIO10 first, PWM 500 ms later).

Why GPIO9 is most likely the filament: 5 V at 20/255 gives 1.4 V RMS, a typical small-VFD
filament voltage, while a boost converter at 7.8 % duty would only reach ~5.4 V; and the stock
wake sequence (PWM, 500 ms, then GPIO10) is the usual "heat filament, then high voltage" order.
Not measured. A pin stuck high would put 5 V DC on the filament, hence the one-NMI design that
always ends the pulse inside the handler.

## Own firmware: flash layout and updates

| Address | Content |
|---|---|
| 0x00000 | Espressif bootloader v1.7 (SDK `bin/boot_v1.7.bin`) |
| 0x01000 | slot 1, 0x6A000 bytes (`build/user1.bin`, esptool V2 image) |
| 0x81000 | slot 2, 0x6A000 bytes (`build/user2.bin`, same code linked for this slot) |
| 0xFB000 | RF calibration |
| 0xFC000 | PHY init data (`esp_init_data_default_v08.bin`) |
| 0xFD000–0xFFFFF | SDK system parameters, including the bootloader's slot selection |

`make ota` updates over WiFi (TCP 8266, HMAC-SHA256 with a per-session nonce, see
`firmware/src/ota.h`). Tested 2026-12-12: slot 1 → 2 → 1 in ~6 s each, a wrong key is rejected
with the running firmware unchanged. `make flash` (serial) writes bootloader and slot 1 and
blanks the system parameters, so the bootloader starts slot 1 again. No automatic rollback:
an image that fails to boot needs the serial path.
