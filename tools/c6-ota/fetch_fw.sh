#!/usr/bin/env bash
# Download M5Stack's ESP-Hosted 2.12.12 firmware for the Tab5's ESP32-C6 and
# extract the app image (offset 0x10000 of the full-flash image) for c6-ota.
set -euo pipefail
cd "$(dirname "$0")"

URL="https://raw.githubusercontent.com/m5stack/M5Tab5-UserDemo/main/platforms/tab5/wifi_c6_fw/ESP32C6-WiFi-SDIO-Interface-V2.12.12-0985253_0x0.bin"
FULL_SHA256="b43ed2ab5c342cd3909c29e41ea25a6f338d8b07065625cfdbe6372bc646a0b5"
APP_SHA256="2b58c184575a48bb5a5567f2f34fdcf056da325c65bdf3804d99960e7eb03b52"

mkdir -p fw
curl -fsSL -o fw/c6_full.bin "$URL"
echo "$FULL_SHA256  fw/c6_full.bin" | sha256sum -c -
# Partition table of that image: ota_0 at 0x10000 (1920K), ota_1 at 0x1f0000.
dd if=fw/c6_full.bin of=fw/c6_app.bin bs=64K skip=1 status=none
echo "$APP_SHA256  fw/c6_app.bin" | sha256sum -c -
echo "fw/c6_app.bin ready (network_adapter 2.12.12, $(stat -c %s fw/c6_app.bin) bytes)"
