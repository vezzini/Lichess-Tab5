#include "lichess/lichess_puzzle.h"
#include "lichess/lichess.h"
#include "hal/http_client.h"
#include "cJSON.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#define THREAD_STACK (16 * 1024)        /* TLS handshakes need a big stack (mbedTLS) */
#else
#define THREAD_STACK (256 * 1024)       /* OpenSSL under libcurl needs more */
#endif
#define REPLY_MAX  16384                /* a puzzle with its game's PGN: a few KB */
#define TIMEOUT_MS 15000

static void copy(char *out, size_t len, const char *s)
{
    snprintf(out, len, "%s", s ? s : "");
}

static const char *str(const cJSON *o, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, key));
}

static int num(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valueint : 0;
}

bool lichess_puzzle_parse(const char *json, lichess_puzzle_t *p)
{
    memset(p, 0, sizeof(*p));
    cJSON *root = cJSON_Parse(json);
    const cJSON *pz = cJSON_GetObjectItemCaseSensitive(root, "puzzle");
    const cJSON *game = cJSON_GetObjectItemCaseSensitive(root, "game");
    bool ok = false;
    if (cJSON_IsObject(pz)) {
        copy(p->id, sizeof(p->id), str(pz, "id"));
        p->rating = num(pz, "rating");
        p->plays = num(pz, "plays");
        copy(p->fen, sizeof(p->fen), str(pz, "fen"));
        copy(p->last_move, sizeof(p->last_move), str(pz, "lastMove"));
        const cJSON *m;
        cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(pz, "solution")) {
            if (!cJSON_IsString(m) || p->solution_len == LICHESS_PUZZLE_MOVES_MAX) break;
            copy(p->solution[p->solution_len++], sizeof(p->solution[0]), m->valuestring);
        }
        const cJSON *t;
        size_t used = 0;
        cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(pz, "themes")) {
            if (!cJSON_IsString(t) || used >= sizeof(p->themes)) continue;
            used += (size_t)snprintf(p->themes + used, sizeof(p->themes) - used, "%s%s",
                                     used ? ", " : "", t->valuestring);
        }
        ok = p->id[0] && p->fen[0] && p->solution_len > 0;
    }
    if (ok && cJSON_IsObject(game)) {
        copy(p->game_id, sizeof(p->game_id), str(game, "id"));
        const cJSON *pl;
        cJSON_ArrayForEach(pl, cJSON_GetObjectItemCaseSensitive(game, "players")) {
            const char *color = str(pl, "color");
            char *out = color && strcmp(color, "black") == 0 ? p->black : p->white;
            const char *title = str(pl, "title");
            snprintf(out, sizeof(p->white), "%s%s%s (%d)", title ? title : "", title ? " " : "",
                     str(pl, "name") ? str(pl, "name") : "?", num(pl, "rating"));
        }
    }
    cJSON_Delete(root);
    return ok;
}

/* ---- fetching ----------------------------------------------------------- */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned s_gen;
static lichess_puzzle_state_t s_state;
static lichess_puzzle_t s_puzzle;
static char s_err[128];

typedef struct { unsigned gen; bool daily; } fetch_t;

static void finish(unsigned gen, lichess_puzzle_state_t st, const lichess_puzzle_t *p, const char *err)
{
    pthread_mutex_lock(&s_lock);
    if (gen == s_gen) {
        s_state = st;
        if (p) s_puzzle = *p;
        snprintf(s_err, sizeof(s_err), "%s", err ? err : "");
    }
    pthread_mutex_unlock(&s_lock);
}

static void *fetch_thread(void *arg)
{
    fetch_t *f = arg;
    char *reply = malloc(REPLY_MAX);
    lichess_puzzle_t *p = malloc(sizeof(*p));
    if (!reply || !p) {
        finish(f->gen, LICHESS_PUZZLE_FAILED, NULL, "out of memory");
    } else {
        const char *url = f->daily ? LICHESS_URL "/api/puzzle/daily" : LICHESS_URL "/api/puzzle/next";
        int status = hal_http_request("GET", url, NULL, NULL, NULL, reply, REPLY_MAX, TIMEOUT_MS);
        char err[128];
        if (status == 200 && lichess_puzzle_parse(reply, p)) {
            finish(f->gen, LICHESS_PUZZLE_READY, p, NULL);
        } else {
            if (status < 0) snprintf(err, sizeof(err), "lichess.org did not answer");
            else if (status == 429) snprintf(err, sizeof(err), "lichess: too many requests, wait a minute");
            else if (status == 200) snprintf(err, sizeof(err), "lichess sent a puzzle the Tab5 cannot read");
            else snprintf(err, sizeof(err), "lichess: no puzzle (HTTP %d)", status);
            finish(f->gen, LICHESS_PUZZLE_FAILED, NULL, err);
        }
    }
    free(reply);
    free(p);
    free(f);
    return NULL;
}

bool lichess_puzzle_fetch(bool daily)
{
    fetch_t *f = calloc(1, sizeof(*f));
    if (!f) return false;
    f->daily = daily;
    pthread_mutex_lock(&s_lock);
    f->gen = ++s_gen;
    s_state = LICHESS_PUZZLE_LOADING;
    s_err[0] = '\0';
    pthread_mutex_unlock(&s_lock);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, fetch_thread, f) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        finish(f->gen, LICHESS_PUZZLE_FAILED, NULL, "cannot start the puzzle thread");
        free(f);
    }
    return ok;
}

lichess_puzzle_state_t lichess_puzzle_take(lichess_puzzle_t *p, char *err, size_t err_len)
{
    pthread_mutex_lock(&s_lock);
    lichess_puzzle_state_t st = s_state;
    if (st == LICHESS_PUZZLE_READY && p) {
        *p = s_puzzle;
        s_state = LICHESS_PUZZLE_IDLE;
    }
    if (err && err_len) snprintf(err, err_len, "%s", s_err);
    if (st == LICHESS_PUZZLE_FAILED) s_state = LICHESS_PUZZLE_IDLE;   /* reported once */
    pthread_mutex_unlock(&s_lock);
    return st;
}
