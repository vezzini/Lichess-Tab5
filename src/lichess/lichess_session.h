// One lichess game at a time, followed in the background: a thread keeps the
// Board API game stream open (reconnecting after a drop; the next gameFull
// resyncs everything) and a second thread sends moves and other actions in
// order. The UI polls from an LVGL timer, so no LVGL call happens off its
// task and the board never waits for the network.
#pragma once
#include "lichess/lichess_game.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LICHESS_SESSION_IDLE,          /* no game */
    LICHESS_SESSION_CHALLENGING,   /* asking lichess for a game against the AI */
    LICHESS_SESSION_CONNECTING,    /* opening the stream */
    LICHESS_SESSION_LIVE,          /* stream open */
    LICHESS_SESSION_RECONNECTING,  /* stream dropped; trying again */
    LICHESS_SESSION_ENDED,         /* the game is over and lichess closed the stream */
    LICHESS_SESSION_FAILED,        /* cannot follow the game (see err) */
} lichess_session_state_t;

typedef enum {
    LICHESS_ACTION_MOVE, LICHESS_ACTION_RESIGN, LICHESS_ACTION_ABORT,
    LICHESS_ACTION_DRAW_YES, LICHESS_ACTION_DRAW_NO,
    LICHESS_ACTION_TAKEBACK_YES, LICHESS_ACTION_TAKEBACK_NO,
    LICHESS_ACTION_CLAIM_VICTORY,
} lichess_action_t;

/** Follow game `game_id` (stops following any other). */
bool lichess_session_start(const char *game_id);

/** Challenge lichess's AI (see lichess_challenge_ai), then follow the game.
 *  The request runs on the session's thread: the call returns at once. */
bool lichess_session_challenge_ai(int level, int limit_s, int increment_s, lichess_color_t color);

/** Stop following the game. It goes on on lichess: to end it, send a resign
 *  or an abort first; those are still sent after the stop. */
void lichess_session_stop(void);

/** Queue an action for the current game; `uci` only for a move. Actions are
 *  sent one at a time, in order. False if no game or the queue is full. */
bool lichess_session_send(lichess_action_t action, const char *uci);

typedef struct {
    lichess_session_state_t state;
    char game_id[LICHESS_GAME_ID_MAX];   /* "" until lichess gave one */
    char err[128];                 /* why FAILED or RECONNECTING, else "" */
    char action_err[128];          /* a failed action, reported once, else "" */
    lichess_action_t failed_action;
    unsigned version;              /* bumps with every change of the game */
} lichess_session_status_t;

/** Status now; if the game changed since `*seen_version`, also copy it into *g
 *  and update *seen_version (returns true then). */
bool lichess_session_poll(lichess_game_t *g, unsigned *seen_version, lichess_session_status_t *status);

#ifdef __cplusplus
}
#endif
