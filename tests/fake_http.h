// A scripted hal/http_client.h for tests: replies are queued in advance and
// each request is recorded, so a client can be tested without the network.
#pragma once
#include <stdbool.h>

#define FAKE_HTTP_MAX 16

typedef struct {
    char method[8];
    char url[512];
    char bearer[640];          /* "" if none */
    char content_type[64];
    char body[512];
} fake_http_request_t;

/** Queue a reply: HTTP `status` (negative: transport error) and its body.
 *  Plain requests and streams take replies from the same queue; a stream
 *  delivers the body line by line, then returns `status` (as if the server
 *  ended it). */
void fake_http_reply(int status, const char *body);

/** Like fake_http_reply, but only for a request whose URL contains
 *  `url_part` (so replies for two threads cannot be taken by the wrong one). */
void fake_http_reply_for(const char *url_part, int status, const char *body);

/** The next stream whose URL contains `url_part` stays open: it delivers the
 *  lines given to fake_http_live_push_to(url_part, ...) as they come, until
 *  fake_http_live_close_to (then it returns `status`). Up to 4 at once, one
 *  per URL part; opening the same part again reuses its channel. The calls
 *  without a URL part act on the stream opened last. */
void fake_http_live_open(const char *url_part);
void fake_http_live_push_to(const char *url_part, const char *line);
void fake_http_live_close_to(const char *url_part, int status);
void fake_http_live_push(const char *line);
void fake_http_live_close(int status);
/** Waits until no client reads a live stream any more (a closed stream is
 *  read to its end by the client's thread a moment later): false on timeout.
 *  Call it before fake_http_reset() when a stream was just closed, or the
 *  client's thread may go on reading the cleared channel that the next test
 *  opens again. */
bool fake_http_live_wait_ended(int timeout_ms);

/** Forget queued replies and recorded requests. */
void fake_http_reset(void);

/** Requests made since the last reset, oldest first. */
int fake_http_count(void);
const fake_http_request_t *fake_http_request(int i);

/** The first request whose URL contains `url_part`, or NULL. */
const fake_http_request_t *fake_http_find(const char *url_part);
