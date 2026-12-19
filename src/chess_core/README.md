# chess_core

Chess rules for the app: positions, legal moves, SAN/UCI, FEN, game status and
PGN export. A small C API (`chess_core.h`) over
[chess-library](third_party/chess-library/README.md), so the rest of the app
(C, shared by firmware and simulator) never touches C++.

- Squares 0..63 with a1 = 0; castling is a king move (`e1g1`), as on the board and in lichess's UCI.
- Tests: `tests/chess_core_test.c` (perft on five reference positions through the C API, plus
  SAN, castling, promotion, en passant, draws, undo, PGN). Run with `ctest --test-dir sim/build`.
- The firmware builds with C++ exceptions enabled because the library header contains `throw`;
  chess_core never parses SAN, the only place the library throws.
