// lichess puzzles: reading a PuzzleAndGame reply, and fetching one.
#include "fake_http.h"
#include "lichess/lichess_puzzle.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

/* The daily puzzle example from lichess's API description. */
#define DAILY \
    "{\"game\":{\"id\":\"wpKO78RW\",\"perf\":{\"key\":\"blitz\",\"name\":\"Blitz\"},\"rated\":true," \
    "\"players\":[{\"name\":\"WhiteOne\",\"id\":\"whiteone\",\"color\":\"white\",\"rating\":1950}," \
    "{\"name\":\"BlackOne\",\"id\":\"blackone\",\"color\":\"black\",\"rating\":1932,\"title\":\"FM\"}]," \
    "\"pgn\":\"e4 e5 Nf3\",\"clock\":\"5+0\"}," \
    "\"puzzle\":{\"id\":\"hXNHy\",\"rating\":1728,\"plays\":57448," \
    "\"solution\":[\"e2f2\",\"e3f2\",\"c2h7\",\"g8h7\",\"f4f8\"]," \
    "\"themes\":[\"endgame\",\"long\",\"crushing\"]," \
    "\"fen\":\"5rk1/6p1/4b2p/1p1p4/p2P1R2/2P1p1P1/P1B1RrK1/8 w - - 1 1\",\"lastMove\":\"f3f2\",\"initialPly\":73}}"

static void test_parse(void)
{
    lichess_puzzle_t p;
    CHECK(lichess_puzzle_parse(DAILY, &p));
    CHECK(strcmp(p.id, "hXNHy") == 0 && p.rating == 1728 && p.plays == 57448);
    CHECK(strcmp(p.fen, "5rk1/6p1/4b2p/1p1p4/p2P1R2/2P1p1P1/P1B1RrK1/8 w - - 1 1") == 0);
    CHECK(strcmp(p.last_move, "f3f2") == 0);
    CHECK(p.solution_len == 5 && strcmp(p.solution[0], "e2f2") == 0 && strcmp(p.solution[4], "f4f8") == 0);
    CHECK(strcmp(p.themes, "endgame, long, crushing") == 0);
    CHECK(strcmp(p.game_id, "wpKO78RW") == 0);
    CHECK(strcmp(p.white, "WhiteOne (1950)") == 0 && strcmp(p.black, "FM BlackOne (1932)") == 0);

    CHECK(!lichess_puzzle_parse("{\"error\":\"Not found\"}", &p));
    CHECK(!lichess_puzzle_parse("not json", &p));
    CHECK(!lichess_puzzle_parse("{\"puzzle\":{\"id\":\"x\",\"solution\":[\"e2e4\"]}}", &p));   /* no FEN */
}

static lichess_puzzle_state_t wait_done(lichess_puzzle_t *p, char *err)
{
    for (int i = 0; i < 300; i++) {
        lichess_puzzle_state_t st = lichess_puzzle_take(p, err, 128);
        if (st != LICHESS_PUZZLE_LOADING) return st;
        usleep(10 * 1000);
    }
    return LICHESS_PUZZLE_LOADING;
}

static void test_fetch(void)
{
    lichess_puzzle_t p;
    char err[128];
    fake_http_reset();
    fake_http_reply_for("/api/puzzle/daily", 200, DAILY);
    CHECK(lichess_puzzle_fetch(true));
    CHECK(wait_done(&p, err) == LICHESS_PUZZLE_READY && strcmp(p.id, "hXNHy") == 0);
    const fake_http_request_t *r = fake_http_find("/api/puzzle/daily");
    CHECK(r && strcmp(r->method, "GET") == 0 && r->bearer[0] == '\0');   /* anonymous */
    CHECK(lichess_puzzle_take(&p, err, sizeof(err)) == LICHESS_PUZZLE_IDLE);   /* taken */

    fake_http_reset();
    fake_http_reply_for("/api/puzzle/next", 200, DAILY);
    CHECK(lichess_puzzle_fetch(false));
    CHECK(wait_done(&p, err) == LICHESS_PUZZLE_READY);
    CHECK(fake_http_find("https://lichess.org/api/puzzle/next") != NULL);

    fake_http_reset();
    fake_http_reply_for("/api/puzzle/next", 429, "{\"error\":\"Too many requests\"}");
    CHECK(lichess_puzzle_fetch(false));
    CHECK(wait_done(&p, err) == LICHESS_PUZZLE_FAILED);
    CHECK(strcmp(err, "lichess: too many requests, wait a minute") == 0);
    CHECK(lichess_puzzle_take(&p, err, sizeof(err)) == LICHESS_PUZZLE_IDLE);   /* reported once */

    fake_http_reset();
    fake_http_reply_for("/api/puzzle/next", -1, "");
    CHECK(lichess_puzzle_fetch(false));
    CHECK(wait_done(&p, err) == LICHESS_PUZZLE_FAILED && strcmp(err, "lichess.org did not answer") == 0);
}

int main(void)
{
    test_parse();
    test_fetch();
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("lichess_puzzle: all tests passed\n");
    return 0;
}
