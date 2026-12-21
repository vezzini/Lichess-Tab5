// Analysis: lichess's cloud eval (with Stockfish behind it), and the
// background runner that answers only the newest question.
#include "fake_http.h"
#include "engine/engine_eval.h"
#include "lichess/lichess_eval.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

#define START "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"
#define AFTER_E4 "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1"

/* The example from lichess's API description (the start position). */
#define CLOUD_START \
    "{\"fen\":\"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq -\",\"knodes\":13683," \
    "\"depth\":22,\"pvs\":[{\"moves\":\"e2e4 c7c5 c2c3 g8f6 e4e5 f6d5 d2d4\",\"cp\":18}]}"
#define CLOUD_MATE \
    "{\"fen\":\"x\",\"knodes\":1,\"depth\":40,\"pvs\":[{\"moves\":\"d8h4\",\"mate\":-1}]}"
#define STOCKFISH_E4 \
    "{\"success\":true,\"evaluation\":0.31,\"mate\":null,\"bestmove\":\"bestmove c7c5 ponder g1f3\"}"

static void test_parse(void)
{
    engine_move_t m;
    char err[128];
    CHECK(lichess_cloud_eval_parse(200, CLOUD_START, &m, err, sizeof(err)));
    CHECK(strcmp(m.uci, "e2e4") == 0 && m.depth == 22 && m.has_eval && m.eval_cp == 18 && !m.has_mate);
    CHECK(lichess_cloud_eval_parse(200, CLOUD_MATE, &m, err, sizeof(err)));
    CHECK(strcmp(m.uci, "d8h4") == 0 && m.has_mate && m.mate == -1 && !m.has_eval);

    CHECK(!lichess_cloud_eval_parse(404, "{\"error\":\"No cloud evaluation available for that position\"}",
                                    &m, err, sizeof(err)));
    CHECK(strcmp(err, "not in lichess's cloud") == 0);
    CHECK(!lichess_cloud_eval_parse(429, "", &m, err, sizeof(err)) && strcmp(err, "lichess: too many requests") == 0);
    CHECK(!lichess_cloud_eval_parse(-1, "", &m, err, sizeof(err)) && strcmp(err, "lichess.org did not answer") == 0);
    CHECK(!lichess_cloud_eval_parse(200, "{\"pvs\":[]}", &m, err, sizeof(err)));
    CHECK(!lichess_cloud_eval_parse(200, "not json", &m, err, sizeof(err)));
}

static engine_fallback_t s_fb = { &lichess_cloud_eval, &engine_stockfish, 0, 0 };
static const engine_provider_t s_analysis = { "analysis", engine_fallback_best_move, &s_fb };

static bool wait_result(engine_eval_result_t *r)
{
    for (int i = 0; i < 300; i++) {
        if (engine_eval_poll(r)) return true;
        usleep(10 * 1000);
    }
    return false;
}

static void test_runner(void)
{
    engine_eval_result_t r;
    engine_eval_set_interval_ms(0);

    /* lichess has the position: one request, anonymous, FEN escaped. */
    fake_http_reset();
    fake_http_reply_for("/api/cloud-eval", 200, CLOUD_START);
    CHECK(engine_eval_ask(&s_analysis, START, 14));
    CHECK(wait_result(&r) && r.ok && strcmp(r.fen, START) == 0);
    CHECK(strcmp(r.move.uci, "e2e4") == 0 && strcmp(r.move.source, "lichess cloud") == 0);
    const fake_http_request_t *q = fake_http_find("/api/cloud-eval");
    CHECK(q && q->bearer[0] == '\0' && strstr(q->url, "fen=rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR%20w%20KQkq%20-%200%201"));
    CHECK(fake_http_count() == 1);
    CHECK(!engine_eval_poll(&r));                       /* reported once */

    /* It does not: Stockfish answers. */
    fake_http_reset();
    fake_http_reply_for("/api/cloud-eval", 404, "{\"error\":\"No cloud evaluation available for that position\"}");
    fake_http_reply_for("stockfish.online", 200, STOCKFISH_E4);
    CHECK(engine_eval_ask(&s_analysis, AFTER_E4, 14));
    CHECK(wait_result(&r) && r.ok && strcmp(r.fen, AFTER_E4) == 0);
    CHECK(strcmp(r.move.uci, "c7c5") == 0 && r.move.has_eval && r.move.eval_cp == 31);
    CHECK(strcmp(r.move.source, "Stockfish") == 0 && r.move.depth == 14);

    /* Neither: the reason. */
    fake_http_reset();
    fake_http_reply_for("/api/cloud-eval", -1, "");
    fake_http_reply_for("stockfish.online", -1, "");
    CHECK(engine_eval_ask(&s_analysis, START, 14));
    CHECK(wait_result(&r) && !r.ok);
    CHECK(strcmp(r.err, "lichess.org did not answer; stockfish.online did not answer") == 0);

    /* Questions asked one after the other: only the newest is answered. */
    fake_http_reset();
    engine_eval_set_interval_ms(300);
    fake_http_reply_for("/api/cloud-eval", 200, CLOUD_START);
    fake_http_reply_for("/api/cloud-eval", 200, CLOUD_MATE);
    CHECK(engine_eval_ask(&s_analysis, START, 14));    /* goes out at once (the last was long ago)... */
    usleep(50 * 1000);
    CHECK(engine_eval_ask(&s_analysis, AFTER_E4, 14)); /* ...this one waits for the pause */
    CHECK(engine_eval_ask(&s_analysis, AFTER_E4, 14)); /* the same again: nothing new */
    CHECK(wait_result(&r) && strcmp(r.fen, AFTER_E4) == 0 && strcmp(r.move.uci, "d8h4") == 0);
    CHECK(fake_http_count() == 2);
    CHECK(!engine_eval_poll(&r));

    /* Cancel drops an answer still coming. */
    fake_http_reset();
    fake_http_reply_for("/api/cloud-eval", 200, CLOUD_START);
    CHECK(engine_eval_ask(&s_analysis, START, 14));
    engine_eval_cancel();
    usleep(500 * 1000);
    CHECK(!engine_eval_poll(&r));
}

int main(void)
{
    test_parse();
    test_runner();
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("analysis: all tests passed\n");
    return 0;
}
