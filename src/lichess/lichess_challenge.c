#include "lichess/lichess_challenge.h"
#include "hal/http_client.h"
#include "cJSON.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#define THREAD_STACK (16 * 1024)        /* TLS handshakes need a big stack (mbedTLS) */
#else
#define THREAD_STACK (256 * 1024)       /* OpenSSL under libcurl needs more */
#endif
#define IDLE_MS 60000                   /* the kept-alive stream sends empty lines */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned s_gen;
static lichess_challenge_status_t s_st;
static unsigned s_kept_gen;              /* stopped without withdrawing */
static unsigned s_answer_gen;
static char s_answer_err[128];

typedef struct {
    unsigned gen;
    char url[128];
    char body[128];
    char id[LICHESS_GAME_ID_MAX];
    char done[16];
    char error[128];
} challenge_t;

bool lichess_challenge_clock_ok(int limit_s, int increment_s)
{
    return limit_s >= 0 && limit_s <= 10800 && increment_s >= 0 && increment_s <= 60 &&
           limit_s + 40 * increment_s >= 180;
}

bool lichess_username_ok(const char *name)
{
    size_t n = strlen(name);
    if (n < 2 || n > 30) return false;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)name[i]) && name[i] != '_' && name[i] != '-') return false;
    return true;
}

static bool current(unsigned gen)
{
    pthread_mutex_lock(&s_lock);
    bool cur = gen == s_gen;
    pthread_mutex_unlock(&s_lock);
    return cur;
}

static void set_state(const challenge_t *c, lichess_challenge_state_t st, const char *err)
{
    pthread_mutex_lock(&s_lock);
    if (c->gen == s_gen) {
        s_st.state = st;
        snprintf(s_st.id, sizeof(s_st.id), "%s", c->id);
        snprintf(s_st.err, sizeof(s_st.err), "%s", err ? err : "");
    }
    pthread_mutex_unlock(&s_lock);
}

/* The challenge ({"id": ...}, possibly inside "challenge"), {"done": ...}, or an error. */
static bool on_line(const char *line, size_t len, void *user)
{
    (void)len;
    challenge_t *c = user;
    if (!current(c->gen)) return false;                  /* withdrawn: close the connection */
    if (!line || line[0] != '{') return true;            /* keep-alive */
    cJSON *root = cJSON_Parse(line);
    const cJSON *ch = cJSON_GetObjectItemCaseSensitive(root, "challenge");
    if (!cJSON_IsObject(ch)) ch = root;
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ch, "id"));
    const char *done = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "done"));
    if (done) snprintf(c->done, sizeof(c->done), "%s", done);
    else if (id && !c->id[0]) {
        snprintf(c->id, sizeof(c->id), "%s", id);
        set_state(c, LICHESS_CHALLENGE_WAITING, NULL);
    } else lichess_error_text(line, c->error, sizeof(c->error));
    cJSON_Delete(root);
    return true;
}

static void *challenge_thread(void *arg)
{
    challenge_t *c = arg;
    int status = hal_http_stream_lines("POST", c->url, lichess_token(), "application/x-www-form-urlencoded",
                                       c->body, IDLE_MS, on_line, c);
    char err[128];
    if (!current(c->gen)) {
        /* Withdrawn: closing the stream ends the keep-alive; cancel to be sure. */
        pthread_mutex_lock(&s_lock);
        bool keep = c->gen == s_kept_gen;
        pthread_mutex_unlock(&s_lock);
        if (!keep && c->id[0] && !c->done[0]) lichess_challenge_cancel(c->id, err, sizeof(err));
    } else if (strcmp(c->done, "accepted") == 0) {
        set_state(c, LICHESS_CHALLENGE_ACCEPTED, NULL);
    } else if (strcmp(c->done, "declined") == 0) {
        set_state(c, LICHESS_CHALLENGE_DECLINED, NULL);
    } else if (c->done[0] || (status >= 200 && status < 300 && c->id[0])) {
        set_state(c, LICHESS_CHALLENGE_CANCELED, NULL);
    } else if (status >= 400) {
        if (c->error[0]) snprintf(err, sizeof(err), "%s", c->error);
        else if (status == 404) snprintf(err, sizeof(err), "lichess: no such player");
        else if (status == 429) snprintf(err, sizeof(err), "lichess: too many requests, wait a minute");
        else snprintf(err, sizeof(err), "lichess: challenge refused (HTTP %d)", status);
        set_state(c, LICHESS_CHALLENGE_FAILED, err);
    } else {
        /* The connection dropped: the challenge went with it. */
        if (c->id[0]) lichess_challenge_cancel(c->id, err, sizeof(err));
        set_state(c, LICHESS_CHALLENGE_FAILED, "The connection to lichess dropped: challenge withdrawn.");
    }
    free(c);
    return NULL;
}

static bool spawn(void *(*fn)(void *), void *arg)
{
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, fn, arg) == 0;
    pthread_attr_destroy(&attr);
    return ok;
}

bool lichess_challenge_start(const char *username, int limit_s, int increment_s, bool rated,
                             lichess_color_t color)
{
    if (!lichess_username_ok(username)) return false;
    challenge_t *c = calloc(1, sizeof(*c));
    if (!c) return false;
    static const char *const colors[] = { "random", "white", "black" };
    snprintf(c->url, sizeof(c->url), LICHESS_URL "/api/challenge/%s", username);
    snprintf(c->body, sizeof(c->body), "rated=%s&clock.limit=%d&clock.increment=%d&color=%s&keepAliveStream=true",
             rated ? "true" : "false", limit_s, increment_s, colors[color]);
    pthread_mutex_lock(&s_lock);
    c->gen = ++s_gen;
    memset(&s_st, 0, sizeof(s_st));
    s_st.state = LICHESS_CHALLENGE_SENDING;
    pthread_mutex_unlock(&s_lock);
    if (!spawn(challenge_thread, c)) {
        set_state(c, LICHESS_CHALLENGE_FAILED, "cannot start the challenge thread");
        free(c);
        return false;
    }
    return true;
}

void lichess_challenge_stop(bool withdraw)
{
    pthread_mutex_lock(&s_lock);
    if (!withdraw) s_kept_gen = s_gen;
    s_gen++;
    memset(&s_st, 0, sizeof(s_st));
    pthread_mutex_unlock(&s_lock);
}

void lichess_challenge_status(lichess_challenge_status_t *st)
{
    pthread_mutex_lock(&s_lock);
    *st = s_st;
    pthread_mutex_unlock(&s_lock);
}

/* ---- answers ------------------------------------------------------------ */

typedef struct {
    unsigned gen;
    char id[LICHESS_GAME_ID_MAX];
    bool accept;
    char reason[16];
} answer_t;

static void *answer_thread(void *arg)
{
    answer_t *a = arg;
    char err[128] = "";
    bool ok = a->accept ? lichess_challenge_accept(a->id, err, sizeof(err))
                        : lichess_challenge_decline(a->id, a->reason, err, sizeof(err));
    pthread_mutex_lock(&s_lock);
    if (!ok && a->gen == s_answer_gen) snprintf(s_answer_err, sizeof(s_answer_err), "%s", err);
    pthread_mutex_unlock(&s_lock);
    free(a);
    return NULL;
}

bool lichess_challenge_answer(const char *challenge_id, bool accept, const char *reason)
{
    answer_t *a = calloc(1, sizeof(*a));
    if (!a) return false;
    snprintf(a->id, sizeof(a->id), "%s", challenge_id);
    snprintf(a->reason, sizeof(a->reason), "%s", reason ? reason : "generic");
    a->accept = accept;
    pthread_mutex_lock(&s_lock);
    a->gen = ++s_answer_gen;
    s_answer_err[0] = '\0';
    pthread_mutex_unlock(&s_lock);
    if (!spawn(answer_thread, a)) {
        free(a);
        return false;
    }
    return true;
}

void lichess_challenge_answer_error(char *err, size_t err_len)
{
    pthread_mutex_lock(&s_lock);
    snprintf(err, err_len, "%s", s_answer_err);
    s_answer_err[0] = '\0';
    pthread_mutex_unlock(&s_lock);
}
