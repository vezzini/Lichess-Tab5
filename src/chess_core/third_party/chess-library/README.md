# chess-library (vendored)

Single-header C++17 chess move generator by disservin, MIT licence (see LICENSE).

- Source: https://github.com/Disservin/chess-library
- Pinned commit: `e6ef6b7a54a38534864f4cdafe8354162cd3e23e` (2026-11-25), file `include/chess.hpp`
- One local patch: a `CHESS_LIB_LARGE_TABLE` hook (empty by default) on the
  `RookAttacks` and `BishopAttacks` declarations, so the firmware can put these
  ~840 KB tables in PSRAM. Re-apply it when updating (search for "Lichess-Tab5 patch").
- Only `src/chess_core/chess_core.cpp` includes it; the rest of the app uses the C API in `chess_core.h`.

To update: download `include/chess.hpp` and `LICENSE` at the new commit, replace both files, update the commit above, and run the chess_core tests.
