# c6-ota: upgrade the Tab5's ESP32-C6 Wi-Fi firmware

The Tab5's Wi-Fi chip (ESP32-C6) runs ESP-Hosted firmware, and the main
firmware's ESP-Hosted host (2.12.x) expects a matching version on the C6.
Units with old C6 firmware log:

```
W transport: Version mismatch: Host [2.12.0] > Co-proc [0.0.0] ==> Upgrade co-proc to avoid RPC timeouts
```

This one-shot tool updates the C6 through the P4 over the existing SDIO link
(esp_hosted's "host performs slave OTA"), so no USB-serial adapter or opening
the case is needed. It uses M5Stack's own ESP-Hosted 2.12.12 build for the Tab5.

## Run it (inside the dev container)

```sh
tools/c6-ota/fetch_fw.sh                       # download + checksum M5Stack's C6 image
idf.py -C tools/c6-ota set-target esp32p4      # first time only
idf.py -C tools/c6-ota -p /dev/tab5 flash monitor
```

Expected log: the C6's current version, `sent 10% … 100%`, a restart, then
`UPGRADE OK: the C6 now runs the new firmware.` (about a minute in total).
Don't unplug the Tab5 while it says "do not unplug".

Then put the normal firmware back:

```sh
idf.py -C firmware -p /dev/tab5 flash monitor
```

The version-mismatch warning should be gone from its start-up log.

## Safety

- The image is checked before anything is sent: SHA-256 of the download,
  then image header, chip (ESP32-C6), project `network_adapter`, version 2.12.12.
- The C6 writes the new firmware into its spare app slot and only switches
  to it after the whole image verified. If the transfer fails, it keeps the
  old firmware.
- It only upgrades a C6 reporting a version below 2.12, and an NVS flag stops
  it from retrying in a loop.
- Recovery if the C6 ever stops answering: flash it directly via the C6
  download pads and a USB-serial adapter, as in M5Stack's guide
  (<https://docs.m5stack.com/en/guide/tab5/c6_wifi_restore>).

The firmware binary is M5Stack's and is not committed here; `fetch_fw.sh`
downloads it from
[m5stack/M5Tab5-UserDemo](https://github.com/m5stack/M5Tab5-UserDemo/tree/main/platforms/tab5/wifi_c6_fw).
