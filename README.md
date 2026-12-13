# openVFD

Open firmware for a VFD "analog" clock sold on AliExpress (ESP8285, PT6315 VFD controller,
RX-8025T RTC), replacing the vendor firmware.

- Time from NTP, any time zone with its daylight saving rule (default Europe/Berlin)
- Battery-backed RTC as the only time source, set from NTP every hour: correct time at power-up
  and without a network
- Optional NTP server for the home network, also during an internet outage
- Night mode (tube off, a key press shows the time), brightness from the light sensor
- Configuration page at `http://openvfd/`
- WPA2-only WiFi; credentials are compiled in, never written to the SDK's WiFi config sector
- Signed over-the-air updates (HMAC-SHA256, two flash slots) with automatic rollback
- ESP8266 NONOS SDK with a plain Makefile: no Arduino, register-level drivers

## Build

Requirements: an `xtensa-lx106-elf` GCC toolchain, Python 3, and esptool.

```sh
tools/fetch-sdk.sh                                    # NONOS SDK 3.0.6, checksum verified
python3 -m venv .venv && .venv/bin/pip install esptool pyserial
cp firmware/secrets.h.example firmware/src/secrets.h  # enter WiFi name and password
cd firmware
make TOOLCHAIN=/path/to/xtensa-lx106-elf-             # default: PlatformIO's toolchain
make test                                             # host-side unit tests
```

## Flash

The first time over serial: connect a 3.3 V USB-UART adapter to the programming header, hold
Key2, power-cycle the clock, release Key2, then

```sh
make flash-all PORT=/dev/ttyUSB0
```

and power-cycle the clock again. After that, updates go over WiFi:

```sh
make ota OTA_HOST=openvfd
```

Keep `firmware/src/ota_key.h`, generated on the first build: the clock accepts only updates
signed with it.

## Documentation

- [Hardware reference](docs/hardware.md): components, GPIO map, segment map, tube supply
- [Firmware](docs/firmware.md): structure, time zones, buttons, configuration page, flash
  layout, updates and rollback, serial flashing, stock firmware backup

## License

[MIT](LICENSE)
