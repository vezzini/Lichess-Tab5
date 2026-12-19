// Headless test of the hot-seat screen (src/ui/app_ui.c): moves are played by
// tapping the board, the panel and dialog buttons are tapped like a finger
// would. Saved games go to a temporary TAB5_DATA_DIR and are read back. Games
// against the computer use a scripted engine on the real background thread.
// With APP_UI_TEST_SHOTS=<dir>, also writes PPM screenshots for review.
#include "app_ui.h"
#include "app_ui_internal.h"
#include "games/game_store.h"
#include "hal/storage.h"
#include "engine/engine_job.h"
#include "lv_test_harness.h"
#include <string.h>
#include <time.h>

static const app_ui_handles_t *ui;

static lv_point_t centre_of(const char *s)
{
    int32_t x, y;
    board_view_square_pos(ui->board, CC_SQ(s[0] - 'a', s[1] - '1'), &x, &y);
    lv_area_t a;
    lv_obj_get_coords(board_view_obj(ui->board), &a);
    lv_point_t p = { a.x1 + x + BOARD_VIEW_SQ_PX / 2, a.y1 + y + BOARD_VIEW_SQ_PX / 2 };
    return p;
}

/* Play moves given as "e2e4 e7e5 ..." by tapping from- and to-square. */
static void play(const char *moves)
{
    char sq[3] = { 0 };
    for (const char *m = moves; *m; ) {
        while (*m == ' ') m++;
        if (!*m) break;
        sq[0] = m[0]; sq[1] = m[1];
        tap_point(centre_of(sq));
        sq[0] = m[2]; sq[1] = m[3];
        tap_point(centre_of(sq));
        m += 4;
    }
}

static int rows(void) { return (int)lv_obj_get_child_count(ui->moves); }
static const char *status(void) { return lv_label_get_text(ui->status); }
static bool disabled(lv_obj_t *o) { return lv_obj_has_state(o, LV_STATE_DISABLED); }
static bool cell_is(int row, int col, const char *text)
{
    const char *t = app_ui_move_cell(row, col);
    return t && strcmp(t, text) == 0;
}

#define shot(name) shot("APP_UI_TEST_SHOTS", name)

/* Contents of a saved game, "" if missing. */
static const char *saved(const char *name)
{
    static char buf[4096];
    char path[512];
    game_store_path(name, path, sizeof(path));
    buf[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        buf[n] = '\0';
        fclose(f);
    }
    return buf;
}
static bool saved_label_is(const char *text) { return strcmp(lv_label_get_text(ui->saved), text) == 0; }
static bool hidden(lv_obj_t *o) { return lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); }

/* ---- scripted engine ---------------------------------------------------- */

static const char *const *g_script;   /* replies in order */
static int g_next, g_calls;
static bool g_fail;

static bool scripted_best_move(const engine_provider_t *self, const char *fen, int depth,
                               engine_move_t *out, char *err, size_t err_len)
{
    (void)self; (void)fen; (void)depth;
    g_calls++;
    struct timespec ts = { 0, 300 * 1000 * 1000 };  /* like a network round trip */
    nanosleep(&ts, NULL);
    memset(out, 0, sizeof(*out));
    if (g_fail || !g_script || !g_script[g_next]) {
        snprintf(err, err_len, "test engine down");
        return false;
    }
    snprintf(out->uci, sizeof(out->uci), "%s", g_script[g_next++]);
    return true;
}
static const engine_provider_t scripted = { "scripted", scripted_best_move, NULL };

static void script(const char *const *moves) { g_script = moves; g_next = 0; g_fail = false; }

/* Let the engine thread answer and the 100 ms poll timer pick it up. */
static void wait_engine(void)
{
    struct timespec ts = { 0, 5 * 1000 * 1000 };       /* the engine thread runs in real time */
    for (int i = 0; i < 1000 && app_ui_engine_thinking(); i++) {
        nanosleep(&ts, NULL);
        run(20);
    }
    run(20);
}

/* Open New, choose, Start. opponent 0 = friend, 1 = computer; color 0..2 = white, random, black. */
static void new_game(int opponent, int color, int level)
{
    tap_obj(ui->new_game);
    CHECK(ui->dialog != NULL);
    if (!ui->dialog) return;
    tap_obj(ui->opponent[opponent]);
    if (opponent == 1) {
        tap_obj(ui->color[color]);
        tap_obj(ui->level[level - 1]);
    }
    tap_obj(ui->start);
    run(50);
    CHECK(ui->dialog == NULL);
}

static void test_start(void)
{
    CHECK(strcmp(status(), "White to move") == 0);
    CHECK(rows() == 0);
    CHECK(disabled(ui->undo) && !disabled(ui->new_game) && !disabled(ui->flip));
    CHECK(hidden(ui->retry));
}

static void test_moves_and_undo(void)
{
    play("e2e4 e7e5 g1f3");
    CHECK(cc_ply_count(ui->game) == 3);
    CHECK(rows() == 2);
    CHECK(cell_is(0, 0, "1.") && cell_is(0, 1, "e4") && cell_is(0, 2, "e5"));
    CHECK(cell_is(1, 0, "2.") && cell_is(1, 1, "Nf3") && cell_is(1, 2, ""));
    CHECK(strcmp(status(), "Black to move") == 0);
    CHECK(!disabled(ui->undo));
    shot("01_moves");

    tap_obj(ui->undo);
    CHECK(cc_ply_count(ui->game) == 2);
    CHECK(rows() == 1 && cell_is(0, 2, "e5"));
    CHECK(strcmp(status(), "White to move") == 0);
    tap_obj(ui->undo);
    CHECK(rows() == 1 && cell_is(0, 1, "e4") && cell_is(0, 2, ""));
    tap_obj(ui->undo);
    CHECK(rows() == 0 && disabled(ui->undo));
    tap_obj(ui->undo);                                  /* disabled: nothing */
    CHECK(cc_ply_count(ui->game) == 0);
}

static void test_checkmate(void)
{
    play("f2f3 e7e5 g2g4 d8h4");                        /* fool's mate */
    CHECK(cc_status(ui->game) == CC_CHECKMATE);
    CHECK(strcmp(status(), "Checkmate: Black wins\n0-1") == 0);
    CHECK(cell_is(1, 2, "Qh4#"));
    CHECK(strcmp(app_ui_game_file(), "game-0001.pgn") == 0);   /* saved at game over */
    CHECK(strstr(saved("game-0001.pgn"), "[Result \"0-1\"]") != NULL);
    CHECK(strstr(saved("game-0001.pgn"), "\n1. f3 e5 2. g4 Qh4# 0-1\n") != NULL);
    CHECK(saved_label_is("Saved as game-0001.pgn"));
    shot("02_checkmate");

    tap_point(centre_of("a2"));                         /* board is locked */
    CHECK(board_view_selected(ui->board) == -1);

    tap_obj(ui->undo);                                  /* take the mate back */
    CHECK(cc_status(ui->game) == CC_ONGOING && cc_ply_count(ui->game) == 3);
    play("d8g5");
    CHECK(cell_is(1, 2, "Qg5"));
    CHECK(strcmp(status(), "White to move") == 0);
    CHECK(strcmp(app_ui_game_file(), "game-0001.pgn") == 0);   /* same game, same file */
}

static void test_new_game_dialog(void)
{
    CHECK(cc_ply_count(ui->game) > 0);
    tap_obj(ui->new_game);
    CHECK(ui->dialog != NULL);
    tap_obj(ui->opponent[0]);                           /* friend: no colour or level */
    CHECK(disabled(ui->color[0]) && disabled(ui->level[0]));
    tap_obj(ui->opponent[1]);
    CHECK(!disabled(ui->color[0]) && !disabled(ui->level[0]));
    run(500);                                           /* let the theme's fade finish */
    shot("03_new_game_dialog");

    tap_point(centre_of("a2"));                         /* modal: the board is covered */
    CHECK(board_view_selected(ui->board) == -1);

    tap_obj(ui->cancel);
    run(50);
    CHECK(ui->dialog == NULL);
    CHECK(cc_ply_count(ui->game) == 4);

    new_game(0, 0, 1);                                  /* another game with a friend */
    CHECK(cc_ply_count(ui->game) == 0 && rows() == 0);
    CHECK(strcmp(status(), "White to move") == 0);
    /* The game went on after the undo: its file now holds the unfinished game. */
    CHECK(strstr(saved("game-0001.pgn"), "\n1. f3 e5 2. g4 Qg5 *\n") != NULL);
    CHECK(strstr(saved("game-0001.pgn"), "[Result \"*\"]") != NULL);
    CHECK(strstr(saved("game-0001.pgn"), "[White \"White\"]\n[Black \"Black\"]") != NULL);
    CHECK(app_ui_game_file()[0] == '\0');
    CHECK(saved_label_is("Saved as game-0001.pgn"));
}

static void test_draw_then_new_game(void)
{
    play("g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1 f6g8");    /* start position a third time */
    CHECK(cc_status(ui->game) == CC_THREEFOLD);
    CHECK(strcmp(status(), "Draw: threefold repetition\n1/2-1/2") == 0);
    CHECK(rows() == 4 && cell_is(3, 0, "4.") && cell_is(3, 2, "Ng8"));
    CHECK(strcmp(app_ui_game_file(), "game-0002.pgn") == 0);
    CHECK(strstr(saved("game-0002.pgn"), "4. Ng1 Ng8 1/2-1/2\n") != NULL);
    shot("04_draw");

    new_game(0, 0, 1);
    CHECK(cc_ply_count(ui->game) == 0 && rows() == 0);
}

static void test_long_game_scrolls(void)
{
    /* 20 full moves without a repetition: the list scrolls to the last one. */
    play("b1c3 b8c6 c3b5 c6b4 b5a3 b4a6 g1f3 g8f6 f3d4 f6d5 d4b5 d5b4 "
         "a3c4 a6c5 b5a3 b4a6 c4e5 c5e4 e5d3 e4d6 d3f4 d6f5 a3c4 a6c5 "
         "c4e5 c5e6 e5g4 e6g5 g4h6 g5h3 f4d5 f5d6 d5b6 d6b5 b6a8 b5a3 "
         "h6f7 h3f2 f7d8 f2d1");
    CHECK(cc_ply_count(ui->game) == 40);
    CHECK(rows() == 20 && cell_is(19, 0, "20.") && cell_is(19, 2, "Nxd1"));
    lv_obj_t *last = lv_obj_get_child(ui->moves, 19);
    lv_area_t list, row;
    lv_obj_get_coords(ui->moves, &list);
    lv_obj_get_coords(last, &row);
    CHECK(row.y1 >= list.y1 && row.y2 <= list.y2);      /* last move in view */
    CHECK(lv_obj_get_scroll_y(ui->moves) > 0);
    shot("05_long_game");
}

static void test_vs_computer(void)
{
    static const char *const replies[] = { "e7e5", "b8c6", NULL };
    script(replies);
    app_ui_set_engine(&scripted);
    new_game(1, 0, 8);                                  /* you play white, level 8 */
    CHECK(!board_view_flipped(ui->board));
    CHECK(strcmp(status(), "Your move (vs level 8)") == 0);

    play("e2e4");
    CHECK(app_ui_engine_thinking());
    CHECK(strcmp(status(), "Computer (level 8) is thinking...") == 0);
    tap_point(centre_of("d2"));                         /* the board waits for the engine */
    CHECK(board_view_selected(ui->board) == -1);
    shot("06_thinking");
    wait_engine();
    CHECK(cc_ply_count(ui->game) == 2 && cell_is(0, 2, "e5"));
    CHECK(strcmp(status(), "Your move (vs level 8)") == 0);

    play("g1f3");
    wait_engine();
    CHECK(cc_ply_count(ui->game) == 4 && cell_is(1, 2, "Nc6"));

    tap_obj(ui->undo);                                  /* takes back Nf3 and Nc6 */
    CHECK(cc_ply_count(ui->game) == 2 && !app_ui_engine_thinking());
    CHECK(strcmp(status(), "Your move (vs level 8)") == 0);

    g_fail = true;                                      /* the engine goes down */
    play("d2d4");
    wait_engine();
    CHECK(cc_ply_count(ui->game) == 3);
    CHECK(strcmp(status(), "Engine error: test engine down") == 0);
    CHECK(!hidden(ui->retry));
    tap_point(centre_of("a2"));                         /* still the computer's turn */
    CHECK(board_view_selected(ui->board) == -1);
    shot("07_engine_error");

    static const char *const later[] = { "e5d4", NULL };
    script(later);                                      /* back up: Retry */
    tap_obj(ui->retry);
    wait_engine();
    CHECK(cc_ply_count(ui->game) == 4 && cell_is(1, 2, "exd4"));
    CHECK(hidden(ui->retry));

    static const char *const bad[] = { "a1a8", NULL };  /* an illegal reply is an error */
    script(bad);
    play("d1d4");
    wait_engine();
    CHECK(cc_ply_count(ui->game) == 5);
    CHECK(strstr(status(), "illegal move (a1a8)") != NULL);
}

static void test_computer_plays_white(void)
{
    static const char *const replies[] = { "d2d4", "c2c4", NULL };
    script(replies);
    new_game(1, 2, 7);                                  /* you play black (levels 7, 8: no random moves) */
    CHECK(strstr(saved("game-0004.pgn"), "[White \"Player\"]\n[Black \"Computer level 8 (scripted)\"]") != NULL);
    CHECK(board_view_flipped(ui->board));               /* black at the bottom */
    wait_engine();                                      /* the computer opens */
    CHECK(cc_ply_count(ui->game) == 1 && cell_is(0, 1, "d4"));
    CHECK(disabled(ui->undo));                          /* no move of yours to take back */
    play("g8f6");
    wait_engine();
    CHECK(cc_ply_count(ui->game) == 3 && cell_is(1, 1, "c4"));
    CHECK(!disabled(ui->undo));
    tap_obj(ui->undo);
    CHECK(cc_ply_count(ui->game) == 1);                 /* back to after 1. d4 */
    CHECK(strcmp(status(), "Your move (vs level 7)") == 0);
}

int main(void)
{
    char dir[] = "/tmp/app_ui_test.XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("TAB5_DATA_DIR", dir, 1);
    CHECK(hal_storage_init());

    engine_job_seed(1);
    harness_init();
    app_ui_create("Test");
    ui = app_ui_handles();
    run(50);

    test_start();
    test_moves_and_undo();
    test_checkmate();
    test_new_game_dialog();
    test_draw_then_new_game();
    test_long_game_scrolls();
    test_vs_computer();
    test_computer_plays_white();

    char cmd[600];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0) printf("could not remove %s\n", dir);

    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all app_ui tests passed\n");
    return 0;
}
