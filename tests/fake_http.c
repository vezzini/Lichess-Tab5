#include "fake_http.h"
#include "hal/http_client.h"
#include "net/line_buffer.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { int status; char key[64]; bool used; int live; char body[8192]; } reply_t;   /* live: channel + 1 */

/* The session tests call in from two threads at once. */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static reply_t s_replies[FAKE_HTTP_MAX];
static int s_queued;
static fake_http_request_t s_requests[FAKE_HTTP_MAX];
static int s_count;

/* Live streams (one per URL part): lines pushed while open, and how they end. */
#define LIVE_LINES 32
#define LIVE_MAX   4
typedef struct {
    char key[64];
    char lines[LIVE_LINES][4096];
    int head, count;
    bool closed;
    int status;
} live_t;
static live_t s_live[LIVE_MAX];
static int s_last_live = -1;           /* for the calls without a URL part */
static int s_reading;                  /* live streams a client is reading now */

void fake_http_reset(void)
{
    pthread_mutex_lock(&s_lock);
    s_queued = s_count = 0;
    memset(s_live, 0, sizeof(s_live));
    s_last_live = -1;
    pthread_mutex_unlock(&s_lock);
}

void fake_http_reply_for(const char *url_part, int status, const char *body)
{
    pthread_mutex_lock(&s_lock);
    if (s_queued < FAKE_HTTP_MAX) {
        reply_t *r = &s_replies[s_queued++];
        r->status = status;
        r->used = false;
        snprintf(r->key, sizeof(r->key), "%s", url_part ? url_part : "");
        snprintf(r->body, sizeof(r->body), "%s", body ? body : "");
        r->live = 0;
    }
    pthread_mutex_unlock(&s_lock);
}

static live_t *channel(const char *url_part)
{
    if (!url_part) return s_last_live >= 0 ? &s_live[s_last_live] : NULL;
    for (int i = 0; i < LIVE_MAX; i++)
        if (strcmp(s_live[i].key, url_part) == 0) return &s_live[i];
    return NULL;
}

void fake_http_live_open(const char *url_part)
{
    pthread_mutex_lock(&s_lock);
    int c = -1;
    for (int i = 0; i < LIVE_MAX && c < 0; i++)
        if (strcmp(s_live[i].key, url_part) == 0) c = i;          /* reopened: same channel */
    for (int i = 0; i < LIVE_MAX && c < 0; i++)
        if (!s_live[i].key[0]) c = i;
    if (c >= 0) {
        live_t *l = &s_live[c];
        snprintf(l->key, sizeof(l->key), "%s", url_part);
        l->head = l->count = 0;
        l->closed = false;
        s_last_live = c;
    }
    pthread_mutex_unlock(&s_lock);
    if (c < 0) return;
    fake_http_reply_for(url_part, 200, "");
    pthread_mutex_lock(&s_lock);
    s_replies[s_queued - 1].live = c + 1;
    pthread_mutex_unlock(&s_lock);
}

void fake_http_live_push_to(const char *url_part, const char *line)
{
    pthread_mutex_lock(&s_lock);
    live_t *l = channel(url_part);
    if (l && l->count < LIVE_LINES) {
        snprintf(l->lines[(l->head + l->count) % LIVE_LINES], sizeof(l->lines[0]), "%s", line);
        l->count++;
    }
    pthread_mutex_unlock(&s_lock);
}

void fake_http_live_close_to(const char *url_part, int status)
{
    pthread_mutex_lock(&s_lock);
    live_t *l = channel(url_part);
    if (l) {
        l->closed = true;
        l->status = status;
    }
    pthread_mutex_unlock(&s_lock);
}

void fake_http_reply(int status, const char *body) { fake_http_reply_for(NULL, status, body); }

void fake_http_live_push(const char *line) { fake_http_live_push_to(NULL, line); }
void fake_http_live_close(int status) { fake_http_live_close_to(NULL, status); }

int fake_http_count(void)
{
    pthread_mutex_lock(&s_lock);
    int n = s_count;
    pthread_mutex_unlock(&s_lock);
    return n;
}

const fake_http_request_t *fake_http_request(int i)
{
    pthread_mutex_lock(&s_lock);
    const fake_http_request_t *r = i >= 0 && i < s_count ? &s_requests[i] : NULL;
    pthread_mutex_unlock(&s_lock);
    return r;
}

const fake_http_request_t *fake_http_find(const char *url_part)
{
    const fake_http_request_t *found = NULL;
    pthread_mutex_lock(&s_lock);
    for (int i = 0; i < s_count && !found; i++)
        if (strstr(s_requests[i].url, url_part)) found = &s_requests[i];
    pthread_mutex_unlock(&s_lock);
    return found;
}

static int take(const char *method, const char *url, const char *bearer_token, const char *content_type,
                const char *body, char *out, size_t out_len, int *live)
{
    pthread_mutex_lock(&s_lock);
    if (s_count < FAKE_HTTP_MAX) {
        fake_http_request_t *r = &s_requests[s_count++];
        snprintf(r->method, sizeof(r->method), "%s", method);
        snprintf(r->url, sizeof(r->url), "%s", url);
        snprintf(r->bearer, sizeof(r->bearer), "%s", bearer_token ? bearer_token : "");
        snprintf(r->content_type, sizeof(r->content_type), "%s", content_type ? content_type : "");
        snprintf(r->body, sizeof(r->body), "%s", body ? body : "");
    }
    if (out && out_len) out[0] = '\0';
    int status = -1;                                    /* nothing queued: no connection */
    for (int i = 0; i < s_queued; i++) {
        reply_t *rep = &s_replies[i];
        if (rep->used || (rep->key[0] && !strstr(url, rep->key))) continue;
        rep->used = true;
        if (out && out_len) snprintf(out, out_len, "%s", rep->body);
        status = rep->status;
        if (live) *live = rep->live;
        break;
    }
    pthread_mutex_unlock(&s_lock);
    return status;
}

int hal_http_request(const char *method, const char *url, const char *bearer_token,
                     const char *content_type, const char *body,
                     char *out, size_t out_len, int timeout_ms)
{
    (void)timeout_ms;
    return take(method, url, bearer_token, content_type, body, out, out_len, NULL);
}

/* Deliver pushed lines until the test closes the stream or the client stops. */
static int live_stream(live_t *l, hal_http_line_cb cb, void *user)
{
    char *line = malloc(4096);
    int status = 200;
    pthread_mutex_lock(&s_lock);
    s_reading++;
    pthread_mutex_unlock(&s_lock);
    for (;;) {
        bool have = false, closed;
        pthread_mutex_lock(&s_lock);
        if (l->count > 0) {
            snprintf(line, 4096, "%s", l->lines[l->head]);
            l->head = (l->head + 1) % LIVE_LINES;
            l->count--;
            have = true;
        }
        closed = l->closed;
        status = l->status;
        pthread_mutex_unlock(&s_lock);
        if (have) {
            if (!cb(line, strlen(line), user)) { status = 200; break; }
            continue;
        }
        if (closed) break;
        if (!cb(NULL, 0, user)) { status = 200; break; }
        struct timespec ts = { 0, 5 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    free(line);
    pthread_mutex_lock(&s_lock);
    s_reading--;
    pthread_mutex_unlock(&s_lock);
    return status;
}

bool fake_http_live_wait_ended(int timeout_ms)
{
    for (int waited = 0;; waited += 5) {
        pthread_mutex_lock(&s_lock);
        int n = s_reading;
        pthread_mutex_unlock(&s_lock);
        if (n == 0) return true;
        if (waited >= timeout_ms) return false;
        struct timespec ts = { 0, 5 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
}

typedef struct { hal_http_line_cb cb; void *user; } fwd_t;
static bool forward(const char *line, size_t len, bool truncated, void *user)
{
    (void)truncated;
    fwd_t *f = user;
    return f->cb(line, len, f->user);
}

int hal_http_stream_lines(const char *method, const char *url, const char *bearer_token,
                          const char *content_type, const char *body, int idle_timeout_ms,
                          hal_http_line_cb cb, void *user)
{
    (void)idle_timeout_ms;
    char *out = malloc(8192), *line = malloc(8192);
    int live = 0;
    int status = out && line ? take(method, url, bearer_token, content_type, body, out, 8192, &live) : -1;
    if (live) {
        free(out);
        free(line);
        return live_stream(&s_live[live - 1], cb, user);
    }
    if (status >= 0) {
        line_buffer_t lb;
        line_buffer_init(&lb, line, 8192);
        fwd_t f = { cb, user };
        if (line_buffer_push(&lb, out, strlen(out), forward, &f)) line_buffer_finish(&lb, forward, &f);
    }
    free(out);
    free(line);
    return status;
}
