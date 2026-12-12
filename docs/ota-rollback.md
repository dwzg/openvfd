# Concept: rollback protection for OTA updates

Status: draft, not implemented. Points marked *(verify)* are assumptions to check first.

## Problem

An OTA update is accepted only if its signature matches and the flash read-back reproduces
the hash. That rules out corrupt and foreign images, but not a correct image of a broken
firmware. The Espressif bootloader v1.7 starts whatever slot its configuration names and has
no notion of a failed boot. A firmware that crashes at startup, hangs, or never reaches the
network can then only be repaired over the serial port: open the case, Key2, cable.

What can go wrong after an update, and what a rollback has to catch:

| Failure | Symptom | Detectable by |
|---|---|---|
| crash during startup or later | exception, reset loop | count of boots without confirmation |
| hang with interrupts off | hardware watchdog reset loop | same |
| runs, but no WiFi or no OTA listener | no reset at all | health check with timeout |
| broken before any of our code runs | reset loop | only a bootloader |

The last case needs a broken link or SDK start, while signature and read-back passed. It is
unlikely, because the SDK libraries and linker scripts do not change between updates.

## Principle: trial boot with confirmation

1. Before it switches slots, the running firmware writes a **trial record** to flash:
   `{magic, previous slot, trial slot, attempts = 0, CRC}`.
2. The new firmware, as early as possible at every start, finds the record and **increments
   `attempts`**. If `attempts` exceeds a limit (3), it **switches back** to the previous slot
   and restarts.
3. Once the new firmware is **healthy**, it **deletes the record**, and the update counts as
   confirmed. Healthy means:
   - WiFi associated;
   - OTA listener and web server running;
   - at least 2 minutes up without a reset.
4. If it is not healthy within 10 minutes, it restarts itself, which costs one attempt. So a
   firmware that runs but cannot reach the network also rolls back, after about 30 minutes.

While a trial is open, the clock refuses further OTA updates: the next update would overwrite
the previous slot, the only known good image.

The record lives in flash, not only in RTC memory, so that a power cut during the trial does
not lose it. Flash wear is negligible: a handful of writes per update.

## Where the check runs: three options

### A. In our firmware, `user_pre_init()` (recommended to start with)

`user_pre_init()` is the SDK's earliest hook into our code, before `user_init()`, the WiFi
start and all of our modules. The trial logic is a small module that rarely changes, so a
broken update almost never breaks the check itself.

- **Covers:** crashes and hangs in our code, and the no-network case.
- **Does not cover:** an image that never reaches `user_pre_init()`.
- **Effort:** small, about 150 lines. The bootloader stays; no serial flash needed.
- *(verify)* Whether `system_upgrade_userbin_set()` / `system_upgrade_reboot()` work as early
  as `user_pre_init()`. If not, find the format of the bootloader's slot selection in
  0xFD000–0xFFFFF (compare the sectors before and after an OTA switch) and write it directly.

### B. rBoot instead of the Espressif bootloader

[rBoot](https://github.com/raburton/rboot) (MIT, open source) can boot a slot "temporarily":
if the firmware does not confirm, the next reset starts the default slot again. The check then
sits in the bootloader and covers every case.

- **Downsides:** a foreign bootloader, unmaintained for years; a one-time serial flash; its
  own image format and tools; changes to the flash layout and the build.
- *(verify)* Compatibility with NONOS SDK 3.0.6 and its partition table, and whether its
  temporary boot survives a power cut (it uses RTC memory, as far as known).

### C. Own minimal bootloader

About 300 lines of bare-metal code. It reads the trial record, picks the slot, copies the
image's IRAM/DRAM segments and jumps to the entry point. The 1 MB flash fits into one cache
mapping window, so both slots run without remapping. Same coverage as B, under our own
control, but the largest effort. A bug in it can only be fixed over serial, so it would
never be updated over WiFi.

## Recommendation

Start with **A**. It covers the failures that actually happen in practice (our own bugs, a lost
network) without touching the bootloader, and it is small enough to test thoroughly. Move to
**C** only if A ever fails in practice.

## Test plan (before relying on it)

Deliberately broken images, each sent with `make ota`; the clock must end up on the previous
slot without serial access:

1. Null-pointer write in `user_init()`: exception at every start.
2. Endless loop with interrupts disabled after 5 s: hardware watchdog.
3. WiFi start removed: runs, never healthy.
4. Power cut in the middle of the trial: the record survives, and counting continues.
5. A good update: confirmed after 2 minutes, record gone, OTA accepted again.
