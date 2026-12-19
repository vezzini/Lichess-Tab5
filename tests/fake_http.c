#include "fake_http.h"
#include "hal/http_client.h"
#include <stdio.h>
#include <string.h>

typedef struct { int status; char body[8192]; } reply_t;

static reply_t s_replies[FAKE_HTTP_MAX];
static int s_queued, s_next;
static fake_http_request_t s_requests[FAKE_HTTP_MAX];
static int s_count;

void fake_http_reset(void) { s_queued = s_next = s_count = 0; }

void fake_http_reply(int status, const char *body)
{
    if (s_queued >= FAKE_HTTP_MAX) return;
    s_replies[s_queued].status = status;
    snprintf(s_replies[s_queued].body, sizeof(s_replies[0].body), "%s", body ? body : "");
    s_queued++;
}

int fake_http_count(void) { return s_count; }
const fake_http_request_t *fake_http_request(int i) { return i >= 0 && i < s_count ? &s_requests[i] : NULL; }

int hal_http_request(const char *method, const char *url, const char *bearer_token,
                     const char *content_type, const char *body,
                     char *out, size_t out_len, int timeout_ms)
{
    (void)timeout_ms;
    if (s_count < FAKE_HTTP_MAX) {
        fake_http_request_t *r = &s_requests[s_count++];
        snprintf(r->method, sizeof(r->method), "%s", method);
        snprintf(r->url, sizeof(r->url), "%s", url);
        snprintf(r->bearer, sizeof(r->bearer), "%s", bearer_token ? bearer_token : "");
        snprintf(r->content_type, sizeof(r->content_type), "%s", content_type ? content_type : "");
        snprintf(r->body, sizeof(r->body), "%s", body ? body : "");
    }
    if (out && out_len) out[0] = '\0';
    if (s_next >= s_queued) return -1;                 /* nothing queued: no connection */
    reply_t *rep = &s_replies[s_next++];
    if (out && out_len) snprintf(out, out_len, "%s", rep->body);
    return rep->status;
}

int hal_http_stream_lines(const char *url, const char *bearer_token, hal_http_line_cb cb, void *user)
{
    (void)url; (void)bearer_token; (void)cb; (void)user;
    return -1;
}
