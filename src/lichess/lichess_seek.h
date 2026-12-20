// A public seek (POST /api/board/seek): look for a random opponent. The seek
// lives as long as its connection: a background thread holds it open (and
// seeks again after a drop). When someone accepts, lichess closes it and
// announces the game on the event stream (lichess_events.h, gameStart with
// source "lobby"); open that stream before seeking.
//
// The Board API seeks rapid and classical games only (an estimated length of
// 8 minutes or more: limit + 40 x increment >= 480 s).
#pragma once
#include "lichess/lichess_game.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LICHESS_SEEK_OFF,
    LICHESS_SEEK_SEARCHING,      /* the seek is up */
    LICHESS_SEEK_CLOSED,         /* lichess ended it: accepted (a gameStart follows) or expired */
    LICHESS_SEEK_FAILED,         /* refused (see err) */
} lichess_seek_state_t;

/** True if lichess lets the Board API seek this clock. */
bool lichess_seek_clock_ok(int limit_s, int increment_s);

/** Seek a game of `limit_s` + `increment_s` (replaces a running seek). */
bool lichess_seek_start(int limit_s, int increment_s, bool rated, lichess_color_t color);

/** Withdraw the seek (closes its connection). */
void lichess_seek_stop(void);

lichess_seek_state_t lichess_seek_state(char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
