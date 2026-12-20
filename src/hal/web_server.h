// HAL: a small HTTP server on the local network, for setup pages.
// firmware -> esp_http_server on port 80; sim -> a socket thread on
// localhost:$SIM_WEB_PORT (default 8080). One server at a time. Replies are
// sent with "Cache-Control: no-store".
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/** Answer one request: method "GET" or "POST", path without the query, the
 *  body ("" for none; at most HAL_WEB_BODY_MAX bytes). Write the reply into
 *  out and its type into *content_type; return the HTTP status. Runs on the
 *  server's task: no LVGL calls. */
typedef int (*hal_web_handler)(const char *method, const char *path, const char *body,
                               char *out, size_t out_len, const char **content_type, void *user);

#define HAL_WEB_BODY_MAX  2048
#define HAL_WEB_REPLY_MAX 8192

/** Start serving; returns the port, or -1. */
int hal_web_start(hal_web_handler handler, void *user);
void hal_web_stop(void);

#ifdef __cplusplus
}
#endif
