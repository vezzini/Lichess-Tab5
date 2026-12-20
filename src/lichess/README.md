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

## Done (M3 steps 2–3)

- Streams: `hal_http_stream_lines` (in `hal/http_client.h`) reads a reply
  line by line (NDJSON), with a tick every 250 ms and an idle timeout.
- `lichess_game.h`:
  - `lichess_challenge_ai`: `POST /api/challenge/ai` with a level (1–8), a
    clock and a colour. lichess allows blitz or slower on the Board API.
  - `lichess_game_apply_line`: folds each line of
    `GET /api/board/game/stream/{id}` (gameFull, gameState, opponentGone,
    chat) into a `lichess_game_t`.
  - `lichess_game_replay`: rebuilds the board from the UCI move list. It
    also accepts castling sent as king-takes-rook (e1h1).
  - Actions: `lichess_move`, `lichess_resign`, `lichess_abort` and
    `lichess_draw`.
- `lichess_session.h`: follows one game in the background.
  - One thread keeps the stream open. It reconnects with a backoff (a
    minute after HTTP 429), and the next gameFull resyncs the game.
  - A second thread sends queued actions one at a time, in order.
  - The UI polls the session from a timer and never blocks on the network.

Tests: `tests/lichess_game_test.c`.

## Done (M3 step 4): the game screen (`src/ui/app_ui.c`)

- New game → Opponent "lichess AI" (once signed in), colour, level 1–8 and
  a clock: 5+3, 10+0, 15+10 or 30+0.
- The board is rebuilt from lichess's moves. You can move only on your turn,
  and while your move is on its way the board waits. A move lichess refuses
  is taken back and its error shown.
- Two clocks count down between updates from lichess.
- Resign (Abort before both sides have moved) asks first. Draw offers a
  draw, or accepts one.
- Starting another game resigns the lichess game (or aborts it).
- At the end the game is saved as PGN, with lichess's result and a link to
  the game.

Tests: `tests/app_ui_test.c` plays a game against a scripted lichess stream.

## Next (M3)

- Step 5: a game on the Tab5.

After that, the event stream, seeks, puzzles, TV and cloud eval (M4–M5).
