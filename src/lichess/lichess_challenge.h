// Challenges: one sent to a player by name, and answers to the ones we get.
//
// Sent: POST /api/challenge/{username} with keepAliveStream, held open on a
// background thread. lichess first writes the challenge (its id is the game's
// id once accepted), then {"done": "accepted" | "declined" | "canceled"} and
// closes. The game itself is announced on the event stream (gameStart), the
// reason for a decline too (challengeDeclined): lichess_events.h.
//
// Received: they arrive on the event stream; lichess_challenge_answer accepts
// or declines one without blocking the UI.
//
// The Board API plays blitz or slower from a challenge (bullet is refused).
#pragma once
#include "lichess/lichess_game.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LICHESS_CHALLENGE_OFF,
    LICHESS_CHALLENGE_SENDING,     /* asking lichess to send it */
    LICHESS_CHALLENGE_WAITING,     /* sent: waiting for the player */
    LICHESS_CHALLENGE_ACCEPTED,    /* a gameStart with the same id follows */
    LICHESS_CHALLENGE_DECLINED,
    LICHESS_CHALLENGE_CANCELED,    /* withdrawn or ended by lichess */
    LICHESS_CHALLENGE_FAILED,      /* refused, or the connection dropped (see err) */
} lichess_challenge_state_t;

typedef struct {
    lichess_challenge_state_t state;
    char id[LICHESS_GAME_ID_MAX];  /* "" until lichess gave one */
    char err[128];
} lichess_challenge_status_t;

/** True if the Board API can play a game on this clock from a challenge
 *  (blitz or slower: limit + 40 x increment >= 180 s). */
bool lichess_challenge_clock_ok(int limit_s, int increment_s);

/** True for a name lichess could have: 2 to 30 letters, digits, '_' or '-'. */
bool lichess_username_ok(const char *name);

/** Challenge `username` (replaces a challenge still out). */
bool lichess_challenge_start(const char *username, int limit_s, int increment_s, bool rated,
                             lichess_color_t color);

/** Stop following the challenge. `withdraw`: cancel it on lichess too (unless
 *  it was answered). Not once its game started: a cancel would abort it. */
void lichess_challenge_stop(bool withdraw);

void lichess_challenge_status(lichess_challenge_status_t *st);

/** Accept, or decline with `reason` (a lichess key, NULL for "generic"), a
 *  challenge sent to us. Runs on its own thread; a failure is reported once
 *  by lichess_challenge_answer_error. */
bool lichess_challenge_answer(const char *challenge_id, bool accept, const char *reason);

/** The last answer's failure ("" if none); clears it. */
void lichess_challenge_answer_error(char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
