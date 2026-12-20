#include "lichess/lichess_session.h"
#include "hal/http_client.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A TLS handshake needs a big stack: 16 KB is enough for mbedTLS on the
 * device; OpenSSL under libcurl (the simulator) overflows it. */
#ifdef ESP_PLATFORM
#define THREAD_STACK (16 * 1024)
#else
#define THREAD_STACK (256 * 1024)
#endif
#define IDLE_MS       30000             /* no line, not even a keep-alive: reconnect */
#define QUEUE_LEN     8

/* ---- shared state (under s_lock) ---------------------------------------- */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_wake = PTHREAD_COND_INITIALIZER;
static unsigned s_gen;                  /* bumped by start and stop */
static char s_game_id[LICHESS_GAME_ID_MAX];
static lichess_game_t s_game;           /* latest state, for the UI */
static lichess_session_status_t s_status;

typedef struct { lichess_action_t action; char uci[8]; unsigned gen; char game_id[LICHESS_GAME_ID_MAX]; } job_t;
static job_t s_queue[QUEUE_LEN];
static int s_head, s_count;
static bool s_worker_running;

static void sleep_ms(int ms) { usleep((useconds_t)ms * 1000); }   /* ESP-IDF has no nanosleep */

static bool current(unsigned gen)
{
    pthread_mutex_lock(&s_lock);
    bool cur = gen == s_gen;
    pthread_mutex_unlock(&s_lock);
    return cur;
}

static void set_state(unsigned gen, lichess_session_state_t st, const char *err)
{
    pthread_mutex_lock(&s_lock);
    if (gen == s_gen) {
        s_status.state = st;
        snprintf(s_status.err, sizeof(s_status.err), "%s", err ? err : "");
    }
    pthread_mutex_unlock(&s_lock);
}

/* ---- the stream thread -------------------------------------------------- */

typedef struct {
    unsigned gen;
    char game_id[LICHESS_GAME_ID_MAX];   /* "" until the challenge is accepted */
    bool challenge;
    int level, limit_s, increment_s;
    lichess_color_t color;
    lichess_game_t work;                /* parsed on this thread, then published */
    bool saw_line;
    char error_line[128];
} stream_t;

static bool on_line(const char *line, size_t len, void *user)
{
    (void)len;
    stream_t *st = user;
    if (!current(st->gen)) return false;
    if (!line) return true;                             /* a tick: just checking for stop */
    lichess_line_t kind = lichess_game_apply_line(&st->work, line);
    if (kind == LICHESS_LINE_ERROR) {
        snprintf(st->error_line, sizeof(st->error_line), "%.120s", line);
        return true;
    }
    if (kind != LICHESS_LINE_GAME_FULL && kind != LICHESS_LINE_GAME_STATE && kind != LICHESS_LINE_OPPONENT_GONE)
        return true;
    st->saw_line = true;
    pthread_mutex_lock(&s_lock);
    if (st->gen == s_gen) {
        s_game = st->work;
        s_status.version++;
        s_status.state = LICHESS_SESSION_LIVE;
        s_status.err[0] = '\0';
    }
    pthread_mutex_unlock(&s_lock);
    return true;
}

static void *stream_thread(void *arg)
{
    stream_t *st = arg;
    if (st->challenge) {
        char err[128];
        char id[LICHESS_GAME_ID_MAX];
        bool ok = lichess_challenge_ai(st->level, st->limit_s, st->increment_s, st->color, id, err, sizeof(err));
        pthread_mutex_lock(&s_lock);
        bool cur = st->gen == s_gen;
        if (cur && ok) {
            snprintf(s_game_id, sizeof(s_game_id), "%s", id);
            snprintf(s_status.game_id, sizeof(s_status.game_id), "%s", id);
            s_status.state = LICHESS_SESSION_CONNECTING;
        } else if (cur) {
            s_status.state = LICHESS_SESSION_FAILED;
            snprintf(s_status.err, sizeof(s_status.err), "%s", err);
        }
        pthread_mutex_unlock(&s_lock);
        if (!cur || !ok) {
            free(st);
            return NULL;
        }
        snprintf(st->game_id, sizeof(st->game_id), "%s", id);
    }
    char url[160];
    snprintf(url, sizeof(url), LICHESS_URL "/api/board/game/stream/%s", st->game_id);
    int backoff_ms = 2000;
    bool first = true;
    while (current(st->gen)) {
        set_state(st->gen, first ? LICHESS_SESSION_CONNECTING : LICHESS_SESSION_RECONNECTING, NULL);
        st->saw_line = false;
        st->error_line[0] = '\0';
        int status = hal_http_stream_lines("GET", url, lichess_token(), NULL, NULL, IDLE_MS, on_line, st);
        if (!current(st->gen)) break;
        first = false;
        if (lichess_game_over(&st->work)) {
            set_state(st->gen, LICHESS_SESSION_ENDED, NULL);
            break;
        }
        char why[128];
        if (status == 404 || status == 401 || status == 403) {
            snprintf(why, sizeof(why), status == 404 ? "lichess: game %s not found" :
                     "lichess: not allowed to play game %s (token?)", st->game_id);
            set_state(st->gen, LICHESS_SESSION_FAILED, why);
            break;
        }
        int wait_ms = backoff_ms;
        if (status == 429) {
            snprintf(why, sizeof(why), "lichess: too many requests, waiting a minute");
            wait_ms = 60000;
        } else if (status == HAL_HTTP_IDLE_TIMEOUT) {
            snprintf(why, sizeof(why), "lichess stream went quiet");
        } else if (status < 0) {
            snprintf(why, sizeof(why), "connection to lichess lost");
        } else {
            snprintf(why, sizeof(why), "lichess stream closed (HTTP %d)", status);
        }
        set_state(st->gen, LICHESS_SESSION_RECONNECTING, why);
        backoff_ms = st->saw_line ? 2000 : (backoff_ms * 2 > 30000 ? 30000 : backoff_ms * 2);
        for (int t = 0; t < wait_ms && current(st->gen); t += 250) sleep_ms(250);
    }
    free(st);
    return NULL;
}

static bool spawn(void *(*fn)(void *), void *arg)
{
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    int rc = pthread_create(&t, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc == 0;
}

/* ---- the action thread -------------------------------------------------- */

static void *action_thread(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&s_lock);
        while (s_count == 0) pthread_cond_wait(&s_wake, &s_lock);
        job_t job = s_queue[s_head];
        s_head = (s_head + 1) % QUEUE_LEN;
        s_count--;
        pthread_mutex_unlock(&s_lock);
        /* A game that was left: its moves and draw offers no longer matter,
         * but a resign or an abort sent on the way out still does. */
        if (!current(job.gen) && job.action != LICHESS_ACTION_RESIGN && job.action != LICHESS_ACTION_ABORT)
            continue;

        char err[128] = "";
        bool ok;
        switch (job.action) {
        case LICHESS_ACTION_MOVE:     ok = lichess_move(job.game_id, job.uci, err, sizeof(err)); break;
        case LICHESS_ACTION_RESIGN:   ok = lichess_resign(job.game_id, err, sizeof(err)); break;
        case LICHESS_ACTION_ABORT:    ok = lichess_abort(job.game_id, err, sizeof(err)); break;
        case LICHESS_ACTION_DRAW_YES: ok = lichess_draw(job.game_id, true, err, sizeof(err)); break;
        case LICHESS_ACTION_DRAW_NO:  ok = lichess_draw(job.game_id, false, err, sizeof(err)); break;
        case LICHESS_ACTION_TAKEBACK_YES: ok = lichess_takeback(job.game_id, true, err, sizeof(err)); break;
        case LICHESS_ACTION_TAKEBACK_NO:  ok = lichess_takeback(job.game_id, false, err, sizeof(err)); break;
        default:                      ok = lichess_claim_victory(job.game_id, err, sizeof(err)); break;
        }
        if (!ok) {
            pthread_mutex_lock(&s_lock);
            if (job.gen == s_gen) {
                snprintf(s_status.action_err, sizeof(s_status.action_err), "%s", err);
                s_status.failed_action = job.action;
            }
            pthread_mutex_unlock(&s_lock);
        }
    }
    return NULL;
}

/* ---- API ---------------------------------------------------------------- */

static bool begin(stream_t *st)
{
    pthread_mutex_lock(&s_lock);
    unsigned gen = ++s_gen;
    snprintf(s_game_id, sizeof(s_game_id), "%s", st->game_id);
    memset(&s_game, 0, sizeof(s_game));
    memset(&s_status, 0, sizeof(s_status));
    snprintf(s_status.game_id, sizeof(s_status.game_id), "%s", st->game_id);
    s_status.state = st->challenge ? LICHESS_SESSION_CHALLENGING : LICHESS_SESSION_CONNECTING;
    s_status.version = 1;               /* the empty game counts as a change */
    bool need_worker = !s_worker_running;
    s_worker_running = true;
    pthread_mutex_unlock(&s_lock);

    st->gen = gen;
    st->work.claim_win_in_s = -1;
    if (need_worker && !spawn(action_thread, NULL)) {
        pthread_mutex_lock(&s_lock);
        s_worker_running = false;
        pthread_mutex_unlock(&s_lock);
    }
    if (!spawn(stream_thread, st)) {
        free(st);
        set_state(gen, LICHESS_SESSION_FAILED, "cannot start the stream thread");
        return false;
    }
    return true;
}

bool lichess_session_start(const char *game_id)
{
    stream_t *st = calloc(1, sizeof(*st));
    if (!st) return false;
    snprintf(st->game_id, sizeof(st->game_id), "%s", game_id);
    return begin(st);
}

bool lichess_session_challenge_ai(int level, int limit_s, int increment_s, lichess_color_t color)
{
    stream_t *st = calloc(1, sizeof(*st));
    if (!st) return false;
    st->challenge = true;
    st->level = level;
    st->limit_s = limit_s;
    st->increment_s = increment_s;
    st->color = color;
    return begin(st);
}

void lichess_session_stop(void)
{
    pthread_mutex_lock(&s_lock);
    s_gen++;
    s_game_id[0] = '\0';
    memset(&s_status, 0, sizeof(s_status));
    s_status.state = LICHESS_SESSION_IDLE;
    pthread_mutex_unlock(&s_lock);
}

bool lichess_session_send(lichess_action_t action, const char *uci)
{
    pthread_mutex_lock(&s_lock);
    bool ok = s_game_id[0] && s_count < QUEUE_LEN && s_worker_running;
    if (ok) {
        job_t *j = &s_queue[(s_head + s_count) % QUEUE_LEN];
        j->action = action;
        snprintf(j->uci, sizeof(j->uci), "%s", uci ? uci : "");
        j->gen = s_gen;
        snprintf(j->game_id, sizeof(j->game_id), "%s", s_game_id);
        s_count++;
        pthread_cond_signal(&s_wake);
    }
    pthread_mutex_unlock(&s_lock);
    return ok;
}

bool lichess_session_poll(lichess_game_t *g, unsigned *seen_version, lichess_session_status_t *status)
{
    pthread_mutex_lock(&s_lock);
    *status = s_status;
    s_status.action_err[0] = '\0';      /* reported once */
    bool changed = s_status.version != *seen_version;
    if (changed) {
        *g = s_game;
        *seen_version = s_status.version;
    }
    pthread_mutex_unlock(&s_lock);
    return changed;
}
