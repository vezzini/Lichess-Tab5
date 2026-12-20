// The account's event stream (GET /api/stream/event): games starting and
// ending, challenges arriving, cancelled or declined. Shared by the firmware
// and the simulator.
//
// lichess_event_parse is pure and tested on its own. lichess_events_start
// keeps the stream open on a background thread (reconnecting after a drop)
// and queues the events for the UI, which polls them from an LVGL timer.
// lichess allows one event stream per token: opening it closes the previous
// one. When it opens, lichess sends every current game and challenge again.
#pragma once
#include "lichess/lichess_game.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LICHESS_EVENT_NONE,
    LICHESS_EVENT_GAME_START,
    LICHESS_EVENT_GAME_FINISH,
    LICHESS_EVENT_CHALLENGE,             /* a challenge, to us (incoming) or from us */
    LICHESS_EVENT_CHALLENGE_CANCELED,
    LICHESS_EVENT_CHALLENGE_DECLINED,
} lichess_event_kind_t;

typedef struct {
    lichess_event_kind_t kind;
    char id[LICHESS_GAME_ID_MAX];        /* game id, or the challenge id (= the game id once accepted) */

    /* The other player: the opponent of a game, the other side of a challenge. */
    char opponent[LICHESS_USERNAME_MAX]; /* as lichess writes the name ("lichess AI level 3" for the AI) */
    char opponent_id[LICHESS_USERNAME_MAX];
    char opponent_title[8];              /* "GM", "BOT", ... or "" */
    int  opponent_rating;                /* 0 if none */
    int  opponent_ai;                    /* 1..8 for lichess's AI, else 0 */

    char color;                          /* our colour 'w'/'b' if known, else 0 */
    bool rated;
    char speed[16];                      /* "blitz", "rapid", "classical", "correspondence", ... */

    /* Games. */
    char source[16];                     /* "lobby" (a seek), "friend" (a challenge), "ai", ... */
    bool my_turn;
    int  seconds_left;                   /* on our clock, -1 if not given */
    char winner[8];                      /* gameFinish: "white", "black" or "" */

    /* Challenges. */
    bool incoming;                       /* sent to us (else we sent it) */
    int  limit_s, increment_s;           /* the clock; -1 for correspondence or unlimited */
    int  days;                           /* correspondence: days per move, else 0 */
    char variant[16];                    /* "standard", "chess960", ... */
    char decline_reason[96];             /* declined: lichess's words */
} lichess_event_t;

/** Read one line of the event stream. `my_id` (lower case) tells incoming
 *  challenges from ours when lichess leaves out "direction". Returns the kind,
 *  LICHESS_EVENT_NONE for a keep-alive or a line it does not know. */
lichess_event_kind_t lichess_event_parse(const char *line, const char *my_id, lichess_event_t *ev);

/* ---- the background stream ---------------------------------------------- */

typedef enum {
    LICHESS_EVENTS_OFF,
    LICHESS_EVENTS_CONNECTING,
    LICHESS_EVENTS_LIVE,
    LICHESS_EVENTS_RECONNECTING,         /* dropped; trying again */
    LICHESS_EVENTS_FAILED,               /* the token cannot read events (see err) */
} lichess_events_state_t;

/** Open the stream for the signed-in account (lichess_account()). False if
 *  not signed in. Restarts it if it is open. */
bool lichess_events_start(void);
void lichess_events_stop(void);

/** The next queued event (oldest first); false if none. Up to 32 are kept;
 *  older ones are dropped if the UI does not keep up. */
bool lichess_events_poll(lichess_event_t *ev);

lichess_events_state_t lichess_events_state(char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
