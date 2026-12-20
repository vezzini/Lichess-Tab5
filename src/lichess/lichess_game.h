// A game on lichess played with the Board API: challenge the AI, follow the
// game stream, send moves and other actions. Shared by the firmware and the
// simulator (no ESP-IDF headers).
//
// Parsing (lichess_game_apply_line) is pure and tested on its own. The
// requests block; the session (lichess_session.h) runs the stream on a
// background thread.
#pragma once
#include "chess_core/chess_core.h"
#include "lichess/lichess.h"
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LICHESS_GAME_ID_MAX  16
#define LICHESS_MOVES_MAX    6144    /* UCI moves, space-separated: ~1000 plies */

typedef struct {
    char id[LICHESS_USERNAME_MAX];   /* "" for the AI */
    char name[LICHESS_USERNAME_MAX];
    int  rating;                     /* 0 if unknown */
    int  ai_level;                   /* 1..8 for lichess's AI, else 0 */
    char title[8];                   /* "GM", "FM", "BOT"... or "" */
} lichess_player_t;

typedef struct {
    /* From gameFull (the stream's first line, and again after a reconnect). */
    bool full;                       /* a gameFull has been seen */
    char id[LICHESS_GAME_ID_MAX];
    bool rated;
    char speed[16];                  /* "blitz", "rapid", "classical", "correspondence" */
    int  clock_initial_ms, clock_increment_ms;   /* 0 without a clock */
    char initial_fen[100];           /* "startpos" or a FEN */
    lichess_player_t white, black;

    /* From gameState (and the state inside gameFull). */
    char moves[LICHESS_MOVES_MAX];   /* UCI, space-separated, as lichess sends them */
    int  wtime_ms, btime_ms;         /* clock left when this state was sent */
    int  winc_ms, binc_ms;
    char status[32];                 /* "started", "mate", "resign", "insufficientMaterialClaim"... */
    char winner[8];                  /* "white", "black" or "" */
    bool wdraw, bdraw;               /* a side is offering a draw */
    bool wtakeback, btakeback;       /* a side is proposing a takeback */

    /* From opponentGone. */
    bool opponent_gone;
    int  claim_win_in_s;             /* -1 if not given */
} lichess_game_t;

typedef enum {
    LICHESS_LINE_KEEPALIVE,          /* empty line */
    LICHESS_LINE_GAME_FULL,
    LICHESS_LINE_GAME_STATE,
    LICHESS_LINE_CHAT,
    LICHESS_LINE_OPPONENT_GONE,
    LICHESS_LINE_OTHER,              /* an unknown type: ignored */
    LICHESS_LINE_ERROR,              /* not JSON, or an {"error": ...} reply */
} lichess_line_t;

/** Fold one line of the game stream into *g. Returns what the line was. */
lichess_line_t lichess_game_apply_line(lichess_game_t *g, const char *line);

/** True once the status is final (anything but "created" and "started"). */
bool lichess_game_over(const lichess_game_t *g);

/** The number of moves (plies) in g->moves. */
int lichess_game_ply_count(const lichess_game_t *g);

/** Set *board to the game's position: the initial position, then every move.
 *  Castling sent as king-takes-own-rook (e1h1) is played as e1g1. Returns
 *  the number of moves played; fewer than lichess_game_ply_count means a
 *  move was not legal (the board stops before it). */
int lichess_game_replay(const lichess_game_t *g, cc_game_t *board);

/** Which colour the signed-in account plays: 'w', 'b', or 0 if neither. */
char lichess_game_my_color(const lichess_game_t *g, const char *my_id);

/* ---- requests (blocking; no LVGL) --------------------------------------- */

typedef enum { LICHESS_COLOR_RANDOM, LICHESS_COLOR_WHITE, LICHESS_COLOR_BLACK } lichess_color_t;

/** POST /api/challenge/ai: a casual game against lichess's AI at `level`
 *  (1..8) with a clock of `limit_s` + `increment_s` (blitz or slower: lichess
 *  does not allow bullet on the Board API). Writes the game id. */
bool lichess_challenge_ai(int level, int limit_s, int increment_s, lichess_color_t color,
                          char game_id[LICHESS_GAME_ID_MAX], char *err, size_t err_len);

/** POST /api/board/game/{id}/move/{uci}. */
bool lichess_move(const char *game_id, const char *uci, char *err, size_t err_len);

/** POST /api/board/game/{id}/resign, /abort, and /draw/{yes|no}
 *  (yes: offer a draw or accept one; no: decline the opponent's offer). */
bool lichess_resign(const char *game_id, char *err, size_t err_len);
bool lichess_abort(const char *game_id, char *err, size_t err_len);
bool lichess_draw(const char *game_id, bool yes, char *err, size_t err_len);

/** POST /api/board/game/{id}/takeback/{yes|no} (yes: propose a takeback or
 *  accept one; no: decline the opponent's proposal). */
bool lichess_takeback(const char *game_id, bool yes, char *err, size_t err_len);

/** POST /api/challenge/{id}/accept, /decline (reason: a lichess key such as
 *  "generic", "tooFast", "variant"; NULL for none) and /cancel. */
bool lichess_challenge_accept(const char *challenge_id, char *err, size_t err_len);
bool lichess_challenge_decline(const char *challenge_id, const char *reason, char *err, size_t err_len);
bool lichess_challenge_cancel(const char *challenge_id, char *err, size_t err_len);

/** lichess's error in a reply line, as "lichess: ..." ({"error": "..."}, or
 *  {"error": {"field": ["..."]}} for a form). Leaves *out alone if none. */
void lichess_error_text(const char *line, char *out, size_t len);

/** POST /api/board/game/{id}/claim-victory: once the opponent has been gone
 *  for long enough (opponentGone with claimWinInSeconds 0). */
bool lichess_claim_victory(const char *game_id, char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
