# TabChess

A native, lichess-style chess client for the **M5Stack Tab5** (ESP32-P4, 5" 1280×720 touch).
Games run through the official Lichess API. Stockfish runs server-side and never on the device.

> Not affiliated with lichess.org. The name refers to nothing official: TabChess is an independent client that uses the public Lichess API.

## Quick install

You need an M5Stack Tab5 and a USB-C cable. You don't need Docker or a toolchain.

The easiest way is [M5Burner](https://docs.m5stack.com/en/uiflow/m5burner/intro): search for **TabChess** and burn it. Or flash it by hand:

1. Download `tabchess_full.bin` from the [latest release](https://github.com/vezzini/TabChess/releases/latest).
2. Plug the Tab5 into your computer.
3. Install [esptool](https://docs.espressif.com/projects/esptool/) (`pip install esptool`) and flash the file at address 0:

   ```sh
   esptool.py --chip esp32p4 write_flash 0x0 tabchess_full.bin
   ```

   Add `-p /dev/ttyACM0` (Linux), `-p /dev/cu.usbmodem*` (macOS) or `-p COM5` (Windows) if esptool picks the wrong port.
4. On first start, open the setup page shown on the screen to enter your Wi-Fi and your Lichess token.

Flashing keeps your Wi-Fi, token and saved games. Later releases install from **Updates** in the Tab5's menu, so you only flash over USB once.

## Repo layout

```
.devcontainer/   pinned toolchain: ESP-IDF v5.5.7 + SDL2/libcurl for the simulator
firmware/        ESP-IDF project for the Tab5 (BSP espressif/m5stack_tab5, LVGL 9.2)
sim/             PC simulator: CMake + SDL2, 1280×720 window, mouse = touch
src/             shared code, no ESP-IDF headers: ui/ board_view/ chess_core/ lichess/ engine/ hal/
assets/          pieces (cburnett, CC BY-SA), board themes, sounds
tools/           udev rule, asset conversion scripts
```

Only `hal/` has two implementations: `firmware/main/hal_*_esp.c` and `sim/hal_*_sdl.c`.

## Host setup (Linux, one time)

1. Install Docker, VS Code and the **Dev Containers** extension.
2. Plug in the Tab5, run `lsusb` and confirm `303a:1001` (Espressif USB-Serial/JTAG).
3. Install the udev rule (creates `/dev/tab5`):
   ```sh
   sudo cp tools/udev/99-tab5.rules /etc/udev/rules.d/
   sudo udevadm control --reload && sudo udevadm trigger
   ```
4. Open this folder in VS Code and run **Dev Containers: Reopen in Container**.

The container mounts `/dev` (for flashing, the monitor and JTAG, and it survives re-plugging) and your Wayland socket (for the simulator window).

## Build and run

Inside the container (or use the VS Code tasks in `.vscode/tasks.json`):

```sh
# Simulator
cmake -S sim -B sim/build -G Ninja && cmake --build sim/build
./sim/build/lichess_tab5_sim

# Firmware
idf.py -C firmware set-target esp32p4      # first time only
idf.py -C firmware build
idf.py -C firmware -p /dev/tab5 flash monitor
```

### Debugging on the Tab5

The P4's USB port is also a JTAG probe, so no extra hardware is needed. Flash the firmware, then in VS Code run **Tab5: debug from reset to app_main**: it starts OpenOCD (task `openocd: tab5`), resets the chip and stops in `app_main`. From a terminal:

```sh
openocd -f board/esp32p4-builtin.cfg &
riscv32-esp-elf-gdb -ex "target extended-remote :3333" -ex "mon reset halt" \
    -ex "maintenance flush register-cache" -ex "thb app_main" -ex c firmware/build/lichess_tab5.elf
```

Close the serial monitor first only if you flash; OpenOCD and the monitor use different USB interfaces.

### Wi-Fi credentials (firmware)

On start-up the firmware joins Wi-Fi through the ESP32-C6 and requests `https://lichess.org/api/status`; the result appears in the side panel and the serial log. Set the network once:

```sh
idf.py -C firmware menuconfig    # TabChess > Wi-Fi SSID / Wi-Fi password
```

The values are stored in `firmware/sdkconfig`, which git ignores. `idf.py set-target` recreates that file, so set them again after it. The simulator uses the PC's own connection and needs no setup.

On an X11 host, set `SDL_VIDEODRIVER=x11` and pass `DISPLAY` and `/tmp/.X11-unix` instead of the Wayland socket.

## Pinned versions

| Component | Version | Where |
|---|---|---|
| ESP-IDF | v5.5.7 (esp_lvgl_port 2.x needs ≥ 5.5.5) | `.devcontainer/Dockerfile` |
| Tab5 BSP | `espressif/m5stack_tab5` ~1.3.4 | `firmware/main/idf_component.yml` |
| LVGL | 9.2.2 | `idf_component.yml` and `sim/CMakeLists.txt` |
| ESP-Hosted / esp_wifi_remote | 2.12.12 / 1.6.4 (same as M5Stack's Tab5 demo) | `firmware/main/idf_component.yml` |

The BSP covers both panel/touch variants (ILI9881C + GT911 and ST7123). `sdkconfig.defaults` enables support for ESP32-P4 silicon older than v3.0, which the Tab5 uses.

## Status

All six milestones (M0 to M6) are done and tested on a Tab5. M6 finished with release 0.6.2; the current release is [0.7.1](https://github.com/vezzini/TabChess/releases/tag/v0.7.1), the first under the name TabChess. Its first update needs a USB flash, because 0.7.0 cannot follow the repository rename. Flash it once with `tools/flash_release.sh` (see [docs/releasing.md](docs/releasing.md)); later releases install from the menu.

### M0 bring-up

- [x] Dev container, ESP-IDF project, SDL simulator, CI
- [x] Shared bring-up screen (720×720 board + 560 px panel) on both targets
- [x] Display, touch and landscape orientation on the device (board v3: ST7121 panel, ST712x touch)
- [x] Wi-Fi via the ESP32-C6 (esp_wifi_remote / esp-hosted), HTTPS GET `https://lichess.org/api/status`: HTTP 200 on the device (~1.1 s) and in the simulator
- [x] C6 upgraded from ESP-Hosted 1.4.1 to 2.12.12 over SDIO with [tools/c6-ota](tools/c6-ota/README.md); version warning gone
- [x] OpenOCD over the built-in USB-JTAG: hardware breakpoint hit in `app_main`, FreeRTOS tasks visible

See [docs/implementation-plan.md](docs/implementation-plan.md) for the full plan and milestones.

## Licence

MIT ([LICENSE](LICENSE)), except the third-party parts below, which keep their own licences.

## Credits

- Piece set *cburnett* by Colin M.L. Burnett, from Wikimedia Commons, used under its 3-clause BSD licence option ([licence](assets/pieces/cburnett/LICENSE)).
- Chess rules: [chess-library](https://github.com/Disservin/chess-library) by disservin, MIT ([licence](src/chess_core/third_party/chess-library/LICENSE)).
- Board colours and layout inspired by lichess.org (AGPL-3.0 project; no lichess code is included).
