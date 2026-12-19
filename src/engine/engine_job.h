// Runs one engine request at a time on a background thread (pthreads, which
// ESP-IDF provides too), so the screen stays responsive while the engine
// thinks. The UI polls from an LVGL timer; no LVGL call happens off its task.
#pragma once
#include "engine/engine.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ENGINE_JOB_IDLE,
    ENGINE_JOB_THINKING,
    ENGINE_JOB_DONE,      /* a move is ready (reported once by engine_job_poll) */
    ENGINE_JOB_FAILED,    /* the engine failed (reported once, with a reason) */
} engine_job_state_t;

/** Ask for a move in `fen` at `level` (engine_level). Some moves at low levels
 *  are random instead (no request made). Cancels any job still running. */
bool engine_job_start(const engine_provider_t *provider, const char *fen, int level);

/** State of the job. DONE fills *move, FAILED fills err; either is reported
 *  once, after which the state is IDLE again. */
engine_job_state_t engine_job_poll(engine_move_t *move, char *err, size_t err_len);

/** Forget the running job: its answer, when it comes, is dropped. */
void engine_job_cancel(void);

/** Seed for the random moves at low levels (default: from the clock). */
void engine_job_seed(unsigned seed);

#ifdef __cplusplus
}
#endif
