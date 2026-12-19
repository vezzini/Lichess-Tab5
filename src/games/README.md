# games

Saved games as PGN files, shared by the firmware and the simulator.

- `game_store_save(game, tags, name)` writes the game to `<files root>/games/`.
  - With an empty `name`, it picks the next free `game-NNNN.pgn` (one above
    the highest number in the folder).
  - With a name, it replaces that file.
  - It writes to `<name>.tmp` first and then renames, so a power cut leaves
    either the old file or the new one.
- The files root comes from the storage HAL (`src/hal/storage.h`):
  - on the Tab5, LittleFS on the `storage` partition, mounted at `/littlefs`
    and formatted the first time;
  - in the simulator, `$TAB5_DATA_DIR`, otherwise `~/.tab5chess`.
- PGN tags come from the caller (Event, White, Black, Round). Site
  defaults to "Lichess-Tab5".
  - The Date tag stays `????.??.??` until the clock is set; the firmware
    has no SNTP yet.

## When the screen saves (src/ui/app_ui.c)

- When a game ends (checkmate or a draw).
- When New starts another game; an unfinished game is saved with result `*`.
- A game keeps its file: if play goes on after Undo, the next save replaces
  it.

Tests: `tests/game_store_test.c` (numbering, replacing, PGN text) and the
save checks in `tests/app_ui_test.c`. Run with `ctest --test-dir sim/build`.

There is no way yet to get the files off the Tab5 (USB or upload to
lichess); that comes later.
