#!/usr/bin/env bash
# Dump the complete flash of the clock twice and verify both reads match.
# Usage: tools/backup-stock.sh [/dev/ttyACM0]
# Put the ESP in bootloader mode first: hold Key2 (GPIO0), power-cycle the clock, release Key2.
#
# --before no-reset: the Pico debugprobe bridge only forwards data while DTR is set, and
#   esptool's default reset sequence clears it. RST/GPIO0 are not wired to the bridge anyway.
# One baud rate for every call: the flasher stub stays on the clock between calls at the last
#   baud rate it was switched to, but esptool always opens a connection at 115200.
set -euo pipefail
cd "$(dirname "$0")/.."
PORT="${1:-/dev/ttyACM0}"
OUT=backup
umask 077   # dump may contain WiFi credentials stored by the stock firmware

esptool() {
    .venv/bin/esptool --port "$PORT" --baud 115200 --before no-reset --after no-reset "$@"
}

esptool chip-id  | tee "$OUT/chip-id.txt"
esptool flash-id | tee "$OUT/flash-id.txt"
esptool read-flash 0 ALL "$OUT/stock-a.bin"
esptool read-flash 0 ALL "$OUT/stock-b.bin"

if cmp -s "$OUT/stock-a.bin" "$OUT/stock-b.bin"; then
    mv "$OUT/stock-a.bin" "$OUT/stock.bin" && rm "$OUT/stock-b.bin"
    (cd "$OUT" && sha256sum stock.bin | tee stock.bin.sha256)
    echo "OK: $(stat -c %s "$OUT/stock.bin") bytes backed up to $OUT/stock.bin"
else
    echo "MISMATCH between the two reads; check the wiring." >&2
    exit 1
fi
