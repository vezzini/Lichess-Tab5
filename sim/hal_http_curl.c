// Simulator implementation of hal/http_client.h on libcurl.
#include "hal/http_client.h"
#include "net/line_buffer.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char *buf;
    size_t cap, len;
} sink_t;

/* Keep what fits (NUL-terminated); accept the rest so curl doesn't abort. */
static size_t write_cb(char *data, size_t size, size_t n, void *user)
{
    sink_t *s = user;
    size_t bytes = size * n;
    if (s->cap > 0) {
        size_t room = s->cap - 1 - s->len;
        size_t take = bytes < room ? bytes : room;
        memcpy(s->buf + s->len, data, take);
        s->len += take;
        s->buf[s->len] = '\0';
    }
    return bytes;
}

static struct curl_slist *make_headers(const char *bearer_token, const char *content_type)
{
    struct curl_slist *h = NULL;
    char line[700];               /* "Authorization: Bearer " + a long token */
    if (bearer_token) {
        snprintf(line, sizeof(line), "Authorization: Bearer %s", bearer_token);
        h = curl_slist_append(h, line);
    }
    if (content_type) {
        snprintf(line, sizeof(line), "Content-Type: %s", content_type);
        h = curl_slist_append(h, line);
    }
    return h;
}

int hal_http_request(const char *method, const char *url, const char *bearer_token,
                     const char *content_type, const char *body,
                     char *out, size_t out_len, int timeout_ms)
{
    if (out && out_len) out[0] = '\0';
    CURL *c = curl_easy_init();
    if (!c) return -1;

    sink_t sink = { out, out ? out_len : 0, 0 };
    struct curl_slist *headers = make_headers(bearer_token, content_type);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Lichess-Tab5-sim");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
    if (body) curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);

    CURLcode rc = curl_easy_perform(c);
    long status = -1;
    if (rc == CURLE_OK) {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    } else {
        fprintf(stderr, "http: %s %s: %s\n", method, url, curl_easy_strerror(rc));
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
    return (int)status;
}

/* ---- streams ----------------------------------------------------------- */

#define STREAM_LINE_MAX (16 * 1024)
#define STREAM_TICK_MS  250

typedef struct {
    line_buffer_t lb;
    hal_http_line_cb cb;
    void *user;
    bool got_data;
    bool stopped;
} stream_t;

static bool on_line(const char *line, size_t len, bool truncated, void *user)
{
    stream_t *st = user;
    if (truncated) fprintf(stderr, "http: stream line longer than %d bytes, cut\n", STREAM_LINE_MAX - 1);
    return st->cb(line, len, st->user);
}

static size_t stream_write(char *data, size_t size, size_t n, void *user)
{
    stream_t *st = user;
    st->got_data = true;
    if (!line_buffer_push(&st->lb, data, size * n, on_line, st)) {
        st->stopped = true;
        return 0;                               /* makes curl abort the transfer */
    }
    return size * n;
}

int hal_http_stream_lines(const char *method, const char *url, const char *bearer_token,
                          const char *content_type, const char *body, int idle_timeout_ms,
                          hal_http_line_cb cb, void *user)
{
    CURL *c = curl_easy_init();
    CURLM *m = curl_multi_init();
    char *line = malloc(STREAM_LINE_MAX);
    if (!c || !m || !line) {
        if (c) curl_easy_cleanup(c);
        if (m) curl_multi_cleanup(m);
        free(line);
        return -1;
    }
    stream_t st = { .cb = cb, .user = user };
    line_buffer_init(&st.lb, line, STREAM_LINE_MAX);
    struct curl_slist *headers = make_headers(bearer_token, content_type);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Lichess-Tab5-sim");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, stream_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &st);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
    if (body) curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
    curl_multi_add_handle(m, c);

    int status = -1, running = 1, idle_ms = 0;
    bool idle = false;
    while (running) {
        st.got_data = false;
        curl_multi_perform(m, &running);
        if (!running || st.stopped) break;
        curl_multi_poll(m, NULL, 0, STREAM_TICK_MS, NULL);
        curl_multi_perform(m, &running);
        if (!running || st.stopped) break;
        if (st.got_data) {
            idle_ms = 0;
        } else {
            idle_ms += STREAM_TICK_MS;
            if (!cb(NULL, 0, user)) { st.stopped = true; break; }
            if (idle_ms >= idle_timeout_ms) { idle = true; break; }
        }
    }

    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    CURLcode rc = CURLE_OK;
    int left;
    for (CURLMsg *msg; (msg = curl_multi_info_read(m, &left)) != NULL; )
        if (msg->msg == CURLMSG_DONE) rc = msg->data.result;
    if (idle) {
        fprintf(stderr, "http: %s: nothing for %d ms, closing\n", url, idle_ms);
        status = HAL_HTTP_IDLE_TIMEOUT;
    } else if (st.stopped || rc == CURLE_OK) {
        if (!st.stopped) line_buffer_finish(&st.lb, on_line, &st);
        status = code > 0 ? (int)code : -1;
    } else {
        fprintf(stderr, "http: %s %s (stream): %s\n", method, url, curl_easy_strerror(rc));
    }
    curl_multi_remove_handle(m, c);
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
    curl_multi_cleanup(m);
    free(line);
    return status;
}
