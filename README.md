# Lichess-Tab5

A native, lichess-style chess client for the **M5Stack Tab5** (ESP32-P4, 5" 1280×720 touch).
Games run through the official Lichess API. Stockfish runs server-side and never on the device.

> Not affiliated with lichess.org. The name refers to the Lichess API it uses; pick a product name before any public release (plan §9).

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

On an X11 host, set `SDL_VIDEODRIVER=x11` and pass `DISPLAY` and `/tmp/.X11-unix` instead of the Wayland socket.

## Pinned versions

| Component | Version | Where |
|---|---|---|
| ESP-IDF | v5.5.7 (esp_lvgl_port 2.x needs ≥ 5.5.5) | `.devcontainer/Dockerfile` |
| Tab5 BSP | `espressif/m5stack_tab5` ~1.3.4 | `firmware/main/idf_component.yml` |
| LVGL | 9.2.2 | `idf_component.yml` and `sim/CMakeLists.txt` |

The BSP covers both panel/touch variants (ILI9881C + GT911 and ST7123). `sdkconfig.defaults` enables support for ESP32-P4 silicon older than v3.0, which the Tab5 uses.

## Status: M0 bring-up

- [x] Dev container, ESP-IDF project, SDL simulator, CI
- [x] Shared bring-up screen (720×720 board + 560 px panel) on both targets
- [ ] Verify display/touch/orientation on the device (check the sticker for the panel variant)
- [ ] Wi-Fi via the ESP32-C6 (esp_wifi_remote / esp-hosted), HTTPS GET `https://lichess.org/api/status`
- [ ] OpenOCD breakpoint in `app_main`

See [docs/implementation-plan.md](docs/implementation-plan.md) for the full plan and milestones.

## Credits

- Piece set *cburnett* by Colin M.L. Burnett, CC BY-SA 3.0.
- Board colours and layout inspired by lichess.org (AGPL-3.0 project; no lichess code is included).
