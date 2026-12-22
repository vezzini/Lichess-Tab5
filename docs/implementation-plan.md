# Tab5 Chess App: Implementation Plan

Goal: a native chess client for the M5Stack Tab5 that feels like lichess.org and uses a free, server-side Stockfish. The device itself does not run the engine.

Visual overview (architecture, engine options, milestone timeline): [Tab5 chess app plan whiteboard](https://claude.ai/artifact/HYfhFQbwup3tm5U2sz2i7U) (snapshot: [whiteboard.png](whiteboard.png))

## 1. Key decision: what "port of lichess" means

Lichess (lila) is a Scala server with a TypeScript browser front end. It can't run on an ESP32-P4, and a browser isn't practical there either. The realistic version is a **native lichess client**:

- **Look and feel:** use lichess's open assets: board themes and the cburnett piece set (CC BY-SA, so credit it), plus the same layout ideas (board, clocks, move list, action bar).
- **Functionality:** use the official **Lichess API**: the Board API for playing, the Challenge API for playing the AI, plus Puzzles, TV and Cloud Eval.
- **Engine:** lichess's own Stockfish (AI levels 1 to 8) as the main option. A plain Stockfish REST/WebSocket service covers free analysis and offline-from-lichess play.

## 2. Hardware recap (Tab5)

| Item | Value | Impact |
|---|---|---|
| SoC | ESP32-P4, dual-core RISC-V at 360 MHz | Plenty for UI, rules and TLS; too slow for real Stockfish |
| Memory | 32 MB PSRAM, 16 MB flash | Framebuffers, piece bitmaps and the TLS stack fit easily |
| Display | 5" IPS 1280×720 MIPI-DSI, capacitive touch | 720×720 board (90 px squares) plus a 560 px side panel |
| Touch IC | ST7123 / ST7121 (older units: ILI9881C + GT911) | Driver variant matters, so check the sticker and use M5GFX ≥ 0.2.30 |
| Wi-Fi | ESP32-C6 co-processor over SDIO (Wi-Fi 6, 2.4 GHz) | Wi-Fi goes through esp-hosted / esp_wifi_remote, not native esp_wifi |
| Audio | ES8388 + speaker | Move and capture sounds, low-time warning |
| Battery | NP-F550 (Kit version only) | Power management and sleep between games |

## 3. Software stack

- **Framework:** ESP-IDF 5.x (exact version pinned in the dev container, see 3a) with **LVGL 9** for the UI, and the M5Stack Tab5 BSP / M5GFX for display, touch and power. Arduino with M5Unified works for a quick prototype, but use ESP-IDF for the real app: you need control over streaming HTTPS, tasks, PSRAM and security.
- **Chess rules:** a C++ rules library on the device for legal-move generation, SAN/UCI conversion, FEN/PGN and check/mate/draw detection. Candidates: `Disservin/chess-library` (header-only C++17) or `thc`. Do the validation locally so illegal drops snap back instantly, without a network round trip.
- **Networking:** `esp_http_client` + mbedTLS with the certificate bundle. For streaming you need a long-lived HTTPS GET that reads **NDJSON** line by line. Use the cJSON library for parsing.
- **Persistence:** NVS for settings and the API token (plain text, not encrypted), and LittleFS for assets and saved PGNs.

## 3a. Toolchain and dev environment

**IDE:** VS Code + Dev Containers extension + ESP-IDF extension, all running inside the container. The host (CachyOS, KDE Wayland) only needs Docker, VS Code and one udev rule.

**Why a container:** the IDF version, LVGL version and chess library are pinned in the repo, so every rebuild is reproducible. On Linux, USB passthrough for flashing, the monitor and JTAG is straightforward.

**Two build targets from one source tree:**

| Target | Runs on | Purpose |
|---|---|---|
| `firmware` | Tab5 (ESP-IDF) | The real device |
| `sim` | PC (CMake + SDL2, 1280×720 window) | Fast UI work and Lichess API work without flashing |

To make the simulator possible, everything device-specific sits behind a thin HAL:

```
hal/
  http_client.h   -> esp_http_client (firmware) | libcurl (sim)
  storage.h       -> NVS + LittleFS (firmware) | files in ~/.tab5chess (sim)
  display_input.h -> BSP/M5GFX + touch (firmware) | LVGL SDL driver, mouse = touch (sim)
  audio.h         -> ES8388 (firmware) | SDL audio or no-op (sim)
  platform.h      -> Wi-Fi, battery, time (firmware) | stubs (sim)
```

`chess_core/`, `lichess/`, `engine/` and `ui/` must not include any ESP-IDF header. CI builds both targets.

### Repo layout

```
tab5-chess/
  .devcontainer/
    Dockerfile
    devcontainer.json
  firmware/            ESP-IDF project (main/, components/, sdkconfig.defaults, partitions.csv)
  sim/                 CMakeLists.txt for the SDL build
  src/                 shared: chess_core/ lichess/ engine/ ui/ hal/
  assets/              pieces (cburnett, CC BY-SA), board themes, sounds
  tools/               asset conversion scripts (SVG -> LVGL image arrays)
```

### `.devcontainer/Dockerfile`

```dockerfile
ARG IDF_VERSION=v5.5   # pin to the version M5Stack's Tab5 ESP-IDF examples use
FROM espressif/idf:${IDF_VERSION}
RUN apt-get update && apt-get install -y --no-install-recommends \
      libsdl2-dev libcurl4-openssl-dev cmake ninja-build gdb clangd \
    && rm -rf /var/lib/apt/lists/*
```

### `.devcontainer/devcontainer.json`

```jsonc
{
  "name": "tab5-chess",
  "build": { "dockerfile": "Dockerfile" },
  "runArgs": [
    // USB serial (ttyACM, major 166) and raw USB for OpenOCD/JTAG (major 189); survives re-plugging
    "--device-cgroup-rule=c 166:* rmw",
    "--device-cgroup-rule=c 189:* rmw",
    "-v", "/dev:/dev",
    // Wayland socket for the SDL simulator window
    "-v", "${localEnv:XDG_RUNTIME_DIR}/${localEnv:WAYLAND_DISPLAY}:/tmp/wayland-0"
  ],
  "containerEnv": {
    "WAYLAND_DISPLAY": "wayland-0",
    "XDG_RUNTIME_DIR": "/tmp",
    "SDL_VIDEODRIVER": "wayland"
  },
  "customizations": {
    "vscode": {
      "extensions": [
        "espressif.esp-idf-extension",
        "llvm-vs-code-extensions.vscode-clangd",
        "ms-vscode.cmake-tools"
      ],
      "settings": { "idf.espIdfPath": "/opt/esp/idf", "idf.port": "/dev/tab5" }
    }
  }
}
```

Note: `-v /dev:/dev` is convenient but broad. For a tighter setup, mount only `/dev/bus/usb` and the `/dev/tab5` symlink, and accept that a re-plug needs a container restart.

### Host udev rule (`/etc/udev/rules.d/99-tab5.rules`)

```
# ESP32-P4 built-in USB-Serial/JTAG (Espressif VID 303a). Verify VID/PID with lsusb.
SUBSYSTEMS=="usb", ATTRS{idVendor}=="303a", ATTRS{idProduct}=="1001", MODE="0666", SYMLINK+="tab5"
```

Then run `sudo udevadm control --reload && sudo udevadm trigger`. On Arch/CachyOS the serial group is `uucp`, not `dialout`. `MODE="0666"` sidesteps group-ID mapping into the container, which is fine on a single-user dev machine.

### M0 setup checklist

1. Read the display/touch variant from the sticker on the back and note the required BSP/M5GFX version.
2. Plug in the Tab5, run `lsusb` to confirm the VID/PID, install the udev rule and check that `/dev/tab5` appears.
3. Create the repo with `.devcontainer/` and open it in VS Code with "Reopen in Container".
4. Build and flash M5Stack's Tab5 ESP-IDF demo (or the `hello_world` example) for target `esp32p4`, and open the monitor.
5. Run an LVGL demo on the panel to confirm the display driver, touch and orientation.
6. Wi-Fi via the ESP32-C6 (esp-hosted / esp_wifi_remote), then an HTTPS GET to `https://lichess.org/api/status` with the cert bundle.
7. Build the `sim` target: an LVGL window at 1280×720 on the desktop, mouse acting as touch.
8. Debug: OpenOCD over the built-in USB-JTAG from the ESP-IDF extension, with one breakpoint hit in `app_main`.
9. Add a CI workflow (GitHub Actions) that builds `firmware` and `sim` in the same container image.

## 4. Engine / server options

| Option | What it gives | Pros | Cons |
|---|---|---|---|
| **A. Lichess "Challenge the AI"** `POST /api/challenge/ai` (level 1–8) then Board API stream | A full game against lichess's Stockfish; lichess keeps the clocks and result | Official, free, games saved to your account, no extra server | Needs a lichess account/token; AI levels cap at 8 (deliberately weakened, short think time) |
| **B. Lichess Cloud Eval** `GET /api/cloud-eval?fen=` | Cached deep evaluation and principal variations | Free, very strong, instant | Covers only positions already in the cache (openings and common lines), so it's for hints and analysis, not for move-by-move play |
| **C. chess-api.com** (REST + WebSocket) | Stockfish 17 eval and best move for any FEN | Easy JSON, any position, progressive results over WS | Third-party free service with no uptime guarantee |
| **D. stockfish.online** REST | Best move and eval for a FEN, depth < 16 | Simple GET | Third party, limited depth |
| **E. Self-hosted** Stockfish + small REST/WS wrapper (Raspberry Pi / home server / VPS) | Anything: skill level, movetime, MultiPV | Full control, private, reliable | You maintain it |

**Recommendation:** start with **A** for play and **B** for hints/analysis. Hide the engine behind an `EngineProvider` interface so **C** or **E** can be plugged in for "offline from lichess" play and any-position analysis. If needed, add a tiny on-device engine (simple alpha-beta) as a no-network fallback for beginners.

## 5. Architecture (modules)

Shared code in `src/` builds for both the firmware and the simulator (see 3a). Only `hal/` has two implementations.

```
src/
  ui/            LVGL screens: Home, Board, Clocks, MoveList, Puzzles, TV, Settings
  board_view/    board rendering, drag & drop, tap-tap moves, promotion picker, arrows/highlights, flip
  chess_core/    rules library wrapper: Position, legal moves, SAN<->UCI, PGN/FEN
  lichess/       REST client + NDJSON stream reader (on top of hal/http_client)
                 event_stream  (GET /api/stream/event)
                 game_stream   (GET /api/board/game/stream/{id})
                 actions       (move, resign, draw, takeback, abort, chat)
                 challenge, seek, puzzle, tv, cloud_eval
  engine/        EngineProvider { bestMove(fen, opts); eval(fen) }  -> lichess_ai | chessapi | selfhosted | local
  hal/           interfaces only; implementations below
firmware/components/hal_esp/
                 http_client  esp_http_client + mbedTLS, reconnect/backoff, 429 handling
                 platform     Wi-Fi (esp_wifi_remote via C6), battery %, dimming, sleep
                 storage      NVS settings + token (plain), LittleFS assets/PGN
                 audio        ES8388 sound effects
                 display_input BSP / M5GFX panel + touch
sim/hal_pc/      libcurl, files, SDL display/mouse/audio
```

Task layout (FreeRTOS):
- **UI task:** LVGL, pinned to one core.
- **Net task(s):** one per open stream (the event stream plus the active game stream), feeding a queue.
- **Game controller:** a state machine (Idle, Seeking, Playing, GameOver) that merges stream events with user input. The UI only reads state through queues and messages, so it never blocks on the network.

## 6. Lichess API flows

**Authentication**
- MVP: a personal API token with scopes `board:play`, `challenge:write`, `puzzle:read`, created on lichess.org. Enter it once: either type it on the on-screen keyboard or, better, provision it through a small captive web page the Tab5 serves during setup. Store it in NVS (plain text; no NVS encryption).
- Later: the OAuth2 PKCE flow. Show a QR code, the user logs in on their phone, and a redirect goes to the device's setup page.

**Play vs AI (option A)**
1. `POST /api/challenge/ai` with level, clock and color, which returns a game id.
2. Open `GET /api/board/game/stream/{id}`. The first line is `gameFull`, then `gameState` with every move and clock update.
3. User move: validate locally, then `POST /api/board/game/{id}/move/{uci}`.
4. Apply moves and clocks from the stream. The server is authoritative; rebuild the position from the `moves` string.

**Play humans:** `POST /api/board/seek` (Board API rules exclude the fastest time controls, so check the allowed list), or challenge friends via `POST /api/challenge/{user}`. Incoming challenges arrive on `/api/stream/event`.

**Other lichess features to port, by priority:** puzzles (`/api/puzzle/daily`, `/api/puzzle/next`), Lichess TV (`/api/tv/feed` stream), your recent games and PGN review, opening explorer (`explorer.lichess.ovh`).

**Etiquette:** one request at a time per stream type. On HTTP 429, wait at least 60 s. Set a descriptive User-Agent, e.g. `Tab5Chess/0.1 (contact)`.

## 7. UI / UX (landscape 1280×720)

- **Left: 720×720 board.** Drag & drop plus tap-tap moves, legal-move dots, last-move and check highlight, promotion picker, flip, premove (later).
- **Right: 560 px panel.** Opponent name/rating and clock at the top, move list (SAN, scrollable, tap to review), your clock at the bottom, an action bar (resign, offer draw, takeback, flip, hint), and an eval bar when analysis is enabled.
- **Screens:** Home (Play AI, Play Online, Puzzles, TV, Analysis, Settings), New Game dialog (level 1–8, clock, color), Settings (Wi-Fi, token, board theme, piece set, sound, brightness).
- **Performance:** pre-render piece sprites into PSRAM at 90 px. Use LVGL partial refresh and the P4's PPA/2D-DMA for blits, and redraw only the squares that changed during animations.

## 8. Milestones

| # | Milestone | Deliverable | Est. |
|---|---|---|---|
| M0 | Bring-up | Dev container, ESP-IDF project, display + touch + LVGL demo, Wi-Fi via C6, HTTPS GET to lichess.org, SDL simulator target, CI (see 3a) | 4–6 d |
| M1 | Offline board | Board rendering, drag & drop, local legal-move validation, hot-seat 2-player, PGN export | 1–2 w |
| M2 | Engine v1 | `EngineProvider` with chess-api.com or self-hosted; play vs Stockfish without a lichess account | 3–5 d |
| M3 | Lichess login + play vs AI | Token provisioning, challenge AI, NDJSON game stream, moves, clocks, resign/draw | 1–2 w |
| M4 | Online play | Seek / challenge friends, event stream, reconnect and resync after a Wi-Fi drop | 1–2 w |
| M5 | Lichess extras | Puzzles, TV, cloud-eval hints, eval bar, game review | 2 w |
| M6 | Polish & hardening | Sounds, themes, battery/sleep, OTA updates, crash logging (no secure boot, flash or NVS encryption) | 1–2 w |

Status (2026-12-21): all six milestones are done and tested on a Tab5. M6 finished with release 0.6.2, the first release installed over the air from signed GitHub releases. Release 0.7.0 (2026-12-22) stops false crash reports after a press of the power button.

## 9. Risks and mitigations

- **Third-party Stockfish endpoints disappear or throttle:** the `EngineProvider` abstraction lets you fall back to a self-hosted container (Docker Stockfish wrapper on a Pi or VPS).
- **Long-lived TLS streams over SDIO Wi-Fi:** use watchdog-style keepalive detection (lichess sends periodic empty lines), automatic reconnect, and full-state resync from `gameFull`.
- **Touch / display IC variants:** detect the panel at boot via the BSP and pin the M5GFX/BSP versions.
- **Memory:** keep TLS buffers in internal RAM where required and everything else in PSRAM. Two concurrent TLS sessions is the realistic maximum.
- **Lichess ToS / naming:** don't call the product "lichess". Credit lichess and the asset licenses (cburnett pieces are CC BY-SA). Never store the user's password; use only a token/OAuth.
- **Security (RED 3.3 / EN 18031 if ever sold):** signed OTA, TLS certificate validation, and no debug console in release builds. Secure boot, flash encryption and NVS encryption are left out of the plan: the token and the Wi-Fi password stay in plain text in NVS, and nothing burns eFuses.

## 10. Next steps

1. Work through the M0 setup checklist in 3a, starting with the display/touch variant (sticker) and `lsusb` for the USB ID.
2. Pick the rules library and engine fallback (chess-api.com vs a self-hosted Pi). Both are open questions on the whiteboard.
3. Create a lichess token with `board:play` + `challenge:write` for testing.

## Open decisions

| Question | Status |
|---|---|
| Tab5 display/touch chip (ST7123 / ST7121 / ILI9881C + GT911) | Decided: board v3, ST7121 panel + ST712x touch (read from the boot log); the BSP detects it |
| Fallback engine: chess-api.com or self-hosted Stockfish | Decided (M2): chess-api.com first, behind `engine_provider_t`, so a self-hosted Stockfish can be added later. Changed (M6, 2026-12): chess-api.com removed after its API stopped answering; stockfish.online only |
| Chess rules library: `chess-library` or `thc` | Decided (M1): `chess-library`, vendored under src/chess_core |
| ESP-IDF version to pin | Decided: v5.5.7, same as M5Stack's Tab5 demo (esp_lvgl_port 2.x needs ≥ 5.5.5) |
