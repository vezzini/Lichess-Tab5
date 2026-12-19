#include "engine/engine_job.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* A TLS handshake needs a big stack: 16 KB is enough for mbedTLS on the
 * device; OpenSSL under libcurl (the simulator) overflows it. */
#ifdef ESP_PLATFORM
#define JOB_STACK (16 * 1024)
#else
#define JOB_STACK (256 * 1024)
#endif

typedef struct {
    const engine_provider_t *provider;
    char fen[100];
    int depth;
    unsigned gen;
} job_t;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static engine_job_state_t s_state = ENGINE_JOB_IDLE;
static unsigned s_gen;                /* bumped by every start and cancel */
static engine_move_t s_move;
static char s_err[96];
static unsigned s_seed;
static bool s_seeded;

void engine_job_seed(unsigned seed)
{
    pthread_mutex_lock(&s_lock);
    s_seed = seed;
    s_seeded = true;
    pthread_mutex_unlock(&s_lock);
}

static void finish(unsigned gen, bool ok, const engine_move_t *move, const char *err)
{
    pthread_mutex_lock(&s_lock);
    if (gen == s_gen && s_state == ENGINE_JOB_THINKING) {     /* else cancelled */
        if (ok) {
            s_move = *move;
            s_state = ENGINE_JOB_DONE;
        } else {
            snprintf(s_err, sizeof(s_err), "%s", err);
            s_state = ENGINE_JOB_FAILED;
        }
    }
    pthread_mutex_unlock(&s_lock);
}

static void *job_thread(void *arg)
{
    job_t *job = arg;
    engine_move_t move;
    char err[96] = "";
    bool ok = job->provider->best_move(job->provider, job->fen, job->depth, &move, err, sizeof(err));
    finish(job->gen, ok, &move, err);
    free(job);
    return NULL;
}

bool engine_job_start(const engine_provider_t *provider, const char *fen, int level)
{
    engine_level_t lv = engine_level(level);

    pthread_mutex_lock(&s_lock);
    unsigned gen = ++s_gen;
    s_state = ENGINE_JOB_THINKING;
    if (!s_seeded) {
        s_seed = (unsigned)time(NULL) ^ (unsigned)clock();
        s_seeded = true;
    }
    s_seed = s_seed * 1103515245u + 12345u;
    bool random_move = (int)((s_seed >> 8) % 100) < lv.random_pct;
    unsigned seed = s_seed;
    pthread_mutex_unlock(&s_lock);

    if (random_move) {                        /* weaken play: no request needed */
        engine_move_t move;
        memset(&move, 0, sizeof(move));
        bool ok = engine_random_move(fen, &seed, move.uci);
        finish(gen, ok, &move, "no legal move");
        return true;
    }

    job_t *job = malloc(sizeof(*job));
    if (!job) {
        finish(gen, false, NULL, "out of memory");
        return false;
    }
    job->provider = provider;
    snprintf(job->fen, sizeof(job->fen), "%s", fen);
    job->depth = lv.depth;
    job->gen = gen;

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, JOB_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    int rc = pthread_create(&t, &attr, job_thread, job);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        free(job);
        finish(gen, false, NULL, "cannot start the engine thread");
        return false;
    }
    return true;
}

engine_job_state_t engine_job_poll(engine_move_t *move, char *err, size_t err_len)
{
    pthread_mutex_lock(&s_lock);
    engine_job_state_t st = s_state;
    if (st == ENGINE_JOB_DONE) {
        if (move) *move = s_move;
        s_state = ENGINE_JOB_IDLE;
    } else if (st == ENGINE_JOB_FAILED) {
        if (err && err_len) snprintf(err, err_len, "%s", s_err);
        s_state = ENGINE_JOB_IDLE;
    }
    pthread_mutex_unlock(&s_lock);
    return st;
}

void engine_job_cancel(void)
{
    pthread_mutex_lock(&s_lock);
    s_gen++;
    s_state = ENGINE_JOB_IDLE;
    pthread_mutex_unlock(&s_lock);
}
