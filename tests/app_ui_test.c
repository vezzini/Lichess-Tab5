// Headless test of the hot-seat screen (src/ui/app_ui.c): moves are played by
// tapping the board, the panel buttons are tapped like a finger would. Saved
// games go to a temporary TAB5_DATA_DIR and are read back.
// With APP_UI_TEST_SHOTS=<dir>, also writes PPM screenshots for review.
#include "app_ui.h"
#include "app_ui_internal.h"
#include "games/game_store.h"
#include "hal/storage.h"
#include "lv_test_harness.h"
#include <string.h>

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

static void test_start(void)
{
    CHECK(strcmp(status(), "White to move") == 0);
    CHECK(rows() == 0);
    CHECK(disabled(ui->undo) && disabled(ui->new_game) && !disabled(ui->flip));
}

static void test_moves_and_undo(void)
{
    play("e2e4 e7e5 g1f3");
    CHECK(cc_ply_count(ui->game) == 3);
    CHECK(rows() == 2);
    CHECK(cell_is(0, 0, "1.") && cell_is(0, 1, "e4") && cell_is(0, 2, "e5"));
    CHECK(cell_is(1, 0, "2.") && cell_is(1, 1, "Nf3") && cell_is(1, 2, ""));
    CHECK(strcmp(status(), "Black to move") == 0);
    CHECK(!disabled(ui->undo) && !disabled(ui->new_game));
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

static void test_new_game_confirm(void)
{
    CHECK(cc_ply_count(ui->game) > 0);
    tap_obj(ui->new_game);
    CHECK(ui->confirm != NULL);
    shot("03_confirm");
    lv_obj_t *footer = lv_msgbox_get_footer(ui->confirm);

    tap_point(centre_of("a2"));                         /* modal: the board is covered */
    CHECK(board_view_selected(ui->board) == -1);

    tap_obj(lv_obj_get_child(footer, 0));               /* Cancel */
    run(50);
    CHECK(ui->confirm == NULL);
    CHECK(cc_ply_count(ui->game) == 4);

    tap_obj(ui->new_game);
    CHECK(ui->confirm != NULL);
    tap_obj(lv_obj_get_child(lv_msgbox_get_footer(ui->confirm), 1));   /* New game */
    run(50);
    CHECK(ui->confirm == NULL);
    CHECK(cc_ply_count(ui->game) == 0 && rows() == 0);
    CHECK(strcmp(status(), "White to move") == 0);
    /* The game went on after the undo: its file now holds the unfinished game. */
    CHECK(strstr(saved("game-0001.pgn"), "\n1. f3 e5 2. g4 Qg5 *\n") != NULL);
    CHECK(strstr(saved("game-0001.pgn"), "[Result \"*\"]") != NULL);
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

    tap_obj(ui->new_game);                              /* game over: no question */
    CHECK(ui->confirm == NULL);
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

int main(void)
{
    char dir[] = "/tmp/app_ui_test.XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("TAB5_DATA_DIR", dir, 1);
    CHECK(hal_storage_init());

    harness_init();
    app_ui_create("Test");
    ui = app_ui_handles();
    run(50);

    test_start();
    test_moves_and_undo();
    test_checkmate();
    test_new_game_confirm();
    test_draw_then_new_game();
    test_long_game_scrolls();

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
