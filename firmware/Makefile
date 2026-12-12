# openVFD firmware: NONOS SDK, plain make, no Arduino, no PlatformIO.
#
#   make              build build/openvfd-0x00000.bin and build/openvfd-0x10000.bin
#   make flash        write the app (clock in bootloader mode: hold Key2, power-cycle, release)
#   make flash-init   write RF/PHY/system parameter sectors (once, after an erase)
#   make flash-all    both in one esptool call (use this after another firmware was on the chip)
#   make monitor      serial console, 115200 baud
#
# The toolchain is any xtensa-lx106-elf GCC; by default the one PlatformIO already downloaded.

SDK       ?= ../sdk/ESP8266_NONOS_SDK-3.0.6
TOOLCHAIN ?= $(HOME)/.platformio/packages/toolchain-xtensa/bin/xtensa-lx106-elf-
ESPTOOL   ?= ../.venv/bin/esptool
PYTHON    ?= ../.venv/bin/python
PORT      ?= /dev/ttyACM0
BAUD      ?= 460800

CC := $(TOOLCHAIN)gcc
BUILD := build
APP := $(BUILD)/openvfd

SRCS := $(wildcard src/*.c)
OBJS := $(SRCS:src/%.c=$(BUILD)/%.o)

CFLAGS := -Os -g -std=gnu11 -Wall -Wextra -Wpointer-arith -Wundef -Werror \
          -nostdlib -mlongcalls -mtext-section-literals -ffunction-sections -fdata-sections \
          -fno-inline-functions -fno-builtin-printf -DICACHE_FLASH \
          -Isrc -I$(SDK)/include

LDFLAGS := -nostdlib -Wl,--no-check-sections -Wl,-static -u call_user_start1 -u user_pre_init \
           -L$(SDK)/lib -L$(SDK)/ld -Teagle.app.v6.ld -Wl,-Map=$(APP).map

LIBS := -lc -lgcc -lhal -lphy -lpp -lnet80211 -llwip -lwpa -lcrypto -lmain

ESPFLAGS := --chip esp8266 --port $(PORT) --baud $(BAUD) --before no-reset --after no-reset
IMGFLAGS := --flash-mode dout --flash-freq 40m --flash-size 1MB

.PHONY: all flash flash-init flash-all monitor size clean

all: $(APP)-0x00000.bin

$(BUILD)/%.o: src/%.c $(wildcard src/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(APP).elf: $(OBJS)
	$(CC) $(LDFLAGS) -Wl,--start-group $(LIBS) $(OBJS) -Wl,--end-group -o $@

$(APP)-0x00000.bin: $(APP).elf
	$(ESPTOOL) --chip esp8266 elf2image --version 1 $(IMGFLAGS) -o $(APP)- $<

$(BUILD):
	mkdir -p $@

size: $(APP).elf
	$(TOOLCHAIN)size -A $< | grep -E '^\.(text|data|rodata|bss|irom0\.text)'

flash: all
	$(ESPTOOL) $(ESPFLAGS) write-flash $(IMGFLAGS) 0x00000 $(APP)-0x00000.bin 0x10000 $(APP)-0x10000.bin

SYSTEM_SECTORS = 0xFB000 $(SDK)/bin/blank.bin \
                 0xFC000 $(SDK)/bin/esp_init_data_default_v08.bin \
                 0xFD000 $(SDK)/bin/blank.bin 0xFE000 $(SDK)/bin/blank.bin 0xFF000 $(SDK)/bin/blank.bin

flash-init:
	$(ESPTOOL) $(ESPFLAGS) write-flash $(IMGFLAGS) $(SYSTEM_SECTORS)

# One call only: after a call that switched the flasher stub to $(BAUD), the next esptool call
# cannot connect at 115200 until the clock is power-cycled.
flash-all: all
	$(ESPTOOL) $(ESPFLAGS) write-flash $(IMGFLAGS) \
	    0x00000 $(APP)-0x00000.bin 0x10000 $(APP)-0x10000.bin $(SYSTEM_SECTORS)

monitor:
	$(PYTHON) -m serial.tools.miniterm --raw $(PORT) 115200

clean:
	rm -rf $(BUILD)
