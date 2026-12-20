// lichess puzzles: GET /api/puzzle/daily and /api/puzzle/next (anonymous: no
// token, so they do not count for the account's puzzle rating).
//
// The puzzle starts at puzzle.fen, the position after the opponent's move
// puzzle.lastMove; the side to move solves it. solution[] alternates: the
// solver's moves at even indexes, lichess's replies at odd ones (UCI).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LICHESS_PUZZLE_MOVES_MAX 24

typedef struct {
    char id[16];
    int  rating;
    int  plays;
    char fen[100];
    char last_move[6];                         /* UCI, "" if not given */
    char solution[LICHESS_PUZZLE_MOVES_MAX][6];
    int  solution_len;
    char themes[160];                          /* "fork, middlegame, short" */
    char game_id[16];                          /* the game it comes from */
    char white[40], black[40];                 /* "name (rating)" */
} lichess_puzzle_t;

/** Read a PuzzleAndGame reply. False if it is not one (or has no FEN or
 *  solution). */
bool lichess_puzzle_parse(const char *json, lichess_puzzle_t *p);

typedef enum {
    LICHESS_PUZZLE_IDLE,
    LICHESS_PUZZLE_LOADING,
    LICHESS_PUZZLE_READY,       /* lichess_puzzle_take gives it */
    LICHESS_PUZZLE_FAILED,      /* see err */
} lichess_puzzle_state_t;

/** Fetch the daily puzzle, or a random one, on a background thread. A fetch
 *  still running is dropped. */
bool lichess_puzzle_fetch(bool daily);

/** The state; READY: copies the puzzle into *p and goes back to IDLE. */
lichess_puzzle_state_t lichess_puzzle_take(lichess_puzzle_t *p, char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
