// Simulator implementation of hal/http_client.h on libcurl.
#include "hal/http_client.h"
#include <curl/curl.h>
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
    char line[512];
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

int hal_http_stream_lines(const char *url, const char *bearer_token,
                          hal_http_line_cb cb, void *user)
{
    /* Not needed until M3/M4 (lichess event and game streams). */
    (void)url; (void)bearer_token; (void)cb; (void)user;
    return -1;
}
