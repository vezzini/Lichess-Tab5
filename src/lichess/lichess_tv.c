#include "lichess/lichess_tv.h"
#include "hal/http_client.h"
#include "cJSON.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#define THREAD_STACK (16 * 1024)        /* TLS handshakes need a big stack (mbedTLS) */
#else
#define THREAD_STACK (256 * 1024)       /* OpenSSL under libcurl needs more */
#endif
#define IDLE_MS 30000                   /* a featured game moves at least every few seconds;
                                           between games lichess can pause a little */

/* ---- parsing ------------------------------------------------------------ */

static const char *str(const cJSON *obj, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
}

static int num(const cJSON *obj, const char *key, int dflt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) ? (int)v->valuedouble : dflt;
}

static void copy(char *dst, size_t len, const char *src) { snprintf(dst, len, "%s", src ? src : ""); }

static void parse_player(const cJSON *p, lichess_tv_player_t *out)
{
    const cJSON *user = cJSON_GetObjectItemCaseSensitive(p, "user");
    copy(out->name, sizeof(out->name), str(user, "name"));
    copy(out->title, sizeof(out->title), str(user, "title"));
    if (!out->name[0]) {                         /* lichess's AI has no user */
        int ai = num(p, "ai", 0);
        if (ai > 0) snprintf(out->name, sizeof(out->name), "lichess AI level %d", ai);
        else copy(out->name, sizeof(out->name), "Anonymous");
    }
    out->rating = num(p, "rating", 0);
    out->seconds = num(p, "seconds", -1);
}

lichess_tv_kind_t lichess_tv_parse(const char *line, lichess_tv_t *tv)
{
    while (*line == ' ' || *line == '\r' || *line == '\t') line++;
    if (!*line) return LICHESS_TV_NONE;
    cJSON *root = cJSON_Parse(line);
    const char *t = str(root, "t");
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(root, "d");
    const char *fen = str(d, "fen");
    lichess_tv_kind_t kind = LICHESS_TV_NONE;
    if (!t || !cJSON_IsObject(d) || !fen || !fen[0] || strlen(fen) >= sizeof(tv->fen)) {
    } else if (strcmp(t, "featured") == 0 && str(d, "id")) {
        lichess_tv_t n;
        memset(&n, 0, sizeof(n));
        copy(n.id, sizeof(n.id), str(d, "id"));
        const char *o = str(d, "orientation");
        n.orientation = o && strcmp(o, "black") == 0 ? 'b' : 'w';
        n.player[0].seconds = n.player[1].seconds = -1;
        const cJSON *p;
        cJSON_ArrayForEach(p, cJSON_GetObjectItemCaseSensitive(d, "players")) {
            const char *c = str(p, "color");
            if (c) parse_player(p, &n.player[strcmp(c, "black") == 0]);
        }
        copy(n.fen, sizeof(n.fen), fen);
        copy(n.last_move, sizeof(n.last_move), str(d, "lm"));
        *tv = n;
        kind = LICHESS_TV_FEATURED;
    } else if (strcmp(t, "fen") == 0) {
        copy(tv->fen, sizeof(tv->fen), fen);
        copy(tv->last_move, sizeof(tv->last_move), str(d, "lm"));
        int wc = num(d, "wc", -1), bc = num(d, "bc", -1);
        if (wc >= 0) tv->player[0].seconds = wc;
        if (bc >= 0) tv->player[1].seconds = bc;
        kind = LICHESS_TV_MOVE;
    }
    cJSON_Delete(root);
    return kind;
}

/* ---- the background feed ------------------------------------------------ */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned s_gen;                  /* bumped by start and stop */
static lichess_tv_state_t s_state;
static char s_err[96];
static lichess_tv_t s_tv;
static unsigned s_version;              /* bumped by every line that changed s_tv */

typedef struct { unsigned gen; lichess_tv_t tv; } feed_t;

static bool current(unsigned gen)
{
    pthread_mutex_lock(&s_lock);
    bool cur = gen == s_gen;
    pthread_mutex_unlock(&s_lock);
    return cur;
}

static bool on_line(const char *line, size_t len, void *user)
{
    (void)len;
    feed_t *f = user;
    if (!current(f->gen)) return false;
    if (!line) return true;
    /* A move before the first featured line belongs to no game we know. */
    lichess_tv_kind_t kind = lichess_tv_parse(line, &f->tv);
    pthread_mutex_lock(&s_lock);
    if (f->gen == s_gen) {
        s_state = LICHESS_TV_LIVE;
        s_err[0] = '\0';
        if (kind != LICHESS_TV_NONE && f->tv.id[0]) {
            s_tv = f->tv;
            s_version++;
        }
    }
    pthread_mutex_unlock(&s_lock);
    return true;
}

static void *feed_thread(void *arg)
{
    feed_t *f = arg;
    int backoff_ms = 2000;
    while (current(f->gen)) {
        memset(&f->tv, 0, sizeof(f->tv));      /* lichess starts each connection with a featured line */
        int status = hal_http_stream_lines("GET", LICHESS_URL "/api/tv/feed", NULL, NULL, NULL,
                                           IDLE_MS, on_line, f);
        if (!current(f->gen)) break;
        char why[96];
        int wait_ms = backoff_ms;
        if (status == 429) {
            snprintf(why, sizeof(why), "lichess: too many requests, waiting a minute");
            wait_ms = 60000;
        } else if (status == HAL_HTTP_IDLE_TIMEOUT) {
            snprintf(why, sizeof(why), "lichess TV went quiet");
        } else if (status < 0) {
            snprintf(why, sizeof(why), "connection to lichess lost");
        } else {
            snprintf(why, sizeof(why), "lichess TV closed (HTTP %d)", status);
        }
        pthread_mutex_lock(&s_lock);
        if (f->gen == s_gen) {
            s_state = LICHESS_TV_RECONNECTING;
            snprintf(s_err, sizeof(s_err), "%s", why);
        }
        pthread_mutex_unlock(&s_lock);
        backoff_ms = status == 200 ? 2000 : (backoff_ms * 2 > 60000 ? 60000 : backoff_ms * 2);
        for (int t = 0; t < wait_ms && current(f->gen); t += 250) usleep(250 * 1000);
    }
    free(f);
    return NULL;
}

bool lichess_tv_start(void)
{
    feed_t *f = calloc(1, sizeof(*f));
    if (!f) return false;
    pthread_mutex_lock(&s_lock);
    f->gen = ++s_gen;
    s_state = LICHESS_TV_CONNECTING;
    s_err[0] = '\0';
    memset(&s_tv, 0, sizeof(s_tv));
    s_version++;
    pthread_mutex_unlock(&s_lock);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, feed_thread, f) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        free(f);
        pthread_mutex_lock(&s_lock);
        s_gen++;
        s_state = LICHESS_TV_OFF;
        pthread_mutex_unlock(&s_lock);
    }
    return ok;
}

void lichess_tv_stop(void)
{
    pthread_mutex_lock(&s_lock);
    s_gen++;
    s_state = LICHESS_TV_OFF;
    s_err[0] = '\0';
    pthread_mutex_unlock(&s_lock);
}

bool lichess_tv_poll(lichess_tv_t *tv, unsigned *seen)
{
    pthread_mutex_lock(&s_lock);
    bool changed = *seen != s_version;
    if (changed) {
        *tv = s_tv;
        *seen = s_version;
    }
    pthread_mutex_unlock(&s_lock);
    return changed;
}

lichess_tv_state_t lichess_tv_state(char *err, size_t err_len)
{
    pthread_mutex_lock(&s_lock);
    lichess_tv_state_t st = s_state;
    if (err && err_len) snprintf(err, err_len, "%s", s_err);
    pthread_mutex_unlock(&s_lock);
    return st;
}
