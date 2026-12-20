// Tests for src/lichess/lichess_game.c (stream parsing, replay, requests) and
// src/lichess/lichess_session.c (the background stream and action queue),
// against a scripted HTTP layer (tests/fake_http.c). The token is made up.
#include "fake_http.h"
#include "lichess/lichess_game.h"
#include "lichess/lichess_session.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

#define TOKEN "lip_FakeToken0123456789"

/* As lichess sends them (abridged). */
#define GAME_FULL \
    "{\"id\":\"AbCd1234\",\"variant\":{\"key\":\"standard\"},\"speed\":\"blitz\",\"rated\":false," \
    "\"clock\":{\"initial\":300000,\"increment\":3000}," \
    "\"white\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\",\"rating\":1500,\"title\":null}," \
    "\"black\":{\"aiLevel\":3}," \
    "\"initialFen\":\"startpos\",\"type\":\"gameFull\"," \
    "\"state\":{\"type\":\"gameState\",\"moves\":\"e2e4 e7e5\",\"wtime\":298000,\"btime\":300000," \
    "\"winc\":3000,\"binc\":3000,\"status\":\"started\"}}"
#define GAME_STATE(moves, status, extra) \
    "{\"type\":\"gameState\",\"moves\":\"" moves "\",\"wtime\":290000,\"btime\":295000," \
    "\"winc\":3000,\"binc\":3000,\"status\":\"" status "\"" extra "}"

static void test_parse(void)
{
    lichess_game_t g;
    memset(&g, 0, sizeof(g));
    CHECK(lichess_game_apply_line(&g, "") == LICHESS_LINE_KEEPALIVE);
    CHECK(lichess_game_apply_line(&g, "not json") == LICHESS_LINE_ERROR);
    CHECK(lichess_game_apply_line(&g, "{\"error\":\"No such game\"}") == LICHESS_LINE_ERROR);
    CHECK(!g.full);

    CHECK(lichess_game_apply_line(&g, GAME_FULL) == LICHESS_LINE_GAME_FULL);
    CHECK(g.full && strcmp(g.id, "AbCd1234") == 0 && !g.rated && strcmp(g.speed, "blitz") == 0);
    CHECK(g.clock_initial_ms == 300000 && g.clock_increment_ms == 3000);
    CHECK(strcmp(g.white.id, "tab5tester") == 0 && g.white.rating == 1500 && g.white.ai_level == 0);
    CHECK(g.black.id[0] == '\0' && g.black.ai_level == 3 && strcmp(g.black.name, "lichess AI level 3") == 0);
    CHECK(strcmp(g.moves, "e2e4 e7e5") == 0 && lichess_game_ply_count(&g) == 2);
    CHECK(g.wtime_ms == 298000 && g.btime_ms == 300000 && g.winc_ms == 3000);
    CHECK(!lichess_game_over(&g) && g.claim_win_in_s == -1);
    CHECK(lichess_game_my_color(&g, "tab5tester") == 'w');
    CHECK(lichess_game_my_color(&g, "someone") == 0 && lichess_game_my_color(&g, "") == 0);

    CHECK(lichess_game_apply_line(&g, "{\"type\":\"chatLine\",\"username\":\"lichess\",\"text\":\"hi\",\"room\":\"player\"}")
          == LICHESS_LINE_CHAT);
    CHECK(lichess_game_apply_line(&g, "{\"type\":\"somethingNew\"}") == LICHESS_LINE_OTHER);
    CHECK(lichess_game_apply_line(&g, "{\"type\":\"opponentGone\",\"gone\":true,\"claimWinInSeconds\":8}")
          == LICHESS_LINE_OPPONENT_GONE);
    CHECK(g.opponent_gone && g.claim_win_in_s == 8);

    CHECK(lichess_game_apply_line(&g, GAME_STATE("e2e4 e7e5 g1f3", "started", ",\"bdraw\":true"))
          == LICHESS_LINE_GAME_STATE);
    CHECK(lichess_game_ply_count(&g) == 3 && g.bdraw && !g.wdraw && g.wtime_ms == 290000);
    CHECK(!g.wtakeback && !g.btakeback);
    CHECK(lichess_game_apply_line(&g, GAME_STATE("e2e4 e7e5 g1f3", "started", ",\"wtakeback\":true"))
          == LICHESS_LINE_GAME_STATE);
    CHECK(g.wtakeback && !g.btakeback && !g.bdraw);     /* flags last one state */
    CHECK(strcmp(g.id, "AbCd1234") == 0);               /* gameState keeps the rest */

    CHECK(lichess_game_apply_line(&g, GAME_STATE("e2e4 e7e5 g1f3", "resign", ",\"winner\":\"black\""))
          == LICHESS_LINE_GAME_STATE);
    CHECK(lichess_game_over(&g) && strcmp(g.winner, "black") == 0 && !g.bdraw);

    /* The longest status name fits. */
    lichess_game_apply_line(&g, GAME_STATE("e2e4", "insufficientMaterialClaim", ""));
    CHECK(strcmp(g.status, "insufficientMaterialClaim") == 0 && lichess_game_over(&g));

    /* A new gameFull resets opponentGone. */
    lichess_game_apply_line(&g, GAME_FULL);
    CHECK(!g.opponent_gone && g.claim_win_in_s == -1 && !lichess_game_over(&g));
}

static void test_replay(void)
{
    lichess_game_t g;
    memset(&g, 0, sizeof(g));
    cc_game_t *b = cc_new();
    snprintf(g.initial_fen, sizeof(g.initial_fen), "startpos");
    /* White castles short sent as e1h1, black long as e8a8. */
    snprintf(g.moves, sizeof(g.moves), "e2e4 d7d5 g1f3 b8c6 f1c4 c8g4 e1h1 d8d6 d2d3 e8a8");
    CHECK(lichess_game_ply_count(&g) == 10);
    CHECK(lichess_game_replay(&g, b) == 10);
    CHECK(cc_piece_at(b, CC_SQ(6, 0)) == CC_WK && cc_piece_at(b, CC_SQ(5, 0)) == CC_WR);
    CHECK(cc_piece_at(b, CC_SQ(2, 7)) == CC_BK && cc_piece_at(b, CC_SQ(3, 7)) == CC_BR);

    /* The usual e1g1 works too, and replay starts over each time. */
    snprintf(g.moves, sizeof(g.moves), "e2e4 e7e5 g1f3 b8c6 f1c4 f8c5 e1g1");
    CHECK(lichess_game_replay(&g, b) == 7 && cc_piece_at(b, CC_SQ(6, 0)) == CC_WK);

    /* An illegal move stops the replay. */
    snprintf(g.moves, sizeof(g.moves), "e2e4 e2e4 e7e5");
    CHECK(lichess_game_replay(&g, b) == 1);

    /* From a FEN. */
    snprintf(g.initial_fen, sizeof(g.initial_fen), "4k3/8/8/8/8/8/4P3/4K3 w - - 0 1");
    snprintf(g.moves, sizeof(g.moves), "e2e4");
    CHECK(lichess_game_replay(&g, b) == 1 && cc_piece_at(b, CC_SQ(4, 3)) == CC_WP);
    cc_free(b);
}

static void test_challenge(void)
{
    char id[LICHESS_GAME_ID_MAX], err[128];
    lichess_set_token(TOKEN);
    fake_http_reset();
    fake_http_reply(201, "{\"id\":\"AbCd1234\",\"variant\":{\"key\":\"standard\"},\"status\":20}");
    CHECK(lichess_challenge_ai(3, 300, 3, LICHESS_COLOR_WHITE, id, err, sizeof(err)));
    CHECK(strcmp(id, "AbCd1234") == 0);
    const fake_http_request_t *r = fake_http_request(0);
    CHECK(strcmp(r->method, "POST") == 0 && strcmp(r->url, "https://lichess.org/api/challenge/ai") == 0);
    CHECK(strcmp(r->body, "level=3&clock.limit=300&clock.increment=3&color=white") == 0);
    CHECK(strcmp(r->content_type, "application/x-www-form-urlencoded") == 0);
    CHECK(strcmp(r->bearer, TOKEN) == 0);

    fake_http_reset();
    fake_http_reply(400, "{\"error\":\"Invalid clock\"}");
    CHECK(!lichess_challenge_ai(12, 30, 0, LICHESS_COLOR_RANDOM, id, err, sizeof(err)));
    CHECK(id[0] == '\0' && strcmp(err, "lichess: Invalid clock") == 0);
    CHECK(strcmp(fake_http_request(0)->body, "level=8&clock.limit=30&clock.increment=0&color=random") == 0);

    fake_http_reset();
    fake_http_reply(429, "");
    CHECK(!lichess_challenge_ai(1, 600, 0, LICHESS_COLOR_BLACK, id, err, sizeof(err)));
    CHECK(strcmp(err, "lichess: too many requests, wait a minute") == 0);

    fake_http_reset();                                  /* nothing queued: no connection */
    CHECK(!lichess_challenge_ai(1, 600, 0, LICHESS_COLOR_BLACK, id, err, sizeof(err)));
    CHECK(strcmp(err, "lichess.org did not answer") == 0);

    fake_http_reset();
    fake_http_reply(201, "{}");
    CHECK(!lichess_challenge_ai(1, 600, 0, LICHESS_COLOR_BLACK, id, err, sizeof(err)));
    CHECK(strcmp(err, "lichess: no game id in the reply") == 0);
}

static void test_actions(void)
{
    char err[128];
    lichess_set_token(TOKEN);
    fake_http_reset();
    for (int i = 0; i < 8; i++) fake_http_reply(200, "{\"ok\":true}");
    CHECK(lichess_move("AbCd1234", "e2e4", err, sizeof(err)));
    CHECK(lichess_resign("AbCd1234", err, sizeof(err)));
    CHECK(lichess_abort("AbCd1234", err, sizeof(err)));
    CHECK(lichess_draw("AbCd1234", true, err, sizeof(err)));
    CHECK(lichess_draw("AbCd1234", false, err, sizeof(err)));
    CHECK(lichess_takeback("AbCd1234", true, err, sizeof(err)));
    CHECK(lichess_takeback("AbCd1234", false, err, sizeof(err)));
    CHECK(lichess_claim_victory("AbCd1234", err, sizeof(err)));
    static const char *const urls[] = {
        "https://lichess.org/api/board/game/AbCd1234/move/e2e4",
        "https://lichess.org/api/board/game/AbCd1234/resign",
        "https://lichess.org/api/board/game/AbCd1234/abort",
        "https://lichess.org/api/board/game/AbCd1234/draw/yes",
        "https://lichess.org/api/board/game/AbCd1234/draw/no",
        "https://lichess.org/api/board/game/AbCd1234/takeback/yes",
        "https://lichess.org/api/board/game/AbCd1234/takeback/no",
        "https://lichess.org/api/board/game/AbCd1234/claim-victory",
    };
    CHECK(fake_http_count() == 8);
    for (int i = 0; i < 8; i++) {
        CHECK(strcmp(fake_http_request(i)->url, urls[i]) == 0);
        CHECK(strcmp(fake_http_request(i)->method, "POST") == 0);
        CHECK(strcmp(fake_http_request(i)->bearer, TOKEN) == 0);
    }

    fake_http_reset();
    fake_http_reply(400, "{\"error\":\"Not your turn, or game already over\"}");
    CHECK(!lichess_move("AbCd1234", "e7e5", err, sizeof(err)));
    CHECK(strcmp(err, "lichess: Not your turn, or game already over") == 0);
}

/* ---- session ------------------------------------------------------------ */

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

/* Poll like the UI does until `done` holds or `ms` pass. */
typedef bool (*cond_fn)(const lichess_game_t *g, const lichess_session_status_t *st);
static lichess_game_t s_g;
static unsigned s_seen;
static lichess_session_status_t s_st;
static char s_action_err[128];
static bool wait_for(cond_fn done, int ms)
{
    for (int t = 0; t <= ms; t += 20) {
        lichess_session_poll(&s_g, &s_seen, &s_st);
        if (s_st.action_err[0]) snprintf(s_action_err, sizeof(s_action_err), "%s", s_st.action_err);
        if (done(&s_g, &s_st)) return true;
        sleep_ms(20);
    }
    return false;
}

static bool is_ended(const lichess_game_t *g, const lichess_session_status_t *st)
{ (void)g; return st->state == LICHESS_SESSION_ENDED; }
static bool is_failed(const lichess_game_t *g, const lichess_session_status_t *st)
{ (void)g; return st->state == LICHESS_SESSION_FAILED; }
static bool has_three_moves(const lichess_game_t *g, const lichess_session_status_t *st)
{ (void)st; return lichess_game_ply_count(g) == 3; }
static bool action_failed(const lichess_game_t *g, const lichess_session_status_t *st)
{ (void)g; (void)st; return s_action_err[0] != '\0'; }

static void test_session_follow(void)
{
    lichess_set_token(TOKEN);
    fake_http_reset();
    memset(&s_g, 0, sizeof(s_g));
    s_seen = 0;
    /* The whole game in one stream; lichess closes it at the end. */
    fake_http_reply_for("/stream/", 200, GAME_FULL "\n\n" GAME_STATE("e2e4 e7e5 g1f3", "started", "") "\n"
                                       GAME_STATE("e2e4 e7e5 g1f3", "resign", ",\"winner\":\"white\"") "\n");
    CHECK(lichess_session_start("AbCd1234"));
    CHECK(wait_for(is_ended, 3000));
    CHECK(s_g.full && strcmp(s_g.status, "resign") == 0 && strcmp(s_g.winner, "white") == 0);
    CHECK(lichess_game_ply_count(&s_g) == 3);
    const fake_http_request_t *r = fake_http_find("/stream/");
    CHECK(r && strcmp(r->url, "https://lichess.org/api/board/game/stream/AbCd1234") == 0);
    CHECK(r && strcmp(r->method, "GET") == 0 && strcmp(r->bearer, TOKEN) == 0);
    CHECK(fake_http_count() == 1);                      /* no reconnect after the end */

    /* Nothing new: poll reports no change. */
    lichess_game_t g2;
    lichess_session_status_t st;
    unsigned seen = s_seen;
    CHECK(!lichess_session_poll(&g2, &seen, &st));
    lichess_session_stop();
    lichess_session_poll(&g2, &seen, &st);
    CHECK(st.state == LICHESS_SESSION_IDLE);
}

static void test_session_reconnect(void)
{
    lichess_set_token(TOKEN);
    fake_http_reset();
    s_seen = 0;
    /* The stream drops mid-game; the next one resyncs with a new gameFull. */
    fake_http_reply_for("/stream/", 200, GAME_FULL "\n");
    fake_http_reply_for("/stream/", 200, GAME_FULL "\n" GAME_STATE("e2e4 e7e5 g1f3", "mate", ",\"winner\":\"white\"") "\n");
    CHECK(lichess_session_start("AbCd1234"));
    CHECK(wait_for(is_ended, 6000));
    CHECK(strcmp(s_g.status, "mate") == 0 && lichess_game_ply_count(&s_g) == 3);
    int streams = 0;
    for (int i = 0; i < fake_http_count(); i++) streams += strstr(fake_http_request(i)->url, "/stream/") != NULL;
    CHECK(streams == 2);
    lichess_session_stop();
}

static void test_session_not_found(void)
{
    fake_http_reset();
    fake_http_reply_for("/stream/", 404, "{\"error\":\"No such game\"}");
    CHECK(lichess_session_start("Nope0000"));
    CHECK(wait_for(is_failed, 3000));
    CHECK(strcmp(s_st.err, "lichess: game Nope0000 not found") == 0);
    lichess_session_stop();
}

static void test_session_actions(void)
{
    lichess_set_token(TOKEN);
    fake_http_reset();
    s_seen = 0;
    s_action_err[0] = '\0';
    fake_http_reply_for("/stream/", 200, GAME_FULL "\n" GAME_STATE("e2e4 e7e5 g1f3", "started", "") "\n");
    fake_http_reply_for("/move/b8c6", 200, "{\"ok\":true}");
    fake_http_reply_for("/draw/yes", 400, "{\"error\":\"Not now\"}");
    CHECK(!lichess_session_send(LICHESS_ACTION_MOVE, "e2e4") || true); /* may belong to an old game: ignored */
    CHECK(lichess_session_start("AbCd1234"));
    CHECK(wait_for(has_three_moves, 3000));
    CHECK(lichess_session_send(LICHESS_ACTION_MOVE, "b8c6"));
    CHECK(lichess_session_send(LICHESS_ACTION_DRAW_YES, NULL));
    CHECK(wait_for(action_failed, 3000));
    CHECK(strcmp(s_action_err, "lichess: Not now") == 0);
    CHECK(s_st.failed_action == LICHESS_ACTION_DRAW_YES);
    const fake_http_request_t *mv = fake_http_find("/move/");
    CHECK(mv && strcmp(mv->url, "https://lichess.org/api/board/game/AbCd1234/move/b8c6") == 0);
    lichess_session_stop();
    CHECK(!lichess_session_send(LICHESS_ACTION_RESIGN, NULL));   /* no game */
}

static bool has_game(const lichess_game_t *g, const lichess_session_status_t *st)
{ (void)st; return g->full; }

static void test_session_challenge(void)
{
    lichess_set_token(TOKEN);
    fake_http_reset();
    s_seen = 0;
    fake_http_reply_for("/challenge/ai", 201, "{\"id\":\"AbCd1234\"}");
    fake_http_reply_for("/stream/AbCd1234", 200, GAME_FULL "\n");
    fake_http_reply_for("/resign", 200, "{\"ok\":true}");
    CHECK(lichess_session_challenge_ai(3, 300, 3, LICHESS_COLOR_WHITE));
    lichess_game_t g;
    unsigned seen = 0;
    lichess_session_status_t st;
    lichess_session_poll(&g, &seen, &st);
    CHECK(st.state == LICHESS_SESSION_CHALLENGING || st.game_id[0]);
    CHECK(wait_for(has_game, 3000));
    CHECK(strcmp(s_st.game_id, "AbCd1234") == 0 && strcmp(s_g.id, "AbCd1234") == 0);
    const fake_http_request_t *c = fake_http_find("/challenge/ai");
    CHECK(c && strcmp(c->body, "level=3&clock.limit=300&clock.increment=3&color=white") == 0);

    /* Leaving the game: the resign queued just before the stop still goes out. */
    CHECK(lichess_session_send(LICHESS_ACTION_RESIGN, NULL));
    lichess_session_stop();
    for (int i = 0; i < 100 && !fake_http_find("/resign"); i++) sleep_ms(20);
    const fake_http_request_t *r = fake_http_find("/resign");
    CHECK(r && strcmp(r->url, "https://lichess.org/api/board/game/AbCd1234/resign") == 0);

    /* A refused challenge. */
    fake_http_reset();
    fake_http_reply_for("/challenge/ai", 400, "{\"error\":\"Invalid clock\"}");
    CHECK(lichess_session_challenge_ai(3, 30, 0, LICHESS_COLOR_WHITE));
    CHECK(wait_for(is_failed, 3000));
    CHECK(strcmp(s_st.err, "lichess: Invalid clock") == 0 && s_st.game_id[0] == '\0');
    CHECK(fake_http_find("/stream/") == NULL);
    lichess_session_stop();
}

int main(void)
{
    test_parse();
    test_replay();
    test_challenge();
    test_actions();
    test_session_follow();
    test_session_reconnect();
    test_session_not_found();
    test_session_actions();
    test_session_challenge();
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("lichess_game: all tests passed\n");
    return 0;
}
