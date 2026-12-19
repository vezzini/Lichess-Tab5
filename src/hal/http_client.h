// HAL: HTTPS client. firmware -> esp_http_client + mbedTLS; sim -> libcurl.
#pragma once
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/** hal_http_stream_lines: nothing arrived, not even a keep-alive, for too long. */
#define HAL_HTTP_IDLE_TIMEOUT (-2)

/** Called for each line of a streamed response: NUL-terminated, without the
 *  newline; len 0 for an empty line (lichess sends one every few seconds as a
 *  keep-alive). Also called with line == NULL about every 250 ms while nothing
 *  arrives, so the caller can stop. Return false to close the stream. */
typedef bool (*hal_http_line_cb)(const char *line, size_t len, void *user);

/** Blocking request. Returns HTTP status, or a negative value on transport error
 *  (including no answer within `timeout_ms`). `body` may be NULL. Response is
 *  written into `out` (NUL-terminated, truncated). */
int hal_http_request(const char *method, const char *url, const char *bearer_token,
                     const char *content_type, const char *body,
                     char *out, size_t out_len, int timeout_ms);

/** Long-lived request whose response is read line by line (lichess NDJSON
 *  streams). `content_type` and `body` may be NULL. Lines longer than 16 KB
 *  are cut. Returns the HTTP status once the server ends the stream or `cb`
 *  stops it (lines of an error reply are delivered too); a negative value on a
 *  transport error; HAL_HTTP_IDLE_TIMEOUT if nothing arrived for
 *  `idle_timeout_ms`. */
int hal_http_stream_lines(const char *method, const char *url, const char *bearer_token,
                          const char *content_type, const char *body, int idle_timeout_ms,
                          hal_http_line_cb cb, void *user);

#ifdef __cplusplus
}
#endif
