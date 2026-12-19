# lichess

lichess.org API client on top of `hal/http_client.h`, shared by the firmware
and the simulator. It uses cJSON: ESP-IDF's `json` component on the device,
and fetched by `sim/CMakeLists.txt` for the simulator.

## Done (M3 step 1)

- `lichess_set_token`: the personal API token. It needs the scopes
  `board:play` and `challenge:write`; you can create one at
  https://lichess.org/account/oauth/token/create?scopes[]=board:play&scopes[]=challenge:write&description=Lichess-Tab5
  - On the Tab5: menuconfig → Lichess-Tab5 → lichess API token. It is kept
    in the git-ignored `firmware/sdkconfig`, and in the firmware image in
    plain text until M6 (encrypted NVS).
  - In the simulator: `$LICHESS_TOKEN`, otherwise the first line of
    `~/.tab5chess/token`.
- `lichess_sign_in`: `POST /api/token/test` (is the token valid, and which
  scopes does it have?), then `GET /api/account` (the username as written).
  At start-up the panel shows "Signed in as <name>" or the reason it can't.
  The token is never logged.

Tests: `tests/lichess_test.c` against a scripted HTTP layer
(`tests/fake_http.c`).

## Next (M3)

- NDJSON streams.
- Challenging the AI (`POST /api/challenge/ai`).
- The game stream (`GET /api/board/game/stream/{id}`).
- Board API actions: move, resign, draw.

After that, the event stream, seeks, puzzles, TV and cloud eval (M4–M5).
