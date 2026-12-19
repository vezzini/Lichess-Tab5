// Splits a byte stream into lines (NDJSON). Shared by the HTTP HALs, so the
// firmware and the simulator cut lines the same way.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/** Called per complete line: NUL-terminated, without "\n" or "\r\n"; len 0
 *  for an empty line (lichess's keep-alive). `truncated` if the line did not
 *  fit and was cut. Return false to stop. */
typedef bool (*line_buffer_cb)(const char *line, size_t len, bool truncated, void *user);

typedef struct {
    char *buf;
    size_t cap, len;
    bool overflow;              /* current line exceeded cap */
} line_buffer_t;

/** Use `storage` of `cap` bytes (cap >= 2). */
void line_buffer_init(line_buffer_t *lb, char *storage, size_t cap);

/** Feed bytes; calls cb for each line completed. False if cb asked to stop
 *  (the rest of `data` is dropped). */
bool line_buffer_push(line_buffer_t *lb, const char *data, size_t n, line_buffer_cb cb, void *user);

/** At the end of the stream: deliver a last line without "\n", if any. */
bool line_buffer_finish(line_buffer_t *lb, line_buffer_cb cb, void *user);

#ifdef __cplusplus
}
#endif
