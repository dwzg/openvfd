# Firmware notes

## Design

- ESP8266 NONOS SDK 3.0.6 with a plain Makefile. The SDK provides WiFi, lwIP, SNTP and the
  bootloader; GPIO, PT6315, I²C, RTC and the tube supply PWM are own register-level drivers.
- Pure logic (time zone, RTC register conversion, SHA-256/HMAC) builds on the host as well and
  is tested there against Python's standard library: `make test`.

| File | Purpose |
|---|---|
| `user_main.c` | startup, partition table, display loop, buttons |
| `config.h` | compile-time configuration and setting defaults |
| `settings.c` | runtime settings in flash (two sectors, A/B with CRC) |
| `httpd.c`, `http_util.c` | configuration page |
| `policy.c` | night window, brightness hysteresis, tube on/off decision |
| `supply.c` | tube supply PWM and on/off sequence |
| `pt6315.c`, `face.c` | VFD driver, clock face rendering (segment map) |
| `net.c` | WiFi station and SNTP |
| `tz.c` | UTC to local time, EU daylight saving rule |
| `i2c.c`, `rtc.c` | RX-8025T |
| `ota.c`, `sha256.c` | authenticated over-the-air updates |
| `rollback.c` | trial boot after an update, switch back on failure |

## Time

SNTP provides UTC; until it answers, the RTC does. The RTC holds UTC and is set from SNTP at
the first sync and every 6 hours, exactly at the second boundary. Local time (Europe/Berlin,
CET/CEST) is computed in `tz.c`. Without a valid time the face shows only the numerals and a
blinking dot.

## Configuration page

`http://openvfd/` shows the status (time and source, tube, brightness, WiFi signal, firmware
slot, uptime) and the settings: night hours, wake duration, brightness (automatic or fixed),
sensor curve, seconds hand. Saved settings live in flash at 0xF9000/0xFA000, written
alternately with a sequence number and CRC-32, so a power cut while saving keeps the previous
values. Defaults come from `config.h`.

There is no login: on a home network the worst a stranger could do there is change the night
hours. The security boundary is the signed OTA update. A per-boot token in the form stops
other websites from submitting it through the browser (CSRF); after a restart of the clock,
reload the page before saving.

## Display and buttons

| Control | Day | Night (default 00:00–06:00) |
|---|---|---|
| — | tube on | tube off |
| Key1 | tube off / on | show the time for 30 s (press again to end early) |
| Key2 | seconds hand off / on | same |

A Key1 toggle by day lasts until the next night start or end. The seconds-hand setting is
saved like the other settings. Brightness follows the light sensor (averaged over about
1.6 s, stock curve `adc / 50`, with hysteresis so it does not flicker between two levels).

## Tube supply

The PWM comes from the FRC1 hardware timer: one non-maskable interrupt per 40 µs period. The
handler raises GPIO9, waits on the timer's own counter, and lowers it again before it returns,
so the pin never stays high outside the handler, whatever the rest of the firmware does.

The handler adds a fixed overhead to the wait, measured with a multimeter on GPIO9 and the
firmware's own statistics (agreeing within 1 %). The wait loop advances in steps of about
18 ticks, so the stock 250 ticks (3.125 µs) are not reachable; the firmware uses 242 ticks,
3 % below stock.

## Flash layout

1 MB, two application slots for over-the-air updates:

| Address | Content |
|---|---|
| 0x00000 | Espressif bootloader v1.7 (from the SDK) |
| 0x01000 | slot 1, up to 0x6A000 bytes |
| 0x81000 | slot 2, up to 0x6A000 bytes |
| 0xF8000 | OTA trial record |
| 0xF9000, 0xFA000 | settings (A/B) |
| 0xFB000 | RF calibration |
| 0xFC000 | PHY init data |
| 0xFD000–0xFFFFF | SDK system parameters, including the bootloader's slot selection |

Both slots hold the same code, linked for their address (`build/user1.bin`, `build/user2.bin`).

## Updates over WiFi

`make ota` connects to TCP port 8266, receives a random nonce and sends the image for the slot
that is not running, signed with HMAC-SHA256 over the nonce, the target slot, the length and
the image. The key (`src/ota_key.h`) is generated on the first build and never leaves the
machine except inside the firmware image.

The clock switches slots only after the MAC matches and a read-back of the written flash
reproduces the same hash; any failure leaves the running firmware untouched. Protocol details
are in [ota.h](../firmware/src/ota.h).

A new firmware runs on trial: it confirms itself after 2 minutes with WiFi. One that crashes,
hangs or never gets there is switched back to the previous slot after 3 starts, and while a
trial runs further updates are refused. Details and test results:
[ota-rollback.md](ota-rollback.md).

## Serial flashing

Any 3.3 V USB-UART adapter works. A Raspberry Pi Pico running
[debugprobe](https://github.com/raspberrypi/debugprobe) (`debugprobe_on_pico.uf2`) is a good one:

| Pico pin | Clock header pin |
|---|---|
| 6 (GP4, UART TX) | 4 (ESP RX) |
| 7 (GP5, UART RX) | 5 (ESP TX) |
| 3 (GND) | 2 (GND) |

Two quirks, both handled by the Makefile:

- debugprobe forwards data only while DTR is set, and esptool's reset sequence clears it:
  use `--before no-reset`.
- The esptool flasher stub stays at the last baud rate after a call, but the next call connects
  at 115200. Flash in a single esptool call, or power-cycle the clock in between.

After flashing, power-cycle the clock without Key2 to start the firmware.

## Stock firmware

The original firmware is an Arduino ESP8266 sketch: NTP time without RTC write-back, a web
configuration page, a scheduled night-off, and brightness from the LDR. `tools/backup-stock.sh`
dumps the whole flash (twice, compared); restore a dump with

```sh
.venv/bin/esptool --port /dev/ttyACM0 --before no-reset write-flash 0 backup/stock.bin
```

`tools/re/` holds the scripts used to analyze it in Ghidra: `mkelf.py` wraps a flash dump into
an ELF with the right memory map, `segmap.py` derives the segment map from a port of the stock
render function.
