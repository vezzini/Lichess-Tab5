#include "lichess/lichess_events.h"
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
#define IDLE_MS   25000                 /* lichess sends a keep-alive every 7 s */
#define QUEUE_LEN 32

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

static char color_of(const char *c)
{
    return !c ? 0 : strcmp(c, "white") == 0 ? 'w' : strcmp(c, "black") == 0 ? 'b' : 0;
}

/* gameStart / gameFinish: {"type":..., "game": {...}} */
static void parse_game(const cJSON *game, lichess_event_t *ev)
{
    copy(ev->id, sizeof(ev->id), str(game, "gameId"));
    if (!ev->id[0]) copy(ev->id, sizeof(ev->id), str(game, "id"));
    ev->color = color_of(str(game, "color"));
    ev->rated = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(game, "rated"));
    copy(ev->speed, sizeof(ev->speed), str(game, "speed"));
    copy(ev->source, sizeof(ev->source), str(game, "source"));
    ev->my_turn = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(game, "isMyTurn"));
    ev->seconds_left = num(game, "secondsLeft", -1);
    copy(ev->winner, sizeof(ev->winner), str(game, "winner"));
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(game, "variant");
    copy(ev->variant, sizeof(ev->variant), cJSON_IsObject(v) ? str(v, "key") : cJSON_GetStringValue(v));
    const cJSON *opp = cJSON_GetObjectItemCaseSensitive(game, "opponent");
    copy(ev->opponent, sizeof(ev->opponent), str(opp, "username"));
    copy(ev->opponent_id, sizeof(ev->opponent_id), str(opp, "id"));
    ev->opponent_rating = num(opp, "rating", 0);
    ev->opponent_ai = num(opp, "ai", 0);
    if (ev->opponent_ai > 0 && !ev->opponent[0])
        snprintf(ev->opponent, sizeof(ev->opponent), "lichess AI level %d", ev->opponent_ai);
}

/* challenge / challengeCanceled / challengeDeclined: {"type":..., "challenge": {...}} */
static void parse_challenge(const cJSON *ch, const char *my_id, lichess_event_t *ev)
{
    copy(ev->id, sizeof(ev->id), str(ch, "id"));
    const cJSON *from = cJSON_GetObjectItemCaseSensitive(ch, "challenger");
    const cJSON *to = cJSON_GetObjectItemCaseSensitive(ch, "destUser");
    const char *dir = str(ch, "direction");
    if (dir) ev->incoming = strcmp(dir, "in") == 0;
    else ev->incoming = !(my_id && my_id[0] && str(from, "id") && strcmp(str(from, "id"), my_id) == 0);
    const cJSON *other = ev->incoming ? from : to;
    copy(ev->opponent, sizeof(ev->opponent), str(other, "name"));
    copy(ev->opponent_id, sizeof(ev->opponent_id), str(other, "id"));
    copy(ev->opponent_title, sizeof(ev->opponent_title), str(other, "title"));
    ev->opponent_rating = num(other, "rating", 0);
    ev->rated = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(ch, "rated"));
    copy(ev->speed, sizeof(ev->speed), str(ch, "speed"));
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(ch, "variant");
    copy(ev->variant, sizeof(ev->variant), cJSON_IsObject(v) ? str(v, "key") : cJSON_GetStringValue(v));

    /* finalColor is the challenger's colour once decided; "color" may be "random". */
    char c = color_of(str(ch, "finalColor"));
    if (!c) c = color_of(str(ch, "color"));
    if (c) ev->color = ev->incoming ? (c == 'w' ? 'b' : 'w') : c;

    const cJSON *tc = cJSON_GetObjectItemCaseSensitive(ch, "timeControl");
    const char *type = str(tc, "type");
    ev->limit_s = ev->increment_s = -1;
    if (type && strcmp(type, "clock") == 0) {
        ev->limit_s = num(tc, "limit", 0);
        ev->increment_s = num(tc, "increment", 0);
    } else if (type && strcmp(type, "correspondence") == 0) {
        ev->days = num(tc, "daysPerTurn", 0);
    }
    copy(ev->decline_reason, sizeof(ev->decline_reason), str(ch, "declineReason"));
}

lichess_event_kind_t lichess_event_parse(const char *line, const char *my_id, lichess_event_t *ev)
{
    memset(ev, 0, sizeof(*ev));
    ev->seconds_left = -1;
    ev->limit_s = ev->increment_s = -1;
    while (*line == ' ' || *line == '\r' || *line == '\t') line++;
    if (!*line) return LICHESS_EVENT_NONE;
    cJSON *root = cJSON_Parse(line);
    const char *type = str(root, "type");
    lichess_event_kind_t kind = LICHESS_EVENT_NONE;
    if (!type) {
    } else if (strcmp(type, "gameStart") == 0 || strcmp(type, "gameFinish") == 0) {
        const cJSON *game = cJSON_GetObjectItemCaseSensitive(root, "game");
        if (cJSON_IsObject(game)) {
            kind = type[4] == 'S' ? LICHESS_EVENT_GAME_START : LICHESS_EVENT_GAME_FINISH;
            parse_game(game, ev);
        }
    } else if (strcmp(type, "challenge") == 0 || strcmp(type, "challengeCanceled") == 0 ||
               strcmp(type, "challengeDeclined") == 0) {
        const cJSON *ch = cJSON_GetObjectItemCaseSensitive(root, "challenge");
        if (cJSON_IsObject(ch)) {
            kind = type[9] == '\0' ? LICHESS_EVENT_CHALLENGE :
                   type[9] == 'C' ? LICHESS_EVENT_CHALLENGE_CANCELED : LICHESS_EVENT_CHALLENGE_DECLINED;
            parse_challenge(ch, my_id, ev);
        }
    }
    cJSON_Delete(root);
    if (kind != LICHESS_EVENT_NONE && !ev->id[0]) kind = LICHESS_EVENT_NONE;
    ev->kind = kind;
    return kind;
}

/* ---- the background stream ---------------------------------------------- */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned s_gen;                  /* bumped by start and stop */
static lichess_events_state_t s_state;
static char s_err[128];
static lichess_event_t s_queue[QUEUE_LEN];
static int s_head, s_count;

typedef struct { unsigned gen; char my_id[LICHESS_USERNAME_MAX]; } stream_t;

static bool current(unsigned gen)
{
    pthread_mutex_lock(&s_lock);
    bool cur = gen == s_gen;
    pthread_mutex_unlock(&s_lock);
    return cur;
}

static void set_state(unsigned gen, lichess_events_state_t st, const char *err)
{
    pthread_mutex_lock(&s_lock);
    if (gen == s_gen) {
        s_state = st;
        snprintf(s_err, sizeof(s_err), "%s", err ? err : "");
    }
    pthread_mutex_unlock(&s_lock);
}

static bool on_line(const char *line, size_t len, void *user)
{
    (void)len;
    stream_t *st = user;
    if (!current(st->gen)) return false;
    if (!line) return true;
    lichess_event_t ev;
    bool any = lichess_event_parse(line, st->my_id, &ev) != LICHESS_EVENT_NONE;
    pthread_mutex_lock(&s_lock);
    if (st->gen == s_gen) {
        s_state = LICHESS_EVENTS_LIVE;           /* any line, even a keep-alive, means it is open */
        s_err[0] = '\0';
        if (any) {
            if (s_count == QUEUE_LEN) {          /* full: drop the oldest */
                s_head = (s_head + 1) % QUEUE_LEN;
                s_count--;
            }
            s_queue[(s_head + s_count) % QUEUE_LEN] = ev;
            s_count++;
        }
    }
    pthread_mutex_unlock(&s_lock);
    return true;
}

static void *stream_thread(void *arg)
{
    stream_t *st = arg;
    int backoff_ms = 2000;
    while (current(st->gen)) {
        int status = hal_http_stream_lines("GET", LICHESS_URL "/api/stream/event", lichess_token(), NULL, NULL,
                                           IDLE_MS, on_line, st);
        if (!current(st->gen)) break;
        char why[128];
        if (status == 401 || status == 403) {
            set_state(st->gen, LICHESS_EVENTS_FAILED, "lichess: the token cannot read events");
            break;
        }
        int wait_ms = backoff_ms;
        if (status == 429) {
            snprintf(why, sizeof(why), "lichess: too many requests, waiting a minute");
            wait_ms = 60000;
        } else if (status == HAL_HTTP_IDLE_TIMEOUT) {
            snprintf(why, sizeof(why), "lichess event stream went quiet");
        } else if (status < 0) {
            snprintf(why, sizeof(why), "connection to lichess lost");
        } else {
            snprintf(why, sizeof(why), "lichess event stream closed (HTTP %d)", status);
        }
        set_state(st->gen, LICHESS_EVENTS_RECONNECTING, why);
        backoff_ms = backoff_ms * 2 > 60000 ? 60000 : backoff_ms * 2;
        if (status == 200) backoff_ms = 2000;    /* it was open: lichess closed it (another device?) */
        for (int t = 0; t < wait_ms && current(st->gen); t += 250) usleep(250 * 1000);
    }
    free(st);
    return NULL;
}

bool lichess_events_start(void)
{
    const lichess_account_t *acc = lichess_account();
    if (!acc) return false;
    stream_t *st = calloc(1, sizeof(*st));
    if (!st) return false;
    snprintf(st->my_id, sizeof(st->my_id), "%s", acc->id);
    pthread_mutex_lock(&s_lock);
    st->gen = ++s_gen;
    s_state = LICHESS_EVENTS_CONNECTING;
    s_err[0] = '\0';
    s_head = s_count = 0;
    pthread_mutex_unlock(&s_lock);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, stream_thread, st) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        free(st);
        set_state(s_gen, LICHESS_EVENTS_FAILED, "cannot start the event thread");
    }
    return ok;
}

void lichess_events_stop(void)
{
    pthread_mutex_lock(&s_lock);
    s_gen++;
    s_state = LICHESS_EVENTS_OFF;
    s_err[0] = '\0';
    s_head = s_count = 0;
    pthread_mutex_unlock(&s_lock);
}

bool lichess_events_poll(lichess_event_t *ev)
{
    pthread_mutex_lock(&s_lock);
    bool have = s_count > 0;
    if (have) {
        *ev = s_queue[s_head];
        s_head = (s_head + 1) % QUEUE_LEN;
        s_count--;
    }
    pthread_mutex_unlock(&s_lock);
    return have;
}

lichess_events_state_t lichess_events_state(char *err, size_t err_len)
{
    pthread_mutex_lock(&s_lock);
    lichess_events_state_t st = s_state;
    if (err && err_len) snprintf(err, err_len, "%s", s_err);
    pthread_mutex_unlock(&s_lock);
    return st;
}
