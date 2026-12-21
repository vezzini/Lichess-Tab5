// Tests for src/chess_core (C API). Built by sim/CMakeLists.txt, run with ctest.
// Perft runs through the C API (targets + cc_move + cc_undo), so it also checks the
// castling-square translation, promotions and undo, not just the library.
#include "chess_core/chess_core.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;

#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)
#define CHECK_STR(a, b) do { const char *a_ = (a), *b_ = (b); \
    if (!a_ || strcmp(a_, b_) != 0) { \
        printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, a_ ? a_ : "(null)", b_); g_failures++; } } while (0)

static int sq(const char *s) { return CC_SQ(s[0] - 'a', s[1] - '1'); }

static bool own_piece(cc_piece_t p, cc_color_t side)
{
    if (p == CC_EMPTY) return false;
    return side == CC_WHITE ? p <= CC_WK : p >= CC_BP;
}

static uint64_t perft(cc_game_t *g, int depth)
{
    if (depth == 0) return 1;
    uint64_t nodes = 0;
    cc_color_t side = cc_side_to_move(g);
    for (int from = 0; from < 64; from++) {
        if (!own_piece(cc_piece_at(g, from), side)) continue;
        uint64_t targets = cc_legal_targets(g, from);
        for (int to = 0; to < 64; to++) {
            if (!(targets & (1ULL << to))) continue;
            if (cc_needs_promotion(g, from, to)) {
                for (cc_promo_t p = CC_PROMO_N; p <= CC_PROMO_Q; p++) {
                    if (!cc_move(g, from, to, p, NULL, 0)) { printf("promo move rejected\n"); g_failures++; continue; }
                    nodes += perft(g, depth - 1);
                    cc_undo(g);
                }
            } else {
                if (!cc_move(g, from, to, CC_PROMO_NONE, NULL, 0)) { printf("move rejected\n"); g_failures++; continue; }
                nodes += perft(g, depth - 1);
                cc_undo(g);
            }
        }
    }
    return nodes;
}

static void test_perft(void)
{
    /* Reference counts: https://www.chessprogramming.org/Perft_Results */
    static const struct { const char *name, *fen; int depth; uint64_t nodes; } cases[] = {
        { "start", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 4, 197281 },
        { "kiwipete", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 3, 97862 },
        { "position 3", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 4, 43238 },
        { "position 4", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 3, 9467 },
        { "position 5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379 },
    };
    cc_game_t *g = cc_new();
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK(cc_set_fen(g, cases[i].fen));
        char before[100], after[100];
        cc_get_fen(g, before, sizeof(before));
        uint64_t n = perft(g, cases[i].depth);
        cc_get_fen(g, after, sizeof(after));
        printf("perft %-10s depth %d: %" PRIu64 " (expected %" PRIu64 ")\n",
               cases[i].name, cases[i].depth, n, cases[i].nodes);
        CHECK(n == cases[i].nodes);
        CHECK_STR(after, before);   /* make/undo leaves the position unchanged */
    }
    cc_free(g);
}

static void test_start_and_basic_moves(void)
{
    cc_game_t *g = cc_new();
    char fen[100], san[CC_SAN_MAX];
    cc_get_fen(g, fen, sizeof(fen));
    CHECK_STR(fen, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    CHECK(cc_piece_at(g, sq("e1")) == CC_WK);
    CHECK(cc_piece_at(g, sq("d8")) == CC_BQ);
    CHECK(cc_piece_at(g, sq("e4")) == CC_EMPTY);
    CHECK(cc_side_to_move(g) == CC_WHITE);
    CHECK(cc_legal_targets(g, sq("e2")) == ((1ULL << sq("e3")) | (1ULL << sq("e4"))));
    CHECK(cc_legal_targets(g, sq("e1")) == 0);
    CHECK(cc_legal_targets(g, sq("e7")) == 0);          /* not black's turn */
    CHECK(!cc_move(g, sq("e2"), sq("e5"), CC_PROMO_NONE, san, sizeof(san)));
    CHECK(!cc_move_uci(g, "e7e5", NULL, 0));
    CHECK(!cc_move_uci(g, "z9e4", NULL, 0));
    CHECK(!cc_move_uci(g, "e2e4x", NULL, 0));
    CHECK(cc_ply_count(g) == 0);
    CHECK(!cc_undo(g));
    CHECK(cc_move(g, sq("g1"), sq("f3"), CC_PROMO_NONE, san, sizeof(san)));
    CHECK_STR(san, "Nf3");
    int from, to;
    CHECK(cc_last_move(g, &from, &to) && from == sq("g1") && to == sq("f3"));
    CHECK(cc_side_to_move(g) == CC_BLACK);
    CHECK(cc_status(g) == CC_ONGOING);
    CHECK_STR(cc_result(g), "*");
    cc_free(g);
}

static void test_scholars_mate_and_pgn(void)
{
    cc_game_t *g = cc_new();
    const char *uci[] = { "e2e4", "e7e5", "f1c4", "b8c6", "d1h5", "g8f6", "h5f7" };
    const char *expect[] = { "e4", "e5", "Bc4", "Nc6", "Qh5", "Nf6", "Qxf7#" };
    char san[CC_SAN_MAX];
    for (int i = 0; i < 7; i++) {
        CHECK(cc_move_uci(g, uci[i], san, sizeof(san)));
        CHECK_STR(san, expect[i]);
    }
    CHECK(cc_status(g) == CC_CHECKMATE);
    CHECK(cc_in_check(g));
    CHECK_STR(cc_result(g), "1-0");
    CHECK_STR(cc_status_text(cc_status(g)), "Checkmate");
    CHECK_STR(cc_san_at(g, 6), "Qxf7#");
    CHECK(cc_san_at(g, 7) == NULL);
    CHECK(cc_move_number_of(g, 0) == 1 && cc_move_number_of(g, 1) == 1 && cc_move_number_of(g, 6) == 4);

    cc_pgn_tags_t tags = { .event = "Hot-seat", .site = "Tab5", .date = "2026.12.19",
                           .white = "Alice", .black = "Bob \"B\"" };
    char pgn[1024];
    size_t n = cc_export_pgn(g, &tags, pgn, sizeof(pgn));
    const char *want =
        "[Event \"Hot-seat\"]\n[Site \"Tab5\"]\n[Date \"2026.12.19\"]\n[Round \"?\"]\n"
        "[White \"Alice\"]\n[Black \"Bob \\\"B\\\"\"]\n[Result \"1-0\"]\n\n"
        "1. e4 e5 2. Bc4 Nc6 3. Qh5 Nf6 4. Qxf7# 1-0\n";
    CHECK_STR(pgn, want);
    CHECK(n == strlen(want));

    char small[16];
    CHECK(cc_export_pgn(g, NULL, small, sizeof(small)) > sizeof(small));   /* reports full length */
    CHECK(strlen(small) == sizeof(small) - 1);                            /* truncated, terminated */

    /* A result set by the caller (a game decided off the board) wins. */
    CHECK(cc_undo(g));
    tags.result = "0-1";
    cc_export_pgn(g, &tags, pgn, sizeof(pgn));
    CHECK(strstr(pgn, "[Result \"0-1\"]") != NULL);
    CHECK(strstr(pgn, "3. Qh5 Nf6 0-1\n") != NULL);
    CHECK(cc_move_uci(g, "h5f7", NULL, 0));

    /* Undo out of mate. */
    CHECK(cc_undo(g));
    CHECK(cc_status(g) == CC_ONGOING);
    CHECK(cc_ply_count(g) == 6);
    cc_free(g);
}

static void test_castling(void)
{
    cc_game_t *g = cc_new();
    CHECK(cc_set_fen(g, "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1"));
    uint64_t t = cc_legal_targets(g, sq("e1"));
    CHECK(t & (1ULL << sq("g1")));          /* castling shown on the king's target */
    CHECK(t & (1ULL << sq("c1")));
    char san[CC_SAN_MAX], uci[6];
    CHECK(cc_move(g, sq("e1"), sq("g1"), CC_PROMO_NONE, san, sizeof(san)));
    CHECK_STR(san, "O-O");
    CHECK(cc_piece_at(g, sq("g1")) == CC_WK && cc_piece_at(g, sq("f1")) == CC_WR);
    CHECK(cc_piece_at(g, sq("h1")) == CC_EMPTY);
    int from, to;
    CHECK(cc_last_move(g, &from, &to) && from == sq("e1") && to == sq("g1"));
    CHECK(cc_uci_at(g, 0, uci, sizeof(uci)));
    CHECK_STR(uci, "e1g1");
    CHECK(cc_move_uci(g, "e8c8", san, sizeof(san)));   /* lichess-style UCI castling */
    CHECK_STR(san, "O-O-O");
    CHECK(cc_piece_at(g, sq("c8")) == CC_BK && cc_piece_at(g, sq("d8")) == CC_BR);
    CHECK(cc_last_move(g, &from, &to) && from == sq("e8") && to == sq("c8"));
    CHECK(cc_uci_at(g, 1, uci, sizeof(uci)));
    CHECK_STR(uci, "e8c8");
    CHECK(cc_undo(g) && cc_undo(g));
    char fen[100];
    cc_get_fen(g, fen, sizeof(fen));
    CHECK_STR(fen, "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    cc_free(g);
}

static void test_promotion_and_en_passant(void)
{
    cc_game_t *g = cc_new();
    CHECK(cc_set_fen(g, "8/4P3/8/8/8/8/k7/4K3 w - - 0 1"));
    CHECK(cc_needs_promotion(g, sq("e7"), sq("e8")));
    CHECK(!cc_needs_promotion(g, sq("e1"), sq("e2")));
    CHECK(!cc_move(g, sq("e7"), sq("e8"), CC_PROMO_NONE, NULL, 0));   /* piece required */
    char san[CC_SAN_MAX], uci[6];
    CHECK(cc_move(g, sq("e7"), sq("e8"), CC_PROMO_N, san, sizeof(san)));
    CHECK_STR(san, "e8=N");
    CHECK(cc_piece_at(g, sq("e8")) == CC_WN);
    CHECK(cc_uci_at(g, 0, uci, sizeof(uci)));
    CHECK_STR(uci, "e7e8n");
    CHECK(cc_undo(g));
    CHECK(cc_move_uci(g, "e7e8q", san, sizeof(san)));
    CHECK_STR(san, "e8=Q");
    CHECK(!cc_move(g, sq("a2"), sq("a3"), CC_PROMO_Q, NULL, 0));      /* no promo on normal moves */

    CHECK(cc_set_fen(g, "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 2"));
    CHECK(cc_legal_targets(g, sq("e5")) & (1ULL << sq("d6")));
    CHECK(cc_move(g, sq("e5"), sq("d6"), CC_PROMO_NONE, san, sizeof(san)));
    CHECK_STR(san, "exd6");
    CHECK(cc_piece_at(g, sq("d5")) == CC_EMPTY);
    cc_free(g);
}

static void test_draws_and_fen(void)
{
    cc_game_t *g = cc_new();
    CHECK(cc_set_fen(g, "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"));
    CHECK(cc_status(g) == CC_STALEMATE);
    CHECK_STR(cc_result(g), "1/2-1/2");
    CHECK(cc_set_fen(g, "8/8/4k3/8/8/4K3/8/8 w - - 0 1"));
    CHECK(cc_status(g) == CC_INSUFFICIENT);
    CHECK(cc_set_fen(g, "8/8/4k3/8/8/4K3/4R3/8 w - - 100 80"));
    CHECK(cc_status(g) == CC_FIFTY_MOVES);

    cc_reset(g);
    const char *shuffle[] = { "g1f3", "g8f6", "f3g1", "f6g8", "g1f3", "g8f6", "f3g1", "f6g8" };
    for (int i = 0; i < 8; i++) CHECK(cc_move_uci(g, shuffle[i], NULL, 0));
    CHECK(cc_status(g) == CC_THREEFOLD);

    char fen[100];
    cc_get_fen(g, fen, sizeof(fen));
    CHECK(!cc_set_fen(g, "not a fen"));
    CHECK(!cc_set_fen(g, NULL));
    char fen2[100];
    cc_get_fen(g, fen2, sizeof(fen2));
    CHECK_STR(fen2, fen);                    /* invalid FEN leaves the game unchanged */
    CHECK(cc_ply_count(g) == 8);
    CHECK(cc_piece_at(g, -1) == CC_EMPTY && cc_piece_at(g, 64) == CC_EMPTY);
    CHECK(cc_legal_targets(g, 99) == 0);
    cc_free(g);
}

static void test_pgn_from_fen_black_to_move(void)
{
    cc_game_t *g = cc_new();
    CHECK(cc_set_fen(g, "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3"));
    CHECK(cc_move_uci(g, "f1b5", NULL, 0));
    CHECK(cc_set_fen(g, "r1bqkbnr/pppp1ppp/2n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3"));
    CHECK(cc_ply_count(g) == 0);
    CHECK(cc_move_uci(g, "a7a6", NULL, 0));
    CHECK(cc_move_uci(g, "b5a4", NULL, 0));
    CHECK(cc_move_number_of(g, 0) == 3 && cc_move_number_of(g, 1) == 4);
    char pgn[1024];
    cc_export_pgn(g, NULL, pgn, sizeof(pgn));
    CHECK(strstr(pgn, "[SetUp \"1\"]\n[FEN \"r1bqkbnr/pppp1ppp/2n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3\"]\n") != NULL);
    CHECK(strstr(pgn, "\n\n3... a6 4. Ba4 *\n") != NULL);
    cc_free(g);
}

static void test_pgn_line_wrap(void)
{
    cc_game_t *g = cc_new();
    /* A 30-ply Ruy Lopez: long enough to need two lines, with castling and disambiguation (Nbd7). */
    const char *uci[] = { "e2e4","e7e5","g1f3","b8c6","f1b5","a7a6","b5a4","g8f6","e1g1","f8e7",
                          "f1e1","b7b5","a4b3","d7d6","c2c3","e8g8","h2h3","c6b8","d2d4","b8d7",
                          "c3c4","c7c6","c4b5","a6b5","b1c3","c8b7","c1g5","b5b4","c3b1","h7h6" };
    for (size_t i = 0; i < sizeof(uci) / sizeof(uci[0]); i++) CHECK(cc_move_uci(g, uci[i], NULL, 0));
    char pgn[2048];
    cc_export_pgn(g, NULL, pgn, sizeof(pgn));
    const char *body = strstr(pgn, "\n\n") + 2;
    int col = 0, max_col = 0, lines = 0;
    for (const char *p = body; *p; p++) {
        if (*p == '\n') { if (col > max_col) max_col = col; col = 0; lines++; } else col++;
    }
    CHECK(max_col <= 80);
    CHECK(lines >= 2);
    char flat[2048];
    size_t k = 0;
    for (const char *p = body; *p && k < sizeof(flat) - 1; p++) flat[k++] = (*p == '\n') ? ' ' : *p;
    flat[k] = '\0';
    CHECK_STR(flat, "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7 6. Re1 b5 7. Bb3 d6 "
                    "8. c3 O-O 9. h3 Nb8 10. d4 Nbd7 11. c4 c6 12. cxb5 axb5 13. Nc3 Bb7 "
                    "14. Bg5 b4 15. Nb1 h6 * ");
    cc_free(g);
}

static void test_san_moves(void)
{
    cc_game_t *g = cc_new();
    char san[CC_SAN_MAX];
    CHECK(cc_move_san(g, "e4", san, sizeof(san)) && strcmp(san, "e4") == 0);
    CHECK(cc_move_san(g, "e5!", NULL, 0));                 /* annotations are ignored */
    CHECK(cc_move_san(g, "Nf3", NULL, 0) && cc_move_san(g, "Nc6", NULL, 0));
    CHECK(cc_move_san(g, "Bc4", NULL, 0) && cc_move_san(g, "Nf6?!", NULL, 0));
    CHECK(cc_move_san(g, "0-0", san, sizeof(san)) && strcmp(san, "O-O") == 0);   /* zeros too */
    CHECK(!cc_move_san(g, "Qd4", NULL, 0));                /* no queen gets there */
    CHECK(!cc_move_san(g, "e9", NULL, 0) && !cc_move_san(g, "", NULL, 0) && !cc_move_san(g, "xyz", NULL, 0));
    CHECK(cc_ply_count(g) == 7);
    cc_free(g);
}

static void test_pgn_import(void)
{
    cc_game_t *g = cc_new(), *back = cc_new();
    cc_pgn_info_t info;
    char err[96];

    /* A saved game reads back to the same moves and tags. */
    const char *uci[] = { "e2e4","e7e5","g1f3","b8c6","f1b5","a7a6","b5a4","g8f6","e1g1","f8e7" };
    for (size_t i = 0; i < sizeof(uci) / sizeof(uci[0]); i++) CHECK(cc_move_uci(g, uci[i], NULL, 0));
    cc_pgn_tags_t tags = { "Casual", "Lichess-Tab5", "2026.12.20", "-", "vezzini", "lichess AI level 3", "1-0" };
    char pgn[2048];
    cc_export_pgn(g, &tags, pgn, sizeof(pgn));
    CHECK(cc_import_pgn(back, pgn, &info, err, sizeof(err)));
    CHECK(cc_ply_count(back) == 10 && strcmp(cc_san_at(back, 8), "O-O") == 0);
    CHECK(strcmp(info.white, "vezzini") == 0 && strcmp(info.black, "lichess AI level 3") == 0);
    CHECK(strcmp(info.result, "1-0") == 0 && strcmp(info.date, "2026.12.20") == 0 && strcmp(info.event, "Casual") == 0);

    /* From a FEN, black to move. */
    CHECK(cc_set_fen(g, "r1bqkbnr/pppp1ppp/2n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3"));
    CHECK(cc_move_uci(g, "a7a6", NULL, 0) && cc_move_uci(g, "b5a4", NULL, 0));
    cc_export_pgn(g, NULL, pgn, sizeof(pgn));
    CHECK(cc_import_pgn(back, pgn, NULL, err, sizeof(err)));
    CHECK(cc_ply_count(back) == 2 && cc_move_number_of(back, 0) == 3 && cc_side_to_move(back) == CC_BLACK);

    /* Written by hand: comments, variations, NAGs, "12.e4", escapes; only the first game. */
    CHECK(cc_import_pgn(back,
        "[Event \"A \\\"quoted\\\" one\"]\n[White \"W\"]\n\n"
        "1.e4 {best by test} e5 2. Nf3 $1 (2. f4 exf4) Nc6 ; a comment\n"
        "3. Bb5 a6 1/2-1/2\n\n[Event \"next\"]\n\n1. d4 *\n", &info, err, sizeof(err)));
    CHECK(cc_ply_count(back) == 6 && strcmp(cc_san_at(back, 4), "Bb5") == 0);
    CHECK(strcmp(info.event, "A \"quoted\" one") == 0 && strcmp(info.black, "") == 0);

    /* A bad move: the moves up to it, and why. */
    CHECK(!cc_import_pgn(back, "1. e4 e5 2. Ke3 *", NULL, err, sizeof(err)));
    CHECK(cc_ply_count(back) == 2 && strcmp(err, "move 2: \"Ke3\" is not a legal move") == 0);
    CHECK(!cc_import_pgn(back, "[FEN \"not a fen\"]\n\n*", NULL, err, sizeof(err)));
    CHECK(strcmp(err, "the FEN tag is not valid") == 0);
    cc_free(g);
    cc_free(back);
}

int main(void)
{
    test_start_and_basic_moves();
    test_san_moves();
    test_pgn_import();
    test_scholars_mate_and_pgn();
    test_castling();
    test_promotion_and_en_passant();
    test_draws_and_fen();
    test_pgn_from_fen_black_to_move();
    test_pgn_line_wrap();
    test_perft();
    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all chess_core tests passed\n");
    return 0;
}
