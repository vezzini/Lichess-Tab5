# engine

Engines that answer "best move in this position", for games against the
computer. Shared by the firmware and the simulator; no ESP-IDF headers.

- `engine.h`: the `engine_provider_t` interface (`best_move(fen, depth)`) and
  these providers:
  - `engine_stockfish`, the default: Stockfish at
    `GET https://stockfish.online/api/s/v2.php?fen=...&depth=N` (free public
    service). It accepts only depth 6..15; other depths are clamped.
    15 s timeout. (chess-api.com was the first choice until 2026-12: its API
    stopped answering, so it was removed.)
  - `engine_fallback_t`: asks one provider, then another when it fails;
    `engine_move_t.source` names the one that answered. The analysis uses it
    (lichess's cloud eval, then Stockfish).
  - `engine_random`: a random legal move, no network. Used by the tests, and
    by the simulator with `SIM_ENGINE=random`.
  - All requests go through the HTTP HAL (`src/hal/http_client.h`).
- Levels 1..8 (`engine_level`): a search depth, plus a share of random moves
  at the low levels. stockfish.online has no skill setting, and even depth 6
  is strong. Levels 7 and 8 never play a random move.

  | Level | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
  |---|---|---|---|---|---|---|---|---|
  | Depth | 6 | 6 | 6 | 6 | 8 | 10 | 12 | 15 |
  | Random moves | 50% | 35% | 25% | 15% | 8% | 3% | 0 | 0 |

- `engine_job.h`: runs one request at a time on a background pthread (16 KB
  stack, enough for a TLS handshake). The UI polls it from an LVGL timer, so
  no LVGL call happens off the LVGL task. Cancelling (Undo, New) drops a late
  answer.

## Errors the screen shows

The game shows the reason when stockfish.online fails, e.g.
`stockfish.online did not answer`. The analysis shows one only when both
lichess's cloud eval and stockfish.online fail, with both reasons separated
by "; ".

| Situation | Text, per service |
|---|---|
| No connection, or no answer within the timeout | `<service> did not answer` |
| HTTP error, e.g. a gateway timeout | `<service>: HTTP 504` |
| The service reports an error | `<service>: <its text>`, e.g. `Invalid FEN` |
| The reply has no move | `<service>: no move in the reply` |
| The move is illegal | `Stockfish sent an illegal move (<move>)` |

## Tests

- `tests/engine_test.c`:
  - parsing of the replies seen from stockfish.online, including its errors
    (invalid FEN, depth limits);
  - the fallback with two fake services: failure, skipping, both down;
  - levels;
  - the random mover;
  - `engine_job`, including cancelling and the share of random moves at
    level 1.
- `tests/app_ui_test.c`: games against a scripted engine, covering the
  thinking state, undo, an engine error and Retry, an illegal reply, and the
  computer playing white.

Later: a self-hosted Stockfish provider, and lichess's AI (M3).
