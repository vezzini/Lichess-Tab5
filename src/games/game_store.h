// Saved games: PGN files in <files root>/games (hal/storage.h), named
// game-0001.pgn, game-0002.pgn, ... Shared by the firmware and the sim.
#pragma once
#include "chess_core/chess_core.h"
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define GAME_STORE_NAME_MAX 32

/** Write `g` as PGN. If `name` is empty, the next free game-NNNN.pgn is
 *  chosen and written into `name`; otherwise that file is replaced (a game
 *  that went on after an undo keeps its file). The file is written to a
 *  temporary name first and renamed, so a power cut leaves the old or the
 *  new version. Returns false on any file error. */
bool game_store_save(const cc_game_t *g, char name[GAME_STORE_NAME_MAX]);

/** Full path of a saved game, for reading it back. */
void game_store_path(const char *name, char *out, size_t len);

#ifdef __cplusplus
}
#endif
