#include "net/line_buffer.h"
#include <string.h>

void line_buffer_init(line_buffer_t *lb, char *storage, size_t cap)
{
    lb->buf = storage;
    lb->cap = cap;
    lb->len = 0;
    lb->overflow = false;
}

static bool emit(line_buffer_t *lb, line_buffer_cb cb, void *user)
{
    size_t n = lb->len;
    if (n > 0 && lb->buf[n - 1] == '\r') n--;
    lb->buf[n] = '\0';
    bool truncated = lb->overflow;
    lb->len = 0;
    lb->overflow = false;
    return cb(lb->buf, n, truncated, user);
}

bool line_buffer_push(line_buffer_t *lb, const char *data, size_t n, line_buffer_cb cb, void *user)
{
    for (size_t i = 0; i < n; i++) {
        char c = data[i];
        if (c == '\n') {
            if (!emit(lb, cb, user)) return false;
        } else if (lb->len + 1 < lb->cap) {      /* keep room for the NUL */
            lb->buf[lb->len++] = c;
        } else {
            lb->overflow = true;
        }
    }
    return true;
}

bool line_buffer_finish(line_buffer_t *lb, line_buffer_cb cb, void *user)
{
    if (lb->len == 0 && !lb->overflow) return true;
    return emit(lb, cb, user);
}
