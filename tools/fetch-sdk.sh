#!/usr/bin/env bash
# Download and unpack ESP8266 NONOS SDK v3.0.6 into sdk/ (gitignored), checksum pinned.
set -euo pipefail
cd "$(dirname "$0")/.."
VER=3.0.6
SHA256=e07ea77ee6adaf172191d599a42bd5b8d047a3c4b890c1fab76dbbadf6a12c44
mkdir -p sdk/dl
TGZ=sdk/dl/nonos-v$VER.tar.gz
[ -f "$TGZ" ] || curl -fL -o "$TGZ" "https://github.com/espressif/ESP8266_NONOS_SDK/archive/refs/tags/v$VER.tar.gz"
echo "$SHA256  $TGZ" | sha256sum -c -
tar -xzf "$TGZ" -C sdk
echo "SDK in sdk/ESP8266_NONOS_SDK-$VER"
