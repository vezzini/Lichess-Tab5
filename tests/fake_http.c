#include "fake_http.h"
#include "hal/http_client.h"
#include "net/line_buffer.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int status; char key[64]; bool used; char body[8192]; } reply_t;

/* The session tests call in from two threads at once. */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static reply_t s_replies[FAKE_HTTP_MAX];
static int s_queued;
static fake_http_request_t s_requests[FAKE_HTTP_MAX];
static int s_count;

void fake_http_reset(void)
{
    pthread_mutex_lock(&s_lock);
    s_queued = s_count = 0;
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
    }
    pthread_mutex_unlock(&s_lock);
}

void fake_http_reply(int status, const char *body) { fake_http_reply_for(NULL, status, body); }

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

int hal_http_request(const char *method, const char *url, const char *bearer_token,
                     const char *content_type, const char *body,
                     char *out, size_t out_len, int timeout_ms)
{
    (void)timeout_ms;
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
        break;
    }
    pthread_mutex_unlock(&s_lock);
    return status;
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
    int status = out && line ? hal_http_request(method, url, bearer_token, content_type, body, out, 8192, 0) : -1;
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
