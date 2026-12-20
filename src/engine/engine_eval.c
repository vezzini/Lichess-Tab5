#include "engine/engine_eval.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#define THREAD_STACK (16 * 1024)        /* TLS handshakes need a big stack (mbedTLS) */
#else
#define THREAD_STACK (256 * 1024)       /* OpenSSL under libcurl needs more */
#endif

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static bool s_running;                  /* the thread is alive */
static unsigned s_gen;                  /* bumped by every new question and by cancel */
static bool s_waiting;                  /* a question not yet sent */
static const engine_provider_t *s_provider;
static char s_fen[ENGINE_EVAL_FEN_MAX]; /* the newest question */
static int s_depth;
static bool s_have;                     /* s_result answers the newest question */
static engine_eval_result_t s_result;
static int s_interval_ms = 1000;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void *eval_thread(void *arg)
{
    (void)arg;
    long long last = 0;
    for (;;) {
        pthread_mutex_lock(&s_lock);
        if (!s_waiting) {
            s_running = false;
            pthread_mutex_unlock(&s_lock);
            return NULL;
        }
        int wait = s_interval_ms - (int)(now_ms() - last);
        pthread_mutex_unlock(&s_lock);
        if (last && wait > 0) {             /* the pause between requests; a newer question may come */
            usleep((useconds_t)(wait > 100 ? 100 : wait) * 1000);
            continue;
        }

        pthread_mutex_lock(&s_lock);
        s_waiting = false;
        unsigned gen = s_gen;
        const engine_provider_t *p = s_provider;
        char fen[ENGINE_EVAL_FEN_MAX];
        snprintf(fen, sizeof(fen), "%s", s_fen);
        int depth = s_depth;
        pthread_mutex_unlock(&s_lock);

        engine_eval_result_t r;
        memset(&r, 0, sizeof(r));
        snprintf(r.fen, sizeof(r.fen), "%s", fen);
        last = now_ms();
        r.ok = p->best_move(p, fen, depth, &r.move, r.err, sizeof(r.err));
        if (r.ok && !r.move.source) r.move.source = p->name;

        pthread_mutex_lock(&s_lock);
        if (gen == s_gen) {                 /* still the newest question */
            s_result = r;
            s_have = true;
        }
        pthread_mutex_unlock(&s_lock);
    }
}

bool engine_eval_ask(const engine_provider_t *provider, const char *fen, int depth)
{
    pthread_mutex_lock(&s_lock);
    if (strcmp(fen, s_fen) == 0 && provider == s_provider && (s_waiting || s_running || s_have)) {
        pthread_mutex_unlock(&s_lock);
        return true;                        /* asked already */
    }
    s_gen++;
    s_provider = provider;
    snprintf(s_fen, sizeof(s_fen), "%s", fen);
    s_depth = depth;
    s_waiting = true;
    s_have = false;
    bool start = !s_running;
    s_running = true;
    pthread_mutex_unlock(&s_lock);
    if (!start) return true;

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, eval_thread, NULL) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        printf("analysis: cannot start the thread\n");
        pthread_mutex_lock(&s_lock);
        s_running = s_waiting = false;
        s_fen[0] = '\0';
        pthread_mutex_unlock(&s_lock);
    }
    return ok;
}

bool engine_eval_poll(engine_eval_result_t *out)
{
    pthread_mutex_lock(&s_lock);
    bool have = s_have;
    if (have) {
        *out = s_result;
        s_have = false;
    }
    pthread_mutex_unlock(&s_lock);
    return have;
}

void engine_eval_cancel(void)
{
    pthread_mutex_lock(&s_lock);
    s_gen++;
    s_waiting = s_have = false;
    s_fen[0] = '\0';
    pthread_mutex_unlock(&s_lock);
}

void engine_eval_set_interval_ms(int ms)
{
    pthread_mutex_lock(&s_lock);
    s_interval_ms = ms;
    pthread_mutex_unlock(&s_lock);
}
