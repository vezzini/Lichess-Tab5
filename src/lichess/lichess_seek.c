#include "lichess/lichess_seek.h"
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
#define IDLE_MS 60000                   /* the seek stream sends periodic empty lines */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned s_gen;
static lichess_seek_state_t s_state;
static char s_err[128];

typedef struct { unsigned gen; char body[128]; char error[128]; } seek_t;

bool lichess_seek_clock_ok(int limit_s, int increment_s)
{
    return limit_s >= 0 && limit_s <= 10800 && increment_s >= 0 && increment_s <= 180 &&
           limit_s + 40 * increment_s >= 480;
}

static bool current(unsigned gen)
{
    pthread_mutex_lock(&s_lock);
    bool cur = gen == s_gen;
    pthread_mutex_unlock(&s_lock);
    return cur;
}

static void set_state(unsigned gen, lichess_seek_state_t st, const char *err)
{
    pthread_mutex_lock(&s_lock);
    if (gen == s_gen) {
        s_state = st;
        snprintf(s_err, sizeof(s_err), "%s", err ? err : "");
    }
    pthread_mutex_unlock(&s_lock);
}

/* lichess's errors: {"error": "..."} or, for form fields, {"error": {"time": ["..."]}}. */
static void error_text(const char *line, char *out, size_t len)
{
    cJSON *root = cJSON_Parse(line);
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(root, "error");
    if (cJSON_IsString(e)) {
        snprintf(out, len, "lichess: %s", e->valuestring);
    } else if (cJSON_IsObject(e) && e->child) {
        const cJSON *first = cJSON_IsArray(e->child) ? e->child->child : e->child;
        snprintf(out, len, "lichess: %s%s%s", e->child->string ? e->child->string : "",
                 e->child->string ? ": " : "", cJSON_IsString(first) ? first->valuestring : "not accepted");
    }
    cJSON_Delete(root);
}

static bool on_line(const char *line, size_t len, void *user)
{
    (void)len;
    seek_t *sk = user;
    if (!current(sk->gen)) return false;                 /* withdrawn: close the connection */
    if (line && line[0] == '{') error_text(line, sk->error, sizeof(sk->error));
    return true;
}

static void *seek_thread(void *arg)
{
    seek_t *sk = arg;
    int backoff_ms = 2000;
    while (current(sk->gen)) {
        sk->error[0] = '\0';
        int status = hal_http_stream_lines("POST", LICHESS_URL "/api/board/seek", lichess_token(),
                                           "application/x-www-form-urlencoded", sk->body, IDLE_MS, on_line, sk);
        if (!current(sk->gen)) break;
        if (status >= 200 && status < 300) {             /* lichess ended it: a game, or it expired */
            set_state(sk->gen, LICHESS_SEEK_CLOSED, NULL);
            break;
        }
        if (status >= 400) {
            char why[128];
            if (sk->error[0]) snprintf(why, sizeof(why), "%s", sk->error);
            else if (status == 429) snprintf(why, sizeof(why), "lichess: too many requests, wait a minute");
            else snprintf(why, sizeof(why), "lichess: seek refused (HTTP %d)", status);
            set_state(sk->gen, LICHESS_SEEK_FAILED, why);
            break;
        }
        /* The connection dropped (the seek went with it): seek again. */
        for (int t = 0; t < backoff_ms && current(sk->gen); t += 250) usleep(250 * 1000);
        backoff_ms = backoff_ms * 2 > 30000 ? 30000 : backoff_ms * 2;
    }
    free(sk);
    return NULL;
}

bool lichess_seek_start(int limit_s, int increment_s, bool rated, lichess_color_t color)
{
    seek_t *sk = calloc(1, sizeof(*sk));
    if (!sk) return false;
    static const char *const colors[] = { "random", "white", "black" };
    /* time is in minutes; lichess takes fractions (0.5 = 30 s), but these clocks are whole minutes. */
    snprintf(sk->body, sizeof(sk->body), "rated=%s&time=%d&increment=%d&color=%s", rated ? "true" : "false",
             limit_s / 60, increment_s, colors[color]);
    pthread_mutex_lock(&s_lock);
    sk->gen = ++s_gen;
    s_state = LICHESS_SEEK_SEARCHING;
    s_err[0] = '\0';
    pthread_mutex_unlock(&s_lock);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, seek_thread, sk) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        free(sk);
        set_state(s_gen, LICHESS_SEEK_FAILED, "cannot start the seek thread");
    }
    return ok;
}

void lichess_seek_stop(void)
{
    pthread_mutex_lock(&s_lock);
    s_gen++;
    s_state = LICHESS_SEEK_OFF;
    s_err[0] = '\0';
    pthread_mutex_unlock(&s_lock);
}

lichess_seek_state_t lichess_seek_state(char *err, size_t err_len)
{
    pthread_mutex_lock(&s_lock);
    lichess_seek_state_t st = s_state;
    if (err && err_len) snprintf(err, err_len, "%s", s_err);
    pthread_mutex_unlock(&s_lock);
    return st;
}
