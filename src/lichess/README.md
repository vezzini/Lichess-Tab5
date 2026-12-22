# lichess

lichess.org API client on top of `hal/http_client.h`, shared by the firmware
and the simulator. It uses cJSON: ESP-IDF's `json` component on the device,
and fetched by `sim/CMakeLists.txt` for the simulator.

## Done (M3 step 1)

- `lichess_set_token`: the personal API token. It needs the scopes
  `board:play` and `challenge:write`; you can create one at
  https://lichess.org/account/oauth/token/create?scopes[]=board:play&scopes[]=challenge:write&description=Lichess-Tab5
  - From a browser (M3 step 6, `src/setup/token_setup.c`): open the menu
    (top right) → "lichess account". The box shows
    an address (http://<the Tab5's IP>/; http://localhost:8080/ in the
    simulator), a 6-digit code and a QR code. Scan the QR code with a phone
    (it opens the page with the code filled in), or open the address on a
    computer on the same network and type the code. The page links to
    lichess's token form with the scopes ticked; a browser that is not
    logged in to lichess takes the "Log in" link, which returns to the form.
    Then paste the token. The Tab5 checks the
    token with lichess, saves it (NVS on the Tab5, `~/.tab5chess/token` in
    the simulator) and signs in. The page runs only while the box is open,
    and it locks after 5 wrong codes. It is plain HTTP, so the token crosses
    the local network unencrypted. Sign out in the same box.
  - At build time, as a fallback: menuconfig → Lichess-Tab5 → lichess API
    token, kept in the git-ignored `firmware/sdkconfig`. A token saved from
    the browser comes first. Either way the token is stored in plain text
    (NVS, not encrypted).
  - In the simulator `$LICHESS_TOKEN` comes before the saved token.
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

## M4: online play (done)

- `lichess_events.h` (step 1): the account's event stream
  (`GET /api/stream/event`): games starting and ending, challenges arriving,
  cancelled or declined. It is open while signed in and reconnects after a
  drop. lichess allows one per token, and resends every current game and
  challenge when it opens.
- `lichess_seek.h` (step 2): a public seek (`POST /api/board/seek`), held
  open on a background thread. The Board API seeks rapid and classical only
  (limit + 40 x increment >= 8 minutes). When someone accepts, lichess closes
  the seek and the event stream announces the game (gameStart, source
  "lobby"); the screen then follows it like an AI game.
- New game → "Online": colour, a rapid or classical clock, Casual or Rated.
  "Searching for an opponent" with Cancel. The clocks show titles and
  ratings.
- Offers (step 3): a bar under the move list shows the opponent's draw or
  takeback offer with Accept / Decline (`draw/yes|no`, `takeback/yes|no`),
  and our own pending offer. In a lichess game Undo asks for a takeback.
  When the opponent leaves (opponentGone), the bar counts down lichess's
  `claimWinInSeconds`, then offers Claim win (`claim-victory`).
- `lichess_challenge.h` (step 4): a challenge to a player by name
  (`POST /api/challenge/{name}` with `keepAliveStream`, held open until
  lichess writes `{"done": ...}`; withdrawn with `/cancel`, never once its game
  started, since that would abort it), and Accept / Decline for challenges to
  us (`/accept`, `/decline` with a reason). A challenge may be blitz; bullet
  is refused for the Board API.
- New game → Online → "vs": "Anyone" seeks, a name (typed on the on-screen
  keyboard, remembered) challenges that player. A challenge to us shows a
  box (Later / Decline / Accept) when no game is being played on lichess;
  variants, correspondence and bullet can only be declined.
- Resuming (step 5): when the event stream opens, lichess sends a gameStart
  for every game in progress. One the Tab5 is not following (after a
  restart, say) is offered in a "Game in progress" box (Resume / Later),
  once nothing else is going on. Correspondence and variant games are not
  offered. "Later" (here and for challenges) is remembered while the Tab5
  runs.
- Wi-Fi (step 5, `firmware/main`): after a drop, or if joining failed at
  boot, the Tab5 keeps rejoining (5 quick tries, then every 5 s, 10 s, ...
  up to a minute). The status line says "Wi-Fi lost: reconnecting..."; when
  Wi-Fi is back, lichess.org is checked again and the sign-in done if it
  never was. The event and game streams reconnect on their own.

Tests: `tests/lichess_events_test.c`, and an online game in
`tests/app_ui_test.c`.

M4 was tested on the Tab5 (seeks, a challenge to a bot, resuming after a
restart); offers from a person, incoming challenges and a Wi-Fi drop only in
the simulator so far.

## M5: lichess extras (done)

- `lichess_puzzle.h` (step 1): the puzzle of the day (`/api/puzzle/daily`)
  or a random one (`/api/puzzle/next`), fetched without the token, so they
  do not count for the account's puzzle rating. A puzzle starts at
  `puzzle.fen` (after the opponent's `lastMove`, which the board marks); the
  side to move solves it, `solution[]` alternating with lichess's replies.
- Puzzles (from the menu): Puzzle of the day, Random puzzle. A wrong
  move is taken back ("with help"); any mate counts where the solution mates;
  Hint names the piece to move; Solution plays the rest; Next loads another.
  Puzzles are not saved.
- The menu is a button at the top right: New game, Puzzle of the day,
  Random puzzle, and the settings Wi-Fi and lichess account (the network line
  at the bottom is no longer a button).
- Wi-Fi (`src/setup/wifi_setup.c`): the box scans for networks (strongest
  first, open ones marked); a tap asks for the password on the on-screen
  keyboard (Show / Hide) and joins. A network that works is saved (NVS, not
  encrypted) and used at boot ahead of the one set at build time;
  one that does not goes back to the network the Tab5 was on. A join leaves
  the current network first (the driver ignores a connect while associated)
  and gives up at the first refusal of the password.
- `lichess_tv.h` (step 2): lichess TV (`/api/tv/feed`, without the token).
  A `featured` line names the game, its players (title, rating, clock) and
  the side lichess shows at the bottom; lichess sends it again for each new
  game. A `fen` line follows every move: the full FEN, the move in UCI and
  both clocks in seconds. The thread keeps only the latest state; the UI
  plays the move on its board when it follows from the position shown (so
  the move list grows), and otherwise sets the FEN (a new game, or moves
  missed). The board cannot be moved; New or the menu leaves TV, and so does
  anything that starts a game (the feed is closed then). Nothing is saved.
- The move list starts with "..." when black moves first (a puzzle, TV).

- `lichess_eval.h` (step 3): lichess's cloud eval (`/api/cloud-eval`,
  without the token) as an `engine_provider_t`: instant and deep, but only
  for positions someone analysed on lichess (404 otherwise). The UI puts it
  in front of Stockfish (`engine_fallback_t`, no skipping after a 404), so
  every position gets an answer. `src/engine/engine_eval.h` runs the
  questions on their own thread, apart from the computer opponent's
  `engine_job`: only the newest position counts, at most one request a second.
- The eval bar (menu: "Eval bar: on/off", saved as "evalbar"; off at first)
  and Hint (the Draw button's place) in games against a friend or the
  computer only: never in lichess games (fair play), puzzles (they have their
  own hint) or TV. The bar shows lichess's winning chances for the score
  (from white's side, white's share from white's end of the board) and the
  score: "+0.3", "#-2"; after the game the result. A hint marks the move in
  blue and names it, with its source and depth; the next move clears it.

- Game review (step 4): the menu's "Saved games" lists the games in
  `games/` newest first (`game_store_list`, up to 30) with players, result,
  moves and date. A tap opens one (`cc_import_pgn`: tags, SAN moves from the
  start or the FEN tag; comments, NAGs and variations skipped) at its start;
  the arrows step through it (first, back, next, last), a tap on a move in
  the list jumps there, and the list always shows the whole game. The board
  faces the Tab5's player ("Player", or the lichess account). The eval bar
  and "Best move" work as in a game, since the game is over. A PGN that does
  not read to the end opens up to the bad move, with the reason. Nothing is
  saved for a review.

Tests: `tests/lichess_puzzle_test.c`, `tests/lichess_tv_test.c`,
`tests/analysis_test.c`, SAN and PGN reading in `tests/chess_core_test.c`,
the list in `tests/game_store_test.c`, and a puzzle, TV, the analysis and a
review in `tests/app_ui_test.c`.

M5 was tested on the Tab5 (step 5): puzzles, TV, the eval bar and hints
(lichess cloud, then stockfish.online out of the book), a restart with the
eval bar on, reviewing a saved game, and the Wi-Fi settings. Switching the
Tab5 off with the power button while on USB gives a few watchdog restarts
instead; that is the Tab5's power circuit, not the app.

## Done (M6): polish and hardening

Finished with release 0.6.2 (2026-12-21), tested on the Tab5. Release 0.7.0
(2026-12-22) stops the false "watchdog" crash reports after a press of the
power button; it was tested on the Tab5, installed over the air.

No secure boot, flash or NVS encryption (decided 2026-12-21).

- Sounds (step 1): `src/audio/sound_synth.c` makes them in code (no sound
  files): a wooden knock for a move, two for a capture, two rising tones for
  check, three beeps when your lichess clock runs low (once a game, under
  20 s or an eighth of the starting time), and a rising arpeggio when a game
  ends or a puzzle is solved. The firmware plays them through the ES8388 from
  a task of its own (`hal_audio_esp.c`); the sim only counts them. The UI
  plays one for each new move in the same game, whoever made it (you, the
  computer, lichess, TV, a puzzle, a step in a review), and none for a new
  game, a jump or a move taken back.
- The menu's "Sound" (loud, soft, off) and
  "Brightness" (100, 75, 50, 25%) step through their levels with the menu
  open and are kept ("sound", "bright").

Tests: `tests/sound_test.c`, and the sounds and both settings in
`tests/app_ui_test.c`.

- Board themes (step 2): Brown (the default), Blue, Green, Grey and Purple
  (`board_view_set_theme`). On the Blue board the hint is orange instead of
  blue. The menu's "Board" steps through them with the menu open and keeps
  the choice ("board"). The menu's buttons are a little shorter, so six
  settings fit, and the note that a puzzle or TV resigns a lichess game sits
  under the Play column.

Tests: the themes in `tests/board_view_test.c`, the setting and the menu
during a lichess game in `tests/app_ui_test.c`.

- Battery and sleep (step 3): `hal_power_esp.c` turns battery charging on
  at start-up (the IP2326 charger is off until the firmware enables it, as
  in M5Stack's own demo) and reads the pack voltage from the INA226 at 0x41;
  `src/power/battery.c` turns it into charge left. USB power is told from
  the INA226's current (the pack charging, or nearly no current, rather than
  the few hundred mA drawn on battery); the charger's status pin only says
  whether it is charging. The panel shows a battery by the menu button: five
  bars, one for every 20%, with the percentage below, in red at 10% or less.
  On USB power a bolt sits in it and the bars fill up again and again.
  No touch for 2 minutes dims the screen, 5 minutes turns it off; the first
  touch after that only wakes it. The screen stays on through a lichess game
  and for a challenge or a game to resume; lichess TV only dims.
- The menu has three columns: Play (games, puzzles, TV), Settings (eval
  bar, sound, brightness, board) and Device (Wi-Fi, lichess account, power
  off). "Power off" switches the Tab5 off on battery (pulses on the power-off
  line of the IO expander at 0x44); on USB power it cannot, and says so.

Tests: `tests/battery_test.c`; the battery shown, dimming, the screen off and
the waking touch, and switching off in `tests/app_ui_test.c`.

- Crash logging (step 4): `crash_log_esp.c` keeps the last 3 KB of log lines
  in RAM that a reset leaves alone, and a panic adds its reason, the task
  and the program counter, return address and stack pointer (for abort(),
  its message with the caller's address). At the next start after a panic,
  the interrupt watchdog or a brown-out, the report goes over USB and
  is appended to
  `crash.log` on the storage partition (the newest 16 KB are kept), and the
  screen says "The Tab5 restarted" with a one-line summary.
  A plain core-watchdog reset is not logged (since 0.7.0): a press of the
  power button on USB gives the same reset code, which made false
  "watchdog" entries. That leaves out a hang early in a start, which only
  the bootloader's 9 s watchdog catches; the task watchdog only warns. Look up the
  addresses with `riscv32-esp-elf-addr2line -e build/lichess_tab5.elf`
  from the same build (the report names its ELF). There is no core dump: it
  would need a partition taken from the saved games. To try it, turn on
  "Crash on purpose" (`TAB5_CRASH_TEST`) in menuconfig: the firmware aborts
  30 s after a start that did not follow a crash.

Tests: the box after a crash in `tests/app_ui_test.c` (`SIM_CRASH`).

- OTA updates (step 5): "Updates" in the menu's Device column asks GitHub
  for the latest release (`src/update/update.c`), shows its version and
  notes, and installs its `lichess_tab5.bin` into the other app slot with
  a progress bar (`hal_ota_esp.c`, esp_https_ota), then restarts. Not
  during a lichess game; an unsaved game is saved first. The version is
  `firmware/version.txt`. The firmware takes an update only if it is signed
  (ECDSA P-256) with a key that signed the running firmware, checked in
  software (the P4's ECDSA hardware is not reliable for every input). With
  rollback on, a new version that does not run for 20 s goes back to the
  one before. Releases are signed with a key on a YubiKey: see
  [docs/releasing.md](../../docs/releasing.md).

Tests: `tests/update_test.c`, and the Updates box in `tests/app_ui_test.c`.

