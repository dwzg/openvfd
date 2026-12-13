# Firmware

## Structure

ESP8266 NONOS SDK 3.0.6 with a plain Makefile. The SDK provides WiFi, lwIP and the
bootloader; GPIO, PT6315, I²C, RTC and the tube supply PWM are register-level drivers.

| File | Purpose |
|---|---|
| `user_main.c` | startup, partition table, display loop, buttons |
| `config.h` | compile-time configuration and setting defaults |
| `settings.c` | settings in flash |
| `httpd.c`, `http_util.c` | configuration page |
| `policy.c` | night window, brightness hysteresis, tube on/off decision |
| `supply.c` | tube supply PWM and on/off sequence |
| `pt6315.c`, `face.c` | VFD driver, clock face rendering |
| `net.c` | WiFi station |
| `timesync.c`, `rtc_clock.c` | NTP client, setting and reading the RTC; fraction of the second |
| `ntpd.c`, `ntp.c` | NTP server; packets and time arithmetic |
| `tz.c`, `tz_zones.c` | UTC to local time from a POSIX TZ rule; list of named zones |
| `i2c.c`, `rtc.c` | RX-8025T |
| `ota.c`, `sha256.c` | signed over-the-air updates |
| `rollback.c` | trial start after an update, switch back on failure |

Code without hardware access (time zones, NTP packets, RTC register conversion and
interpolation, SHA-256/HMAC, settings records, request parsing, display policy, rollback
decisions) also builds on the host. `make test` runs it against vectors generated with
Python's standard library; GitHub Actions does the same on every push.

## Time

The RTC is the clock's only time source. It holds UTC and is set from NTP once an hour. Display
and NTP server read only the RTC, so the time is right at power-up and stays right without a
network (RX-8025T: ±3.8 ppm, about 0.3 s per day, plus aging).

The RTC tells only whole seconds. `rtc_clock.c` adds the fraction: it reads the RTC once a second
close to the expected second boundary, which narrows down where that boundary lies on the
ESP8266's microsecond counter, and interpolates in between. A few seconds after the start this is
known to a few milliseconds.

`timesync.c` asks `pool.ntp.org` (or `NTP_SERVER` in `secrets.h`) once an hour. The answer,
corrected by half the round trip, is written to the RTC at the start of the next second, because
a write restarts the RTC's second. Answers that took more than 1 s are ignored. Without an answer
the clock tries again after 5 s, doubling up to 5 minutes. The SDK's own SNTP client is not used:
it drops the fraction of the second.

The second of the last sync is stored in unused RTC registers and survives a power cut. If the
RTC does not answer, the time goes on from the last sync with the ESP8266's counter. Without a
valid time the face shows only the numerals and a blinking dot.

Local time comes from a POSIX TZ rule such as `CET-1CEST,M3.5.0,M10.5.0/3` (Europe/Berlin, the
default). The configuration page offers 79 named zones and a field for any other rule. The
named zones are in `src/tz_zones.h`, generated from the system tz database (the last line of
each zone file); `make test` checks each of them against Python's `zoneinfo` for 2027–2037.
After a tz database update with rule changes:

    python3 -I test/gen_tz_zones.py header > src/tz_zones.h

### NTP server

Off by default; switched on the configuration page. The clock then answers NTP clients on UDP
port 123, also without an internet connection, for example for devices without their own RTC:

| State | Stratum | Error bound (root dispersion) |
|---|---|---|
| synced in the last 3 hours | upstream + 1 | upstream's, plus 10 ppm since the sync |
| older sync, or restarted since | 10 | the same; after a restart plus 0.5 s |
| no sync known, or bound over 16 s (about 18 days) | not synchronized | — |

Clients use the bound to drop the clock during a long outage; chrony, for example, stops at 3 s
by default. Measured over WiFi, the clock was 3 to 6 ms off a PC synchronized over the internet,
also after a restart without NTP; single answers can be 100 ms off when WiFi delays a packet.

The answers are not authenticated, so this is for the home network only. They are as long as the
request, so the clock is no amplifier.

## Display and buttons

| Control | Day | Night (default 00:00–06:00) |
|---|---|---|
| — | tube on | tube off |
| Key1 | tube off / on | show the time for 30 s (press again to end early) |
| Key2 | seconds hand off / on | same |

A Key1 toggle by day lasts until the next night start or end. Brightness follows the light
sensor (averaged over 1.6 s, level = `adc / 50` by default, with hysteresis), or is fixed.

## Configuration page

`http://openvfd/` shows the time, tube state, brightness, WiFi signal, last time
sync, firmware slot and uptime, and holds the settings: time zone, night hours, wake duration,
brightness, sensor curve, seconds hand, NTP server. Defaults come from `config.h`.

Settings are stored in two flash sectors (0xF9000, 0xFA000), written alternately with a
sequence number and CRC-32; a power cut while saving keeps the previous values.

The page has no login; on a home network it holds nothing worth protecting. A per-boot token
in the form stops other websites from submitting it through the browser. After a restart of
the clock, reload the page before saving.

## Tube supply

FRC1 produces the 25 kHz PWM on GPIO9 with one non-maskable interrupt per 40 µs period. The
handler raises the pin, waits on the timer's counter, and lowers it before it returns, so the
pin never stays high outside the handler, whatever the rest of the firmware does. The high
time is 242 timer ticks (3.03 µs), 3 % below the stock 250: the wait loop advances in steps of
about 18 ticks.

## Flash layout

| Address | Content |
|---|---|
| 0x00000 | Espressif bootloader v1.7 (from the SDK) |
| 0x01000 | slot 1, up to 0x6A000 bytes |
| 0x81000 | slot 2, up to 0x6A000 bytes |
| 0xF8000 | update trial record |
| 0xF9000, 0xFA000 | settings |
| 0xFB000 | RF calibration |
| 0xFC000 | PHY init data |
| 0xFD000–0xFFFFF | SDK system parameters, including the bootloader's slot selection |

Both slots hold the same code, linked for their address (`build/user1.bin`, `build/user2.bin`).

## Updates over WiFi

`make ota` connects to TCP port 8266, receives a random nonce and sends the image for the slot
that is not running, signed with HMAC-SHA256 over the nonce, the target slot, the length and
the image. The key, `src/ota_key.h`, is generated on the first build. The clock switches slots
only if the signature matches and a read-back of the written flash gives the same hash; any
failure leaves the running firmware untouched. Protocol: [ota.h](../firmware/src/ota.h).

### Rollback

A new firmware starts on trial. Before switching, the old firmware writes a trial record
(previous slot, trial slot) to 0xF8000. The first call in `user_init` counts the start in that
record, one flash bit per start, so the count survives resets and power cuts.

- After 2 minutes with WiFi the new firmware confirms itself and deletes the record.
- Without confirmation after 10 minutes it restarts itself.
- After 3 starts without confirmation the clock switches back to the previous slot.
- While a trial runs, further updates are refused.

This catches crashes, hangs (watchdog resets) and a firmware that runs but never reaches the
network. It does not catch an image that fails before `user_init`.

Deliberately broken images for testing: `make ota FAULT=crash|hang|noconfirm` builds into its
own directory and shortens the restart time to 60 s.

## Serial flashing

Any 3.3 V USB-UART adapter works, for example a Raspberry Pi Pico running
[debugprobe](https://github.com/raspberrypi/debugprobe) (`debugprobe_on_pico.uf2`):

| Pico pin | Clock header pin |
|---|---|
| 6 (GP4, UART TX) | 4 (ESP RX) |
| 7 (GP5, UART RX) | 5 (ESP TX) |
| 3 (GND) | 2 (GND) |

The Makefile handles two quirks of this setup:

- debugprobe forwards data only while DTR is set, and esptool's reset sequence clears it:
  `--before no-reset`.
- The esptool flasher stub keeps the last baud rate after a call, but the next call connects
  at 115200: flash in a single esptool call, or power-cycle the clock in between.

After flashing, power-cycle the clock without Key2 to start the firmware.

## Stock firmware

`tools/backup-stock.sh` reads the complete flash twice and keeps it if both reads match. The
dump may contain WiFi credentials; it is gitignored. Restore with

```sh
.venv/bin/esptool --port /dev/ttyACM0 --before no-reset write-flash 0 backup/stock.bin
```
