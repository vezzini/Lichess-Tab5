// Engines that answer "best move in this position". The game screen talks to
// an engine_provider_t, so the service behind it (chess-api.com today, a
// self-hosted Stockfish or lichess later) can change without touching the UI.
// No ESP-IDF headers here (shared code, see docs/implementation-plan.md 3a).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char uci[6];        /* "e2e4", "e7e8q" */
    int  depth;         /* search depth reached, 0 if unknown or not searched */
    bool has_eval;
    int  eval_cp;       /* centipawns from white's side */
    bool has_mate;
    int  mate;          /* mate in N moves; negative: black mates */
    const char *source; /* which service answered (set by engine_stockfish), or NULL */
} engine_move_t;

typedef struct engine_provider {
    const char *name;   /* for the screen and the PGN, e.g. "chess-api.com" */
    /* Blocking (may take seconds: run it off the UI task, see engine_job.h).
     * Returns true with *out filled; false with a short reason in err. */
    bool (*best_move)(const struct engine_provider *self, const char *fen, int depth,
                      engine_move_t *out, char *err, size_t err_len);
    void *ctx;
} engine_provider_t;

/** Stockfish at https://chess-api.com/v1 (free public service, depth 1..18). */
extern const engine_provider_t engine_chessapi;

/** Stockfish at https://stockfish.online (free public service, depth 6..15:
 *  other depths are clamped). */
extern const engine_provider_t engine_stockfish_online;

/** The default: chess-api.com, and stockfish.online when that fails. After a
 *  failure chess-api.com is skipped for 5 minutes. */
extern const engine_provider_t engine_stockfish;

/** A provider that asks `primary`, then `secondary` if that fails; after a
 *  primary failure it goes straight to `secondary` for `skip_s` seconds. Use
 *  with engine_fallback_best_move and this as ctx. */
typedef struct {
    const engine_provider_t *primary, *secondary;
    int skip_s;
    long long primary_down_until;   /* time() value; 0 at start */
} engine_fallback_t;
bool engine_fallback_best_move(const engine_provider_t *self, const char *fen, int depth,
                               engine_move_t *out, char *err, size_t err_len);

/** Plays a random legal move without any network (tests, and a fallback). */
extern const engine_provider_t engine_random;

/* ---- playing strength --------------------------------------------------- */

#define ENGINE_LEVEL_MIN 1
#define ENGINE_LEVEL_MAX 8

typedef struct {
    int depth;          /* search depth asked of the engine */
    int random_pct;     /* chance of a random legal move instead, to weaken play */
} engine_level_t;

/** Level 1 (beginner) .. 8 (full strength); out-of-range values are clamped. */
engine_level_t engine_level(int level);

/* ---- helpers shared by the providers, exposed for tests ----------------- */

/** A uniformly random legal move in `fen` (queen on promotion). `*seed` is
 *  advanced. False if there is no legal move or the FEN is invalid. */
bool engine_random_move(const char *fen, unsigned *seed, char uci[6]);

/** Parse a stockfish.online reply, like engine_chessapi_parse. */
bool engine_stockfish_online_parse(int status, const char *body, engine_move_t *out,
                                   char *err, size_t err_len);

/** Parse a chess-api.com reply. HTTP status `status` (negative: no
 *  connection). True with *out filled, else false with a reason in err. */
bool engine_chessapi_parse(int status, const char *body, engine_move_t *out,
                           char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
