// Tests for src/net/line_buffer: lines split across chunks, CRLF, keep-alive
// empty lines, a missing final newline, overlong lines, and stopping.
#include "net/line_buffer.h"
#include <stdio.h>
#include <string.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

static char g_lines[16][64];
static bool g_trunc[16];
static int g_n, g_stop_after = -1;

static bool collect(const char *line, size_t len, bool truncated, void *user)
{
    (void)user;
    if (g_n < 16) {
        CHECK(strlen(line) == len);
        snprintf(g_lines[g_n], sizeof(g_lines[0]), "%s", line);
        g_trunc[g_n] = truncated;
    }
    g_n++;
    return g_n != g_stop_after;
}

static void reset(void) { g_n = 0; g_stop_after = -1; memset(g_trunc, 0, sizeof(g_trunc)); }

int main(void)
{
    char store[16];
    line_buffer_t lb;

    reset();                                       /* chunks cut mid-line, CRLF, keep-alives */
    line_buffer_init(&lb, store, sizeof(store));
    const char *chunks[] = { "{\"a\":", "1}\n\n", "{\"b\":2}\r", "\n", "\n{\"c\"", ":3}" };
    for (int i = 0; i < 6; i++) CHECK(line_buffer_push(&lb, chunks[i], strlen(chunks[i]), collect, NULL));
    CHECK(g_n == 4);
    CHECK(strcmp(g_lines[0], "{\"a\":1}") == 0 && strcmp(g_lines[1], "") == 0);
    CHECK(strcmp(g_lines[2], "{\"b\":2}") == 0 && strcmp(g_lines[3], "") == 0);
    CHECK(line_buffer_finish(&lb, collect, NULL));  /* last line without "\n" */
    CHECK(g_n == 5 && strcmp(g_lines[4], "{\"c\":3}") == 0);
    CHECK(line_buffer_finish(&lb, collect, NULL) && g_n == 5);   /* nothing left */

    reset();                                       /* a line longer than the buffer is cut, flagged */
    line_buffer_init(&lb, store, sizeof(store));
    const char *longl = "0123456789abcdefghij\nok\n";
    CHECK(line_buffer_push(&lb, longl, strlen(longl), collect, NULL));
    CHECK(g_n == 2 && strcmp(g_lines[0], "0123456789abcde") == 0 && g_trunc[0]);
    CHECK(strcmp(g_lines[1], "ok") == 0 && !g_trunc[1]);

    reset();                                       /* the callback stops the stream */
    g_stop_after = 2;
    line_buffer_init(&lb, store, sizeof(store));
    CHECK(!line_buffer_push(&lb, "a\nb\nc\n", 6, collect, NULL));
    CHECK(g_n == 2);

    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all line_buffer tests passed\n");
    return 0;
}
