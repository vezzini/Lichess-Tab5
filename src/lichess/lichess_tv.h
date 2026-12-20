// lichess TV (GET /api/tv/feed): the game lichess features, move by move.
// Shared by the firmware and the simulator.
//
// The feed is anonymous NDJSON. A "featured" line names the game, its
// players and the position; lichess sends it again when it moves on to the
// next game. A "fen" line follows each move: the position, the move in UCI
// and both clocks in seconds.
//
// lichess_tv_parse is pure and tested on its own. lichess_tv_start keeps the
// feed open on a background thread (reconnecting after a drop) and keeps the
// latest state for the UI, which polls it from an LVGL timer.
#pragma once
#include "lichess/lichess_game.h"
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char name[LICHESS_USERNAME_MAX];
    char title[8];                       /* "GM", "BOT", ... or "" */
    int  rating;                         /* 0 if none */
    int  seconds;                        /* on the clock, -1 if not known */
} lichess_tv_player_t;

typedef enum { LICHESS_TV_NONE, LICHESS_TV_FEATURED, LICHESS_TV_MOVE } lichess_tv_kind_t;

typedef struct {
    char id[LICHESS_GAME_ID_MAX];        /* the game */
    char orientation;                    /* 'w'/'b': the side lichess shows at the bottom */
    lichess_tv_player_t player[2];       /* white, black */
    char fen[100];
    char last_move[6];                   /* UCI, "" before the first move */
} lichess_tv_t;

/** Read one line of the feed into `tv`. A featured line replaces it all; a
 *  move line updates the position, last move and clocks and keeps the rest.
 *  Returns what the line was; LICHESS_TV_NONE leaves `tv` unchanged. */
lichess_tv_kind_t lichess_tv_parse(const char *line, lichess_tv_t *tv);

/* ---- the background feed ------------------------------------------------ */

typedef enum {
    LICHESS_TV_OFF,
    LICHESS_TV_CONNECTING,
    LICHESS_TV_LIVE,
    LICHESS_TV_RECONNECTING,             /* dropped; trying again (see err) */
} lichess_tv_state_t;

/** Open the feed (restarts it if open). False if the thread cannot start. */
bool lichess_tv_start(void);
void lichess_tv_stop(void);

/** The latest state, if it changed since `*seen` (then `*seen` is updated).
 *  Start with *seen = 0. */
bool lichess_tv_poll(lichess_tv_t *tv, unsigned *seen);

lichess_tv_state_t lichess_tv_state(char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
