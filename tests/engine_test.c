// Tests for src/engine: chess-api.com reply parsing (bodies as the service
// sends them, including its errors and a gateway timeout), levels, the
// random mover, and engine_job on its background thread. No network.
#include "chess_core/chess_core.h"
#include "engine/engine.h"
#include "engine/engine_job.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

static void test_parse(void)
{
    engine_move_t m;
    char err[96];

    /* The example reply from the chess-api.com documentation. */
    static const char ok[] =
        "{\"text\":\"Move b7 \xe2\x86\x92 b8 (b8=Q+): [-11.62]. Black is winning. Depth 12.\","
        "\"eval\":-11.62,\"move\":\"b7b8q\",\"fen\":\"8/1P1R4/n1r2B2/3Pp3/1k4P1/6K1/Bppr1P2/2q5 w - - 0 1\","
        "\"depth\":12,\"winChance\":1.3672836783305158,"
        "\"continuationArr\":[\"a6c5\",\"b7b8q\",\"c6b6\",\"b8b6\",\"b4a3\"],\"mate\":null,"
        "\"centipawns\":\"-1162\",\"san\":\"b8=Q+\",\"lan\":\"b7b8q\",\"turn\":\"w\",\"color\":\"w\","
        "\"piece\":\"p\",\"flags\":\"np\",\"isCapture\":false,\"isCastling\":false,\"isPromotion\":true,"
        "\"from\":\"b7\",\"to\":\"b8\",\"fromNumeric\":\"27\",\"toNumeric\":\"28\",\"taskId\":\"0k1pkg83g\","
        "\"time\":10677,\"type\":\"move\"}";
    CHECK(engine_chessapi_parse(200, ok, &m, err, sizeof(err)));
    CHECK(strcmp(m.uci, "b7b8q") == 0);
    CHECK(m.depth == 12);
    CHECK(m.has_eval && m.eval_cp == -1162);
    CHECK(!m.has_mate);

    static const char mate[] = "{ \"type\": \"bestmove\", \"move\": \"f7f8\", \"depth\": 5, \"mate\": 1, \"eval\": 1000 }";
    CHECK(engine_chessapi_parse(200, mate, &m, err, sizeof(err)));
    CHECK(strcmp(m.uci, "f7f8") == 0 && m.has_mate && m.mate == 1);

    /* What the service answers for a bad FEN (seen on 2026-12-19). */
    static const char bad_fen[] = "{\n  \"type\": \"error\",\n  \"error\": \"INVALID_FEN\",\n"
                                  "  \"text\": \"Invalid FEN: castling availability is invalid\"\n}";
    CHECK(!engine_chessapi_parse(200, bad_fen, &m, err, sizeof(err)));
    CHECK(strcmp(err, "chess-api.com: Invalid FEN: castling availability is invalid") == 0);

    /* nginx in front of it when the engine does not answer (also seen). */
    static const char gateway[] = "<html>\n<head><title>504 Gateway Time-out</title></head>\n</html>\n";
    CHECK(!engine_chessapi_parse(504, gateway, &m, err, sizeof(err)));
    CHECK(strcmp(err, "chess-api.com: HTTP 504") == 0);

    CHECK(!engine_chessapi_parse(-1, "", &m, err, sizeof(err)));
    CHECK(strcmp(err, "chess-api.com did not answer") == 0);   /* no connection or timeout */

    CHECK(!engine_chessapi_parse(200, "{\"type\":\"move\",\"move\":null}", &m, err, sizeof(err)));
    CHECK(strcmp(err, "chess-api.com: no move in the reply") == 0);
    CHECK(!engine_chessapi_parse(200, "", &m, err, sizeof(err)));
}

/* Replies seen from stockfish.online on 2026-12-19. */
static void test_parse_stockfish_online(void)
{
    engine_move_t m;
    char err[96];
    CHECK(engine_stockfish_online_parse(200, "{\"success\":true,\"evaluation\":0.52,\"mate\":null,"
        "\"bestmove\":\"bestmove e7e5 ponder g1f3\",\"continuation\":\"e7e5 g1f3 b8c6\"}", &m, err, sizeof(err)));
    CHECK(strcmp(m.uci, "e7e5") == 0 && m.has_eval && m.eval_cp == 52 && !m.has_mate);

    CHECK(engine_stockfish_online_parse(200, "{\"success\":true,\"evaluation\":null,\"mate\":\"1\","
        "\"bestmove\":\"bestmove d1d8\",\"continuation\":\"d1d8\"}", &m, err, sizeof(err)));
    CHECK(strcmp(m.uci, "d1d8") == 0 && m.has_mate && m.mate == 1 && !m.has_eval);

    CHECK(engine_stockfish_online_parse(200, "{\"success\":true,\"evaluation\":null,\"bestmove\":\"bestmove e7e8q\"}",
                                        &m, err, sizeof(err)));
    CHECK(strcmp(m.uci, "e7e8q") == 0);

    CHECK(!engine_stockfish_online_parse(200, "{\"success\":true,\"evaluation\":null,\"mate\":0,"
        "\"bestmove\":\"bestmove (none)\",\"continuation\":null}", &m, err, sizeof(err)));
    CHECK(strcmp(err, "stockfish.online: no move in the reply") == 0);

    CHECK(!engine_stockfish_online_parse(200, "{\"success\":false, \"error\":\"Invalid FEN\"}", &m, err, sizeof(err)));
    CHECK(strcmp(err, "stockfish.online: Invalid FEN") == 0);
    CHECK(!engine_stockfish_online_parse(200, "{\"success\":false, \"error\":\"Depth must be less than 16\"}",
                                         &m, err, sizeof(err)));
    CHECK(strcmp(err, "stockfish.online: Depth must be less than 16") == 0);

    CHECK(!engine_stockfish_online_parse(502, "<html>Bad gateway</html>", &m, err, sizeof(err)));
    CHECK(strcmp(err, "stockfish.online: HTTP 502") == 0);
    CHECK(!engine_stockfish_online_parse(-1, "", &m, err, sizeof(err)));
    CHECK(strcmp(err, "stockfish.online did not answer") == 0);
}

/* Fake services for the fallback. */
static int g_a_calls, g_b_calls;
static bool g_a_up = true, g_b_up = true;
static bool fake(bool up, int *calls, const char *name, engine_move_t *out, char *err, size_t err_len)
{
    (*calls)++;
    memset(out, 0, sizeof(*out));
    if (!up) { snprintf(err, err_len, "%s down", name); return false; }
    snprintf(out->uci, sizeof(out->uci), "e2e4");
    return true;
}
static bool fake_a(const engine_provider_t *s, const char *f, int d, engine_move_t *o, char *e, size_t l)
{ (void)s; (void)f; (void)d; return fake(g_a_up, &g_a_calls, "A", o, e, l); }
static bool fake_b(const engine_provider_t *s, const char *f, int d, engine_move_t *o, char *e, size_t l)
{ (void)s; (void)f; (void)d; return fake(g_b_up, &g_b_calls, "B", o, e, l); }
static const engine_provider_t prov_a = { "A", fake_a, NULL }, prov_b = { "B", fake_b, NULL };

static void test_fallback(void)
{
    engine_fallback_t fb = { &prov_a, &prov_b, 300, 0 };
    engine_provider_t both = { "both", engine_fallback_best_move, &fb };
    static const char start[] = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    engine_move_t m;
    char err[96];

    CHECK(both.best_move(&both, start, 8, &m, err, sizeof(err)));       /* A answers */
    CHECK(strcmp(m.source, "A") == 0 && g_a_calls == 1 && g_b_calls == 0);

    g_a_up = false;                                                       /* A fails: B answers */
    CHECK(both.best_move(&both, start, 8, &m, err, sizeof(err)));
    CHECK(strcmp(m.source, "B") == 0 && g_a_calls == 2 && g_b_calls == 1);

    g_a_up = true;                                                        /* A skipped for a while */
    CHECK(both.best_move(&both, start, 8, &m, err, sizeof(err)));
    CHECK(strcmp(m.source, "B") == 0 && g_a_calls == 2 && g_b_calls == 2);

    fb.primary_down_until = 0;                                            /* the wait is over */
    CHECK(both.best_move(&both, start, 8, &m, err, sizeof(err)));
    CHECK(strcmp(m.source, "A") == 0 && g_a_calls == 3);

    g_a_up = g_b_up = false;                                              /* both down */
    CHECK(!both.best_move(&both, start, 8, &m, err, sizeof(err)));
    CHECK(strcmp(err, "A down; B down") == 0);
    CHECK(!both.best_move(&both, start, 8, &m, err, sizeof(err)));     /* A skipped: B's reason */
    CHECK(strcmp(err, "B down") == 0);
    g_a_up = g_b_up = true;
}

static void test_levels(void)
{
    CHECK(engine_level(0).depth == engine_level(1).depth);       /* clamped */
    CHECK(engine_level(99).depth == 18);
    for (int l = ENGINE_LEVEL_MIN + 1; l <= ENGINE_LEVEL_MAX; l++) {
        CHECK(engine_level(l).depth >= engine_level(l - 1).depth);
        CHECK(engine_level(l).random_pct <= engine_level(l - 1).random_pct);
    }
    CHECK(engine_level(8).random_pct == 0 && engine_level(7).random_pct == 0);
}

static void test_random_move(void)
{
    unsigned seed = 7;
    char uci[6];
    cc_game_t *g = cc_new();
    for (int i = 0; i < 20; i++) {                       /* always legal */
        CHECK(engine_random_move("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", &seed, uci));
        cc_reset(g);
        CHECK(cc_move_uci(g, uci, NULL, 0));
    }
    cc_free(g);
    /* Checkmated: no move. Invalid FEN: no move. */
    CHECK(!engine_random_move("rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3", &seed, uci));
    CHECK(!engine_random_move("not a fen", &seed, uci));
    bool promoted = false;                                /* promotions come as queens */
    for (int i = 0; i < 50 && !promoted; i++) {
        CHECK(engine_random_move("8/P7/8/8/8/8/8/k6K w - - 0 1", &seed, uci));
        if (strncmp(uci, "a7a8", 4) == 0) promoted = strcmp(uci, "a7a8q") == 0;
    }
    CHECK(promoted);
}

/* ---- engine_job ------------------------------------------------------- */

static int g_calls;
static bool slow_fail;

static bool counting(const engine_provider_t *self, const char *fen, int depth,
                     engine_move_t *out, char *err, size_t err_len)
{
    (void)self; (void)fen;
    g_calls++;
    if (slow_fail) {
        struct timespec ts = { 0, 50 * 1000 * 1000 };
        nanosleep(&ts, NULL);
        snprintf(err, err_len, "down");
        return false;
    }
    memset(out, 0, sizeof(*out));
    snprintf(out->uci, sizeof(out->uci), "e2e4");
    out->depth = depth;
    return true;
}
static const engine_provider_t counter = { "counter", counting, NULL };

static engine_job_state_t wait_job(engine_move_t *m, char *err, size_t len)
{
    for (int i = 0; i < 500; i++) {
        engine_job_state_t st = engine_job_poll(m, err, len);
        if (st != ENGINE_JOB_THINKING) return st;
        struct timespec ts = { 0, 2 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    return ENGINE_JOB_THINKING;
}

static void test_job(void)
{
    static const char start[] = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    engine_move_t m;
    char err[96];
    engine_job_seed(1);

    CHECK(engine_job_poll(&m, err, sizeof(err)) == ENGINE_JOB_IDLE);
    CHECK(engine_job_start(&counter, start, 8));
    CHECK(wait_job(&m, err, sizeof(err)) == ENGINE_JOB_DONE);
    CHECK(strcmp(m.uci, "e2e4") == 0 && m.depth == 18);  /* level 8 asks depth 18 */
    CHECK(engine_job_poll(&m, err, sizeof(err)) == ENGINE_JOB_IDLE);   /* reported once */

    slow_fail = true;
    CHECK(engine_job_start(&counter, start, 8));
    CHECK(wait_job(&m, err, sizeof(err)) == ENGINE_JOB_FAILED);
    CHECK(strcmp(err, "down") == 0);

    CHECK(engine_job_start(&counter, start, 8));          /* cancelled: answer dropped */
    engine_job_cancel();
    struct timespec ts = { 0, 120 * 1000 * 1000 };
    nanosleep(&ts, NULL);
    CHECK(engine_job_poll(&m, err, sizeof(err)) == ENGINE_JOB_IDLE);
    slow_fail = false;

    /* Level 1 plays about half its moves at random, without asking the engine. */
    int asked_before = g_calls, n = 200;
    for (int i = 0; i < n; i++) {
        CHECK(engine_job_start(&counter, start, 1));
        CHECK(wait_job(&m, err, sizeof(err)) == ENGINE_JOB_DONE);
    }
    int asked = g_calls - asked_before;
    printf("level 1: %d of %d moves from the engine\n", asked, n);
    CHECK(asked > n * 30 / 100 && asked < n * 70 / 100);
}

int main(void)
{
    test_parse();
    test_parse_stockfish_online();
    test_fallback();
    test_levels();
    test_random_move();
    test_job();
    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all engine tests passed\n");
    return 0;
}
