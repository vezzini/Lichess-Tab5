// HAL: HTTPS client. firmware -> esp_http_client + mbedTLS; sim -> libcurl.
#pragma once
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct hal_http_stream hal_http_stream_t;

/** Called once per received line (NDJSON). Return false to close the stream. */
typedef bool (*hal_http_line_cb)(const char *line, size_t len, void *user);

/** Blocking request. Returns HTTP status, or a negative value on transport error
 *  (including no answer within `timeout_ms`). `body` may be NULL. Response is
 *  written into `out` (NUL-terminated, truncated). */
int hal_http_request(const char *method, const char *url, const char *bearer_token,
                     const char *content_type, const char *body,
                     char *out, size_t out_len, int timeout_ms);

/** Long-lived GET that delivers the response line by line (lichess NDJSON streams). */
int hal_http_stream_lines(const char *url, const char *bearer_token,
                          hal_http_line_cb cb, void *user);

#ifdef __cplusplus
}
#endif
