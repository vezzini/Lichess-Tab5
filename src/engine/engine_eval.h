// Analysis on a background thread, apart from engine_job (which plays the
// computer's moves): the eval bar and hints ask about the position on the
// board, which changes as moves are made, so only the newest question
// counts. A question asked while one is running waits for it and replaces
// any other waiting one; at most one request a second goes out (the free
// services, and lichess, ask for that). The UI polls from an LVGL timer.
#pragma once
#include "engine/engine.h"
#ifdef __cplusplus
extern "C" {
#endif

#define ENGINE_EVAL_FEN_MAX 100

typedef struct {
    char fen[ENGINE_EVAL_FEN_MAX];   /* the position it is about */
    bool ok;
    engine_move_t move;              /* ok: the best move and the score */
    char err[128];                   /* !ok: why not */
} engine_eval_result_t;

/** Ask about `fen` (searched to `depth` where the provider searches). Asking
 *  about the position already asked does nothing. False if the thread cannot
 *  start. */
bool engine_eval_ask(const engine_provider_t *provider, const char *fen, int depth);

/** The answer to the newest question, once (then false until the next). */
bool engine_eval_poll(engine_eval_result_t *out);

/** Forget the questions: an answer still coming is dropped. */
void engine_eval_cancel(void);

/** The minimum time between two requests (default 1000 ms; tests use 0). */
void engine_eval_set_interval_ms(int ms);

#ifdef __cplusplus
}
#endif
