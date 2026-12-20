// lichess TV: reading the feed's lines, and keeping the feed open.
#include "fake_http.h"
#include "lichess/lichess_tv.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

/* Lines as lichess sends them (the players renamed). */
#define FEATURED \
    "{\"t\":\"featured\",\"d\":{\"id\":\"YggCl8yr\",\"orientation\":\"black\",\"players\":[" \
    "{\"color\":\"white\",\"user\":{\"name\":\"WhiteOne\",\"title\":\"GM\",\"id\":\"whiteone\"},\"rating\":2643,\"seconds\":180}," \
    "{\"color\":\"black\",\"user\":{\"name\":\"BlackOne\",\"title\":\"GM\",\"flair\":\"smileys.clown-face\",\"id\":\"blackone\"}," \
    "\"rating\":2741,\"seconds\":175}]," \
    "\"fen\":\"r4rk1/1b1Rbp2/p1q1n2p/1p1N1Qp1/6N1/8/PPP2pPP/5RK1 w - - 0 22\"}}"
#define MOVE1 \
    "{\"t\":\"fen\",\"d\":{\"fen\":\"r4rk1/1b2bp2/p3n2p/1p1R1Qp1/6N1/8/PPP2RPP/6K1 b - - 0 23\",\"lm\":\"d7d5\",\"wc\":31,\"bc\":34}}"
#define MOVE2 \
    "{\"t\":\"fen\",\"d\":{\"fen\":\"r4rk1/4bp2/p3n2p/1p1b1Qp1/6N1/8/PPP2RPP/6K1 w - - 0 24\",\"lm\":\"b7d5\",\"wc\":31,\"bc\":33}}"
#define FEATURED_AI \
    "{\"t\":\"featured\",\"d\":{\"id\":\"Ab12Cd34\",\"orientation\":\"white\",\"players\":[" \
    "{\"color\":\"white\",\"user\":{\"name\":\"Someone\",\"id\":\"someone\"},\"rating\":1500,\"seconds\":600}," \
    "{\"color\":\"black\",\"ai\":5,\"seconds\":600}]," \
    "\"fen\":\"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1\"}}"

static void test_parse(void)
{
    lichess_tv_t tv;
    memset(&tv, 0, sizeof(tv));
    CHECK(lichess_tv_parse(FEATURED, &tv) == LICHESS_TV_FEATURED);
    CHECK(strcmp(tv.id, "YggCl8yr") == 0 && tv.orientation == 'b');
    CHECK(strcmp(tv.player[0].name, "WhiteOne") == 0 && strcmp(tv.player[0].title, "GM") == 0);
    CHECK(tv.player[0].rating == 2643 && tv.player[0].seconds == 180);
    CHECK(strcmp(tv.player[1].name, "BlackOne") == 0 && tv.player[1].rating == 2741 && tv.player[1].seconds == 175);
    CHECK(strcmp(tv.fen, "r4rk1/1b1Rbp2/p1q1n2p/1p1N1Qp1/6N1/8/PPP2pPP/5RK1 w - - 0 22") == 0);
    CHECK(tv.last_move[0] == '\0');

    CHECK(lichess_tv_parse(MOVE1, &tv) == LICHESS_TV_MOVE);
    CHECK(strcmp(tv.fen, "r4rk1/1b2bp2/p3n2p/1p1R1Qp1/6N1/8/PPP2RPP/6K1 b - - 0 23") == 0);
    CHECK(strcmp(tv.last_move, "d7d5") == 0);
    CHECK(tv.player[0].seconds == 31 && tv.player[1].seconds == 34);
    CHECK(strcmp(tv.id, "YggCl8yr") == 0 && strcmp(tv.player[1].name, "BlackOne") == 0);   /* kept */

    /* The next game replaces everything; lichess's AI has no user. */
    CHECK(lichess_tv_parse(FEATURED_AI, &tv) == LICHESS_TV_FEATURED);
    CHECK(strcmp(tv.id, "Ab12Cd34") == 0 && tv.orientation == 'w' && tv.last_move[0] == '\0');
    CHECK(strcmp(tv.player[1].name, "lichess AI level 5") == 0 && tv.player[1].rating == 0);
    CHECK(tv.player[0].title[0] == '\0');

    lichess_tv_t before = tv;
    CHECK(lichess_tv_parse("", &tv) == LICHESS_TV_NONE);
    CHECK(lichess_tv_parse("not json", &tv) == LICHESS_TV_NONE);
    CHECK(lichess_tv_parse("{\"t\":\"fen\",\"d\":{\"lm\":\"e2e4\"}}", &tv) == LICHESS_TV_NONE);   /* no FEN */
    CHECK(lichess_tv_parse("{\"t\":\"other\",\"d\":{\"fen\":\"8/8/8/8/8/8/8/8 w - - 0 1\"}}", &tv) == LICHESS_TV_NONE);
    CHECK(memcmp(&before, &tv, sizeof(tv)) == 0);
}

static bool wait_for(lichess_tv_t *tv, unsigned *seen)
{
    for (int i = 0; i < 300; i++) {
        if (lichess_tv_poll(tv, seen)) return true;
        usleep(10 * 1000);
    }
    return false;
}

static void test_feed(void)
{
    lichess_tv_t tv;
    unsigned seen = 0;
    fake_http_reset();
    fake_http_live_open("/api/tv/feed");
    CHECK(lichess_tv_start());
    CHECK(wait_for(&tv, &seen) && tv.id[0] == '\0');            /* nothing yet */
    CHECK(lichess_tv_state(NULL, 0) == LICHESS_TV_CONNECTING);

    fake_http_live_push_to("/api/tv/feed", MOVE1);              /* no game yet: ignored */
    fake_http_live_push_to("/api/tv/feed", FEATURED);
    CHECK(wait_for(&tv, &seen) && strcmp(tv.id, "YggCl8yr") == 0);
    CHECK(lichess_tv_state(NULL, 0) == LICHESS_TV_LIVE);
    const fake_http_request_t *r = fake_http_find("/api/tv/feed");
    CHECK(r && strcmp(r->method, "GET") == 0 && r->bearer[0] == '\0');   /* anonymous */

    fake_http_live_push_to("/api/tv/feed", MOVE1);
    fake_http_live_push_to("/api/tv/feed", MOVE2);
    for (int i = 0; i < 300 && strcmp(tv.last_move, "b7d5") != 0; i++) {
        lichess_tv_poll(&tv, &seen);
        usleep(10 * 1000);
    }
    CHECK(strcmp(tv.last_move, "b7d5") == 0 && tv.player[1].seconds == 33);
    CHECK(!lichess_tv_poll(&tv, &seen));                         /* nothing new */

    /* A drop: reconnecting, then the feed opens again. */
    fake_http_live_close_to("/api/tv/feed", -1);
    char err[96] = "";
    for (int i = 0; i < 300 && lichess_tv_state(err, sizeof(err)) != LICHESS_TV_RECONNECTING; i++) usleep(10 * 1000);
    CHECK(lichess_tv_state(err, sizeof(err)) == LICHESS_TV_RECONNECTING);
    CHECK(strcmp(err, "connection to lichess lost") == 0);

    lichess_tv_stop();
    CHECK(lichess_tv_state(NULL, 0) == LICHESS_TV_OFF);
}

int main(void)
{
    test_parse();
    test_feed();
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("lichess_tv: all tests passed\n");
    return 0;
}
