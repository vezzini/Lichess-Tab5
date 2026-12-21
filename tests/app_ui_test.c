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
#include "fake_http.h"
#include "lichess/lichess_session.h"
#include "lichess/lichess_tv.h"
#include "engine/engine_eval.h"
#include "setup/token_setup.h"
#include "setup/wifi_setup.h"
#include "lv_test_harness.h"
#include "hal_audio_sim.h"
#include "update/update.h"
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
    if (opponent >= 1) {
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

/* ---- lichess ------------------------------------------------------------ */

#define TOKEN "lip_FakeToken0123456789"
#define LG_FULL(moves) \
    "{\"id\":\"AbCd1234\",\"speed\":\"blitz\",\"rated\":false,\"type\":\"gameFull\"," \
    "\"clock\":{\"initial\":300000,\"increment\":3000}," \
    "\"white\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\",\"rating\":1500}," \
    "\"black\":{\"aiLevel\":3},\"initialFen\":\"startpos\"," \
    "\"state\":{\"type\":\"gameState\",\"moves\":\"" moves "\",\"wtime\":300000,\"btime\":300000," \
    "\"winc\":3000,\"binc\":3000,\"status\":\"started\"}}"
#define LG_STATE(moves, wtime, btime, status, extra) \
    "{\"type\":\"gameState\",\"moves\":\"" moves "\",\"wtime\":" #wtime ",\"btime\":" #btime "," \
    "\"winc\":3000,\"binc\":3000,\"status\":\"" status "\"" extra "}"

static bool status_is(const char *t) { return strcmp(status(), t) == 0; }
static const char *g_want;
static bool status_is_wanted(void) { return status_is(g_want); }
static bool requested_wanted(void) { return fake_http_find(g_want) != NULL; }

/* Run LVGL (fake clock) while the session threads work in real time. */
static bool wait_until(bool (*cond)(void))
{
    struct timespec ts = { 0, 5 * 1000 * 1000 };
    for (int i = 0; i < 600; i++) {
        if (cond()) return true;
        nanosleep(&ts, NULL);
        run(20);
    }
    return cond();
}
static bool wait_status(const char *t) { g_want = t; return wait_until(status_is_wanted); }
static bool wait_request(const char *url_part) { g_want = url_part; return wait_until(requested_wanted); }
static const char *clock_text(int i) { return lv_label_get_text(ui->clock_time[i]); }
static const char *button_text(lv_obj_t *b) { return lv_label_get_text(lv_obj_get_child(b, 0)); }

static void test_lichess_needs_sign_in(void)
{
    tap_obj(ui->new_game);
    CHECK(disabled(ui->opponent[2]));                   /* no account yet */
    CHECK(disabled(ui->clock[0]));                      /* clocks are for lichess games */
    tap_obj(ui->cancel);
    run(50);
}

static void sign_in(void)
{
    lichess_account_t acc;
    char err[96];
    fake_http_reset();
    lichess_set_token(TOKEN);
    fake_http_reply(200, "{\"" TOKEN "\":{\"scopes\":\"board:play,challenge:write\",\"userId\":\"tab5tester\"}}");
    fake_http_reply(200, "{\"id\":\"tab5tester\",\"username\":\"Tab5Tester\"}");
    CHECK(lichess_sign_in(&acc, err, sizeof(err)));
}

static void open_menu(void);

static void test_vs_lichess(void)
{
    sign_in();
    fake_http_reset();
    fake_http_reply_for("/challenge/ai", 201, "{\"id\":\"AbCd1234\"}");
    fake_http_live_open("/stream/AbCd1234");
    fake_http_reply_for("/move/e2e4", 200, "{\"ok\":true}");
    fake_http_reply_for("/move/g1f3", 400, "{\"error\":\"Not your turn, or game already over\"}");
    fake_http_reply_for("/draw/yes", 200, "{\"ok\":true}");
    fake_http_reply_for("/resign", 200, "{\"ok\":true}");

    tap_obj(ui->new_game);
    CHECK(!disabled(ui->opponent[2]));
    tap_obj(ui->opponent[2]);
    CHECK(!disabled(ui->color[0]) && !disabled(ui->level[0]) && !disabled(ui->clock[0]));
    tap_obj(ui->color[0]);
    tap_obj(ui->level[2]);
    tap_obj(ui->clock[0]);                              /* 5+3 */
    run(500);
    shot("08_lichess_dialog");
    tap_obj(ui->start);
    run(50);
    CHECK(ui->dialog == NULL);
    CHECK(!hidden(ui->clocks) && !hidden(ui->undo) && !hidden(ui->resign) && !hidden(ui->draw));
    CHECK(disabled(ui->undo) && hidden(ui->offer));
    CHECK(cc_ply_count(ui->game) == 0);

    CHECK(wait_status("Connecting to lichess..."));
    const fake_http_request_t *c = fake_http_find("/challenge/ai");
    CHECK(c && strcmp(c->body, "level=3&clock.limit=300&clock.increment=3&color=white") == 0);
    tap_point(centre_of("e2"));                         /* no game yet: the board waits */
    CHECK(board_view_selected(ui->board) == -1);

    fake_http_live_push(LG_FULL(""));
    CHECK(wait_status("Your move (vs lichess AI level 3)"));
    CHECK(strcmp(lv_label_get_text(ui->clock_name[0]), "Tab5Tester") == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_name[1]), "AI level 3") == 0);
    CHECK(strcmp(clock_text(0), "5:00") == 0 && strcmp(clock_text(1), "5:00") == 0);
    CHECK(strcmp(button_text(ui->resign), "Abort") == 0 && !disabled(ui->resign));
    CHECK(disabled(ui->draw));                          /* not before both sides moved */
    CHECK(!board_view_flipped(ui->board));
    open_menu();                                        /* the note on leaving the game fits */
    shot("36_menu_lichess");
    tap_obj(ui->menu_close);
    run(100);
    CHECK(ui->menu == NULL);

    play("e2e4");
    CHECK(status_is("Sending your move..."));
    CHECK(cc_ply_count(ui->game) == 1 && cell_is(0, 1, "e4"));
    tap_point(centre_of("d2"));                         /* one move at a time */
    CHECK(board_view_selected(ui->board) == -1);
    CHECK(wait_request("/move/e2e4"));
    CHECK(strcmp(fake_http_find("/move/")->url, "https://lichess.org/api/board/game/AbCd1234/move/e2e4") == 0);
    fake_http_live_push(LG_STATE("e2e4", 300000, 300000, "started", ""));
    CHECK(wait_status("lichess AI level 3 is thinking..."));
    fake_http_live_push(LG_STATE("e2e4 e7e5", 300000, 298000, "started", ""));
    CHECK(wait_status("Your move (vs lichess AI level 3)"));
    CHECK(cc_ply_count(ui->game) == 2 && cell_is(0, 2, "e5"));
    CHECK(strcmp(button_text(ui->resign), "Resign") == 0 && !disabled(ui->draw));
    run(2500);                                          /* white's clock runs */
    CHECK(strncmp(clock_text(0), "4:57", 4) == 0 || strncmp(clock_text(0), "4:56", 4) == 0);
    CHECK(strcmp(clock_text(1), "4:58") == 0);
    shot("09_lichess_game");

    /* lichess refuses a move: it is taken back. */
    play("g1f3");
    CHECK(wait_status("lichess: Not your turn, or game already over"));
    CHECK(cc_ply_count(ui->game) == 2);

    /* Offer a draw (the AI ignores it). */
    tap_obj(ui->draw);
    CHECK(disabled(ui->draw));
    CHECK(wait_request("/draw/yes"));
    fake_http_live_push(LG_STATE("e2e4 e7e5", 297000, 298000, "started", ",\"wdraw\":true"));
    CHECK(wait_status("Your move (vs lichess AI level 3)"));
    CHECK(disabled(ui->draw));                          /* already offered */
    CHECK(!hidden(ui->offer) && strcmp(lv_label_get_text(ui->offer_text), "You offered a draw.") == 0);
    CHECK(hidden(ui->offer_yes) && hidden(ui->offer_no));
    CHECK(!disabled(ui->undo));                         /* a takeback can still be asked */

    /* Resign, after a second thought. */
    tap_obj(ui->resign);
    CHECK(ui->confirm != NULL);
    run(500);
    shot("10_lichess_resign");
    tap_obj(ui->confirm_no);
    run(50);
    CHECK(ui->confirm == NULL && fake_http_find("/resign") == NULL);
    tap_obj(ui->resign);
    tap_obj(ui->confirm_yes);
    run(50);
    CHECK(ui->confirm == NULL);
    CHECK(wait_request("/resign"));
    fake_http_live_push(LG_STATE("e2e4 e7e5", 297000, 298000, "resign", ",\"winner\":\"black\""));
    fake_http_live_close(200);
    CHECK(wait_status("White resigned\n0-1"));
    CHECK(disabled(ui->resign) && disabled(ui->draw));
    tap_point(centre_of("d2"));                         /* game over: the board is still */
    CHECK(board_view_selected(ui->board) == -1);
    shot("11_lichess_over");

    const char *pgn = saved(app_ui_game_file());
    CHECK(app_ui_game_file()[0] != '\0');
    CHECK(strstr(pgn, "[Site \"https://lichess.org/AbCd1234\"]") != NULL);
    CHECK(strstr(pgn, "[White \"Tab5Tester\"]\n[Black \"lichess AI level 3\"]\n[Result \"0-1\"]") != NULL);
    CHECK(strstr(pgn, "1. e4 e5 0-1\n") != NULL);
}

/* A new game while a lichess game has just begun aborts it. */
static void test_leave_lichess(void)
{
    fake_http_reset();
    fake_http_reply_for("/challenge/ai", 201, "{\"id\":\"AbCd1234\"}");
    fake_http_live_open("/stream/AbCd1234");
    fake_http_reply_for("/abort", 200, "{\"ok\":true}");
    new_game(2, 2, 1);                                  /* black, level 1 */
    CHECK(board_view_flipped(ui->board));
    CHECK(wait_request("/stream/"));
    const fake_http_request_t *c = fake_http_find("/challenge/ai");
    CHECK(c && strstr(c->body, "color=black") != NULL);
    /* lichess says we are white after all (as with Random): the board follows. */
    fake_http_live_push(LG_FULL(""));
    CHECK(wait_status("Your move (vs lichess AI level 3)"));
    CHECK(!board_view_flipped(ui->board));

    new_game(0, 0, 1);                                  /* a friend instead */
    CHECK(wait_request("/abort"));
    CHECK(strcmp(fake_http_find("/abort")->url, "https://lichess.org/api/board/game/AbCd1234/abort") == 0);
    CHECK(status_is("White to move") && hidden(ui->clocks) && !hidden(ui->undo) && hidden(ui->resign));
    fake_http_live_close(200);
}

/* Online: a seek, the pairing on the event stream, a game against a person. */
#define ONLINE_FULL \
    "{\"id\":\"Seek0001\",\"speed\":\"rapid\",\"rated\":true,\"type\":\"gameFull\"," \
    "\"clock\":{\"initial\":600000,\"increment\":0}," \
    "\"white\":{\"id\":\"someone\",\"name\":\"SomeOne\",\"rating\":1612,\"title\":\"FM\"}," \
    "\"black\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\",\"rating\":1500},\"initialFen\":\"startpos\"," \
    "\"state\":{\"type\":\"gameState\",\"moves\":\"\",\"wtime\":600000,\"btime\":600000," \
    "\"winc\":0,\"binc\":0,\"status\":\"started\"}}"
#define ONLINE_START \
    "{\"type\":\"gameStart\",\"game\":{\"fullId\":\"Seek0001abcd\",\"gameId\":\"Seek0001\",\"color\":\"black\"," \
    "\"source\":\"lobby\",\"speed\":\"rapid\",\"rated\":true,\"opponent\":{\"id\":\"someone\"," \
    "\"username\":\"SomeOne\",\"rating\":1612},\"isMyTurn\":false,\"secondsLeft\":600}}"

static bool offer_shown(void) { return !hidden(ui->offer); }
static bool offer_gone(void) { return hidden(ui->offer); }

static void test_online(void)
{
    sign_in();
    fake_http_reset();
    fake_http_live_open("/api/stream/event");
    fake_http_live_open("/api/board/seek");
    fake_http_live_open("/game/stream/Seek0001");
    fake_http_live_push_to("/api/stream/event", "");

    tap_obj(ui->new_game);
    tap_obj(ui->opponent[3]);
    CHECK(disabled(ui->clock[0]) && !disabled(ui->clock[1]));   /* no blitz seeks */
    CHECK(disabled(ui->level[0]) && !disabled(ui->color[1]) && !disabled(ui->rated[1]));
    tap_obj(ui->color[1]);                              /* random */
    tap_obj(ui->rated[1]);
    run(500);
    shot("14_online_dialog");
    tap_obj(ui->start);
    run(50);
    CHECK(wait_status("Searching for an opponent\n(10+0 rated)..."));
    CHECK(wait_request("/api/board/seek"));
    CHECK(strcmp(fake_http_find("/api/board/seek")->body, "rated=true&time=10&increment=0&color=random") == 0);
    CHECK(strcmp(button_text(ui->resign), "Cancel") == 0 && !disabled(ui->resign));
    CHECK(hidden(ui->clocks) && disabled(ui->draw));
    tap_point(centre_of("e2"));                         /* no game yet */
    CHECK(board_view_selected(ui->board) == -1);
    shot("15_searching");

    /* Someone accepts: lichess closes the seek and announces the game. */
    fake_http_live_close_to("/api/board/seek", 200);
    fake_http_live_push_to("/api/stream/event", ONLINE_START);
    CHECK(wait_request("/game/stream/Seek0001"));
    fake_http_live_push_to("/game/stream/Seek0001", ONLINE_FULL);
    CHECK(wait_status("SomeOne is thinking..."));
    CHECK(board_view_flipped(ui->board));               /* we are black */
    CHECK(strcmp(lv_label_get_text(ui->clock_name[0]), "FM SomeOne") == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_rating[0]), "1612") == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_name[1]), "Tab5Tester") == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_rating[1]), "1500") == 0);
    CHECK(strcmp(clock_text(0), "10:00") == 0 && strcmp(button_text(ui->resign), "Abort") == 0);
    fake_http_live_push_to("/game/stream/Seek0001", LG_STATE("e2e4", 598000, 600000, "started", ""));
    CHECK(wait_status("Your move (vs SomeOne)"));
    CHECK(cell_is(0, 1, "e4"));
    run(500);
    shot("16_online_game");

    /* The opponent offers a draw: declined. */
    fake_http_reply_for("/draw/no", 200, "{\"ok\":true}");
    fake_http_live_push_to("/game/stream/Seek0001", LG_STATE("e2e4", 598000, 600000, "started", ",\"wdraw\":true"));
    CHECK(wait_until(offer_shown));
    CHECK(strcmp(lv_label_get_text(ui->offer_text), "SomeOne offers a draw.") == 0);
    CHECK(strcmp(button_text(ui->offer_yes), "Accept") == 0 && !hidden(ui->offer_no));
    CHECK(disabled(ui->draw));
    run(500);
    shot("17_draw_offer");
    tap_obj(ui->offer_no);
    CHECK(disabled(ui->offer_yes) && disabled(ui->offer_no));   /* answered: wait for lichess */
    CHECK(wait_request("/draw/no"));
    fake_http_live_push_to("/game/stream/Seek0001", LG_STATE("e2e4", 598000, 600000, "started", ""));
    CHECK(wait_until(offer_gone));

    /* We reply; the opponent asks for a takeback: accepted. */
    fake_http_reply_for("/move/e7e5", 200, "{\"ok\":true}");
    fake_http_reply_for("/takeback/yes", 200, "{\"ok\":true}");
    play("e7e5");
    CHECK(wait_request("/move/e7e5"));
    fake_http_live_push_to("/game/stream/Seek0001", LG_STATE("e2e4 e7e5", 598000, 597000, "started", ",\"wtakeback\":true"));
    CHECK(wait_until(offer_shown));
    CHECK(strcmp(lv_label_get_text(ui->offer_text), "SomeOne asks to take back a move.") == 0);
    CHECK(disabled(ui->undo));                          /* one takeback at a time */
    tap_obj(ui->offer_yes);
    CHECK(wait_request("/takeback/yes"));
    fake_http_live_push_to("/game/stream/Seek0001", LG_STATE("e2e4", 598000, 597000, "started", ""));
    CHECK(wait_status("Your move (vs SomeOne)"));
    CHECK(hidden(ui->offer) && cc_ply_count(ui->game) == 1);

    /* The opponent leaves: after lichess's countdown, claim the win. */
    fake_http_reply_for("/claim-victory", 200, "{\"ok\":true}");
    fake_http_live_push_to("/game/stream/Seek0001", "{\"type\":\"opponentGone\",\"gone\":true,\"claimWinInSeconds\":2}");
    CHECK(wait_until(offer_shown));
    CHECK(strcmp(lv_label_get_text(ui->offer_text), "SomeOne left the game.\nYou can claim the win in 2 s.") == 0);
    CHECK(hidden(ui->offer_yes) && hidden(ui->offer_no));
    run(2100);
    CHECK(strcmp(lv_label_get_text(ui->offer_text), "SomeOne left the game.") == 0);
    CHECK(!hidden(ui->offer_yes) && strcmp(button_text(ui->offer_yes), "Claim win") == 0);
    run(300);
    shot("18_claim_win");
    tap_obj(ui->offer_yes);
    CHECK(wait_request("/claim-victory"));
    fake_http_live_push_to("/game/stream/Seek0001", LG_STATE("e2e4", 598000, 597000, "timeout", ",\"winner\":\"black\""));
    fake_http_live_close_to("/game/stream/Seek0001", 200);
    CHECK(wait_status("Black wins: White left\n0-1"));
    CHECK(hidden(ui->offer));
    const char *pgn = saved(app_ui_game_file());
    CHECK(strstr(pgn, "[Event \"Rated rapid game\"]") != NULL);
    CHECK(strstr(pgn, "[Site \"https://lichess.org/Seek0001\"]") != NULL);
    CHECK(strstr(pgn, "[White \"SomeOne\"]\n[Black \"Tab5Tester\"]\n[Result \"0-1\"]") != NULL);

    /* Search again, then cancel. */
    fake_http_live_open("/api/board/seek");
    int before = fake_http_count();
    new_game(3, 1, 1);
    CHECK(wait_status("Searching for an opponent\n(10+0 rated)..."));
    CHECK(wait_request("/api/board/seek") && fake_http_count() == before + 1);
    tap_obj(ui->resign);
    CHECK(status_is("No game: tap New to search again."));
    CHECK(disabled(ui->resign));
    fake_http_live_close_to("/api/board/seek", 200);
    run(300);
    CHECK(status_is("No game: tap New to search again."));   /* a closed seek after Cancel changes nothing */
    new_game(0, 0, 1);                                  /* back to a friend */
}

/* Challenges: one we send to a player by name, and ones sent to us. */
#define CHAL_OUT \
    "{\"id\":\"Chal0001\",\"status\":\"created\",\"challenger\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\"}," \
    "\"destUser\":{\"id\":\"friend1\",\"name\":\"Friend1\"},\"variant\":{\"key\":\"standard\"},\"rated\":false," \
    "\"speed\":\"blitz\",\"timeControl\":{\"type\":\"clock\",\"limit\":300,\"increment\":3},\"color\":\"white\"," \
    "\"direction\":\"out\""
#define CHAL_START(id) \
    "{\"type\":\"gameStart\",\"game\":{\"gameId\":\"" id "\",\"color\":\"white\",\"source\":\"friend\"," \
    "\"speed\":\"blitz\",\"rated\":false,\"opponent\":{\"id\":\"friend1\",\"username\":\"Friend1\"}}}"
#define CHAL_FULL(id) \
    "{\"id\":\"" id "\",\"speed\":\"blitz\",\"rated\":false,\"type\":\"gameFull\"," \
    "\"clock\":{\"initial\":300000,\"increment\":3000}," \
    "\"white\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\",\"rating\":1500}," \
    "\"black\":{\"id\":\"friend1\",\"name\":\"Friend1\",\"rating\":1450},\"initialFen\":\"startpos\"," \
    "\"state\":{\"type\":\"gameState\",\"moves\":\"\",\"wtime\":300000,\"btime\":300000," \
    "\"winc\":3000,\"binc\":3000,\"status\":\"started\"}}"
/* To us from SomeOne: `id`, the clock, the variant. */
#define CHAL_IN(id, limit, inc, variant) \
    "{\"type\":\"challenge\",\"challenge\":{\"id\":\"" id "\",\"status\":\"created\"," \
    "\"challenger\":{\"id\":\"someone\",\"name\":\"SomeOne\",\"rating\":1612,\"title\":\"FM\"}," \
    "\"destUser\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\"},\"variant\":{\"key\":\"" variant "\"}," \
    "\"rated\":true,\"speed\":\"rapid\",\"timeControl\":{\"type\":\"clock\",\"limit\":" #limit "," \
    "\"increment\":" #inc "},\"color\":\"black\",\"finalColor\":\"black\",\"direction\":\"in\"}}"

static bool name_box_closed(void) { return ui->name_box == NULL; }
static bool challenge_shown(void) { return ui->challenge != NULL; }
static bool challenge_closed(void) { return ui->challenge == NULL; }

static void type_name(const char *name)
{
    tap_obj(ui->player);
    CHECK(ui->name_box != NULL);
    if (!ui->name_box) return;
    lv_textarea_set_text(ui->name_ta, name);
    tap_obj(ui->name_ok);
    run(50);
}

static void test_challenges(void)
{
    sign_in();
    fake_http_reset();
    fake_http_live_open("/api/stream/event");
    fake_http_live_open("/api/challenge/Friend1");
    fake_http_live_open("/game/stream/Chal0001");
    fake_http_live_push_to("/api/stream/event", "");

    /* Pick a player: a bad name is refused, a good one makes blitz possible. */
    tap_obj(ui->new_game);
    tap_obj(ui->opponent[3]);
    CHECK(strcmp(button_text(ui->player), LV_SYMBOL_EDIT " Anyone") == 0 && disabled(ui->clock[0]));
    type_name("x");
    CHECK(ui->name_box != NULL);                        /* still open: too short */
    if (ui->name_box) CHECK(strncmp(lv_label_get_text(ui->name_hint), "A lichess name", 14) == 0);
    run(300);
    shot("19_challenge_name");
    lv_textarea_set_text(ui->name_ta, "Friend1");
    tap_obj(ui->name_ok);
    CHECK(wait_until(name_box_closed));
    CHECK(strcmp(button_text(ui->player), LV_SYMBOL_EDIT " Friend1") == 0);
    CHECK(!disabled(ui->clock[0]));                     /* a challenge may be blitz */
    tap_obj(ui->color[0]);
    tap_obj(ui->clock[0]);
    tap_obj(ui->rated[0]);
    run(300);
    shot("20_challenge_dialog");
    tap_obj(ui->start);
    run(50);
    CHECK(wait_status("Waiting for Friend1 to accept\n(5+3 casual)..."));
    CHECK(wait_request("/api/challenge/Friend1"));
    CHECK(strcmp(fake_http_find("/api/challenge/Friend1")->body,
                 "rated=false&clock.limit=300&clock.increment=3&color=white&keepAliveStream=true") == 0);
    CHECK(strcmp(button_text(ui->resign), "Cancel") == 0 && !disabled(ui->resign));

    /* Accepted: the game comes on the event stream, with the challenge's id. */
    fake_http_live_push_to("/api/challenge/Friend1", CHAL_OUT "}");
    run(300);
    fake_http_live_push_to("/api/stream/event", CHAL_START("Chal0001"));
    CHECK(wait_request("/game/stream/Chal0001"));
    fake_http_live_push_to("/game/stream/Chal0001", CHAL_FULL("Chal0001"));
    CHECK(wait_status("Your move (vs Friend1)"));
    fake_http_live_push_to("/api/challenge/Friend1", "{\"done\":\"accepted\"}");
    fake_http_live_close_to("/api/challenge/Friend1", 200);
    run(300);
    CHECK(fake_http_find("/cancel") == NULL);           /* the game must not be aborted */
    fake_http_live_push_to("/game/stream/Chal0001", LG_STATE("", 300000, 300000, "aborted", ""));
    fake_http_live_close_to("/game/stream/Chal0001", 200);
    CHECK(wait_status("Game aborted\n"));

    /* Declined, with lichess's reason. */
    fake_http_live_open("/api/challenge/Friend1");
    new_game(3, 0, 1);
    CHECK(wait_status("Waiting for Friend1 to accept\n(5+3 casual)..."));
    fake_http_live_push_to("/api/challenge/Friend1", CHAL_OUT "}");
    run(300);
    fake_http_live_push_to("/api/stream/event", "{\"type\":\"challengeDeclined\",\"challenge\":" CHAL_OUT
                           ",\"declineReason\":\"I'm not accepting challenges at the moment.\"}}");
    CHECK(wait_status("Friend1 declined the challenge:\nI'm not accepting challenges at the moment."));
    fake_http_live_push_to("/api/challenge/Friend1", "{\"done\":\"declined\"}");
    fake_http_live_close_to("/api/challenge/Friend1", 200);
    run(300);
    CHECK(status_is("Friend1 declined the challenge:\nI'm not accepting challenges at the moment."));

    /* Back to "Anyone" for the next tests. */
    tap_obj(ui->new_game);
    tap_obj(ui->player);
    if (ui->name_box) tap_obj(ui->name_anyone);
    CHECK(wait_until(name_box_closed));
    CHECK(strcmp(button_text(ui->player), LV_SYMBOL_EDIT " Anyone") == 0);
    tap_obj(ui->opponent[0]);
    tap_obj(ui->start);
    run(50);

    /* A challenge to us: Accept. */
    fake_http_reply_for("/api/challenge/InCh0001/accept", 200, "{\"ok\":true}");
    fake_http_live_open("/game/stream/InCh0001");
    play("e2e4");                                       /* a game on the board: it is saved */
    fake_http_live_push_to("/api/stream/event", CHAL_IN("InCh0001", 600, 0, "standard"));
    CHECK(wait_until(challenge_shown));
    if (!ui->challenge) return;
    CHECK(strcmp(lv_label_get_text(ui->challenge_text),
                 "FM SomeOne (1612) challenges you.\n10+0 rated rapid, you play white.\n\n"
                 "The current game will be saved.") == 0);
    CHECK(!disabled(ui->challenge_accept));
    run(300);
    shot("21_challenge_in");
    tap_obj(ui->challenge_accept);
    CHECK(wait_until(challenge_closed));
    CHECK(wait_status("Starting the game against SomeOne..."));
    CHECK(wait_request("/api/challenge/InCh0001/accept"));
    fake_http_live_push_to("/api/stream/event", "{\"type\":\"gameStart\",\"game\":{\"gameId\":\"InCh0001\","
                           "\"color\":\"white\",\"source\":\"friend\",\"opponent\":{\"id\":\"someone\"}}}");
    CHECK(wait_request("/game/stream/InCh0001"));
    fake_http_live_push_to("/game/stream/InCh0001", CHAL_FULL("InCh0001"));
    CHECK(wait_status("Your move (vs Friend1)"));
    /* Another one during the game waits until it is over. */
    fake_http_live_push_to("/api/stream/event", CHAL_IN("InCh0002", 60, 0, "standard"));
    run(500);
    CHECK(ui->challenge == NULL);
    fake_http_live_push_to("/game/stream/InCh0001", LG_STATE("", 300000, 300000, "aborted", ""));
    fake_http_live_close_to("/game/stream/InCh0001", 200);
    CHECK(wait_until(challenge_shown));
    if (!ui->challenge) return;

    /* Bullet: the Tab5 cannot play it; Decline says why. */
    CHECK(strstr(lv_label_get_text(ui->challenge_text), "Too fast") != NULL && disabled(ui->challenge_accept));
    fake_http_reply_for("/api/challenge/InCh0002/decline", 200, "{\"ok\":true}");
    tap_obj(ui->challenge_decline);
    CHECK(wait_request("/api/challenge/InCh0002/decline"));
    CHECK(strcmp(fake_http_find("/InCh0002/decline")->body, "reason=tooFast") == 0);

    /* A variant; then cancelled by the challenger while shown. */
    fake_http_live_push_to("/api/stream/event", CHAL_IN("InCh0003", 600, 0, "chess960"));
    CHECK(wait_until(challenge_shown));
    if (ui->challenge) CHECK(strstr(lv_label_get_text(ui->challenge_text), "standard chess only") != NULL);
    fake_http_live_push_to("/api/stream/event", "{\"type\":\"challengeCanceled\",\"challenge\":{\"id\":\"InCh0003\","
                           "\"challenger\":{\"id\":\"someone\"},\"direction\":\"in\"}}");
    CHECK(wait_until(challenge_closed));

    /* Later: closed, not answered. */
    fake_http_live_push_to("/api/stream/event", CHAL_IN("InCh0004", 600, 0, "standard"));
    CHECK(wait_until(challenge_shown));
    int before = fake_http_count();
    tap_obj(ui->challenge_later);
    CHECK(wait_until(challenge_closed));
    run(300);
    CHECK(ui->challenge == NULL && fake_http_count() == before);
    new_game(0, 0, 1);                                  /* back to a friend */
}

/* Games in progress on lichess (after a restart): offered, resumed or put off. */
#define RESUME_START(id, ai, extra) \
    "{\"type\":\"gameStart\",\"game\":{\"gameId\":\"" id "\",\"color\":\"black\",\"source\":\"lobby\"," \
    "\"speed\":\"rapid\",\"rated\":true,\"isMyTurn\":true,\"secondsLeft\":540,\"variant\":{\"key\":\"standard\"}," \
    "\"opponent\":" ai "}" extra "}"
#define RESUME_FULL \
    "{\"id\":\"Resu0001\",\"speed\":\"rapid\",\"rated\":true,\"type\":\"gameFull\"," \
    "\"clock\":{\"initial\":600000,\"increment\":0}," \
    "\"white\":{\"id\":\"someone\",\"name\":\"SomeOne\",\"rating\":1612}," \
    "\"black\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\",\"rating\":1500},\"initialFen\":\"startpos\"," \
    "\"state\":{\"type\":\"gameState\",\"moves\":\"e2e4\",\"wtime\":590000,\"btime\":540000," \
    "\"winc\":0,\"binc\":0,\"status\":\"started\"}}"
#define AI4 "{\"id\":null,\"username\":\"lichess AI level 4\",\"ai\":4}"
#define SOMEONE "{\"id\":\"someone\",\"username\":\"SomeOne\",\"rating\":1612}"

static bool resume_shown(void) { return ui->resume != NULL; }
static bool resume_closed(void) { return ui->resume == NULL; }

static void test_resume(void)
{
    fake_http_reset();                                  /* the event stream reconnects */
    fake_http_live_open("/api/stream/event");
    fake_http_live_open("/game/stream/Resu0001");
    fake_http_live_push_to("/api/stream/event", "");
    play("e2e4");                                       /* a friend game on the board */

    fake_http_live_push_to("/api/stream/event", RESUME_START("Resu0001", SOMEONE, ""));
    CHECK(wait_until(resume_shown));
    if (!ui->resume) return;
    CHECK(strcmp(lv_label_get_text(ui->resume_text), "Your game against SomeOne is still going on lichess, "
                 "and it is your move. You have 9:00 left.\n\nThe current game will be saved.") == 0);
    run(300);
    shot("22_resume");
    tap_obj(ui->resume_yes);
    CHECK(wait_until(resume_closed));
    CHECK(wait_request("/game/stream/Resu0001"));
    fake_http_live_push_to("/game/stream/Resu0001", RESUME_FULL);
    CHECK(wait_status("Your move (vs SomeOne)"));
    CHECK(board_view_flipped(ui->board) && cell_is(0, 1, "e4"));

    /* lichess sends it again (the stream reopened): not offered, we follow it. */
    fake_http_live_push_to("/api/stream/event", RESUME_START("Resu0001", SOMEONE, ""));
    /* Another game in progress waits until this one is over... */
    fake_http_live_push_to("/api/stream/event", RESUME_START("Resu0002", AI4, ""));
    run(500);
    CHECK(ui->resume == NULL);
    fake_http_live_push_to("/game/stream/Resu0001", LG_STATE("e2e4", 590000, 540000, "resign", ",\"winner\":\"black\""));
    fake_http_live_close_to("/game/stream/Resu0001", 200);
    CHECK(wait_status("White resigned\n0-1"));
    CHECK(wait_until(resume_shown));
    if (!ui->resume) return;
    CHECK(strncmp(lv_label_get_text(ui->resume_text), "Your game against lichess AI level 4 is still going", 51) == 0);
    run(100);                                           /* laid out before the tap */

    /* ...and "Later" puts it off, also when lichess sends it again. */
    tap_obj(ui->resume_no);
    CHECK(wait_until(resume_closed));
    fake_http_live_push_to("/api/stream/event", RESUME_START("Resu0002", AI4, ""));
    run(500);
    CHECK(ui->resume == NULL);

    /* A game that ends before it is shown is not offered. */
    tap_obj(ui->new_game);                              /* a box is open: offers wait */
    fake_http_live_push_to("/api/stream/event", RESUME_START("Resu0003", SOMEONE, ""));
    fake_http_live_push_to("/api/stream/event", "{\"type\":\"gameFinish\",\"game\":{\"gameId\":\"Resu0003\"}}");
    run(500);
    tap_obj(ui->cancel);
    run(500);
    CHECK(ui->resume == NULL);
    new_game(0, 0, 1);
}

/* Puzzles, from the menu. */
#define PUZZLE \
    "{\"game\":{\"id\":\"wpKO78RW\",\"perf\":{\"key\":\"blitz\",\"name\":\"Blitz\"},\"rated\":true," \
    "\"players\":[{\"name\":\"WhiteOne\",\"id\":\"whiteone\",\"color\":\"white\",\"rating\":1950}," \
    "{\"name\":\"BlackOne\",\"id\":\"blackone\",\"color\":\"black\",\"rating\":1932}]," \
    "\"pgn\":\"e4 e5\",\"clock\":\"5+0\"}," \
    "\"puzzle\":{\"id\":\"hXNHy\",\"rating\":1728,\"plays\":57448," \
    "\"solution\":[\"e2f2\",\"e3f2\",\"c2h7\",\"g8h7\",\"f4f8\"],\"themes\":[\"endgame\"]," \
    "\"fen\":\"5rk1/6p1/4b2p/1p1p4/p2P1R2/2P1p1P1/P1B1RrK1/8 w - - 1 1\",\"lastMove\":\"f3f2\",\"initialPly\":73}}"

static bool menu_closed(void) { return ui->menu == NULL; }
static bool resign_enabled(void) { return !disabled(ui->resign); }

static void open_menu(void)
{
    tap_obj(ui->menu_button);
    CHECK(ui->menu != NULL);
    run(100);                                           /* laid out before a tap */
}

/* lichess TV lines (from the real feed, the players renamed). */
#define TV_FEATURED(id, orient, fen) \
    "{\"t\":\"featured\",\"d\":{\"id\":\"" id "\",\"orientation\":\"" orient "\",\"players\":[" \
    "{\"color\":\"white\",\"user\":{\"name\":\"WhiteOne\",\"title\":\"GM\",\"id\":\"whiteone\"},\"rating\":2643,\"seconds\":40}," \
    "{\"color\":\"black\",\"user\":{\"name\":\"BlackOne\",\"id\":\"blackone\"},\"rating\":2741,\"seconds\":34}]," \
    "\"fen\":\"" fen "\"}}"
#define TV_MOVE(fen, lm, wc, bc) \
    "{\"t\":\"fen\",\"d\":{\"fen\":\"" fen "\",\"lm\":\"" lm "\",\"wc\":" #wc ",\"bc\":" #bc "}}"

static bool tv_moved_once(void) { return cc_ply_count(ui->game) == 1; }
static bool tv_moved_twice(void) { return cc_ply_count(ui->game) == 2; }
static bool tv_jumped(void) { return cc_ply_count(ui->game) == 0 && board_view_flipped(ui->board) == false; }
static bool tv_off(void) { return lichess_tv_state(NULL, 0) == LICHESS_TV_OFF; }

static void test_tv(void)
{
    fake_http_live_open("/api/tv/feed");
    open_menu();
    if (!ui->menu) return;
    tap_obj(ui->menu_tv);
    CHECK(wait_until(menu_closed));
    CHECK(wait_status("Connecting to lichess TV..."));
    CHECK(fake_http_find("/api/tv/feed")->bearer[0] == '\0');   /* anonymous */

    /* The featured game, black to move: "..." opens the move list. */
    fake_http_live_push_to("/api/tv/feed", TV_FEATURED("TvGame01", "black",
                           "r4rk1/1b2bp2/p3n2p/1p1R1Qp1/6N1/8/PPP2RPP/6K1 b - - 0 23"));
    CHECK(wait_status("lichess TV: the featured game.\nThe next one follows when it ends."));
    CHECK(board_view_flipped(ui->board) && cc_ply_count(ui->game) == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_name[0]), "GM WhiteOne") == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_name[1]), "BlackOne") == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_rating[1]), "2741") == 0);
    CHECK(strcmp(lv_label_get_text(ui->clock_time[0]), "0:40") == 0);    /* white waits */
    CHECK(!hidden(ui->clocks) && hidden(ui->undo) && hidden(ui->resign) && hidden(ui->draw));
    tap_point(centre_of("e6"));                         /* black's knight: only watching */
    CHECK(board_view_selected(ui->board) == -1);

    fake_http_live_push_to("/api/tv/feed", TV_MOVE("r4rk1/4bp2/p3n2p/1p1b1Qp1/6N1/8/PPP2RPP/6K1 w - - 0 24",
                                                   "b7d5", 40, 31));
    CHECK(wait_until(tv_moved_once));
    fake_http_live_push_to("/api/tv/feed", TV_MOVE("r4rk1/4bp2/p3n2p/1p1Q2p1/6N1/8/PPP2RPP/6K1 b - - 0 24",
                                                   "f5d5", 35, 31));
    CHECK(wait_until(tv_moved_twice));
    CHECK(cell_is(0, 0, "23.") && cell_is(0, 1, "...") && cell_is(0, 2, "Bxd5"));
    CHECK(cell_is(1, 0, "24.") && cell_is(1, 1, "Qxd5") && cell_is(1, 2, ""));
    CHECK(strcmp(lv_label_get_text(ui->clock_time[0]), "0:35") == 0);    /* white waits again */
    run(300);
    shot("26_tv");

    /* The next game: it replaces the board and the list. */
    fake_http_live_push_to("/api/tv/feed", TV_FEATURED("TvGame02", "white",
                           "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1"));
    CHECK(wait_until(tv_jumped));
    CHECK(lv_obj_get_child_count(ui->moves) == 0);

    /* The connection drops: TV says so, and connects again. */
    fake_http_live_close_to("/api/tv/feed", -1);
    CHECK(wait_status("lichess TV: connection to lichess lost.\nConnecting again..."));

    /* A new game ends TV. */
    new_game(0, 0, 1);
    CHECK(wait_until(tv_off));
    CHECK(status_is("White to move") && !hidden(ui->undo) && hidden(ui->clocks));
}

/* lichess's cloud eval for the start position (from its API description),
 * and Stockfish's answer for a position lichess does not have. */
#define CLOUD_START \
    "{\"fen\":\"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq -\",\"knodes\":13683," \
    "\"depth\":22,\"pvs\":[{\"moves\":\"e2e4 c7c5 c2c3 g8f6 e4e5 f6d5 d2d4\",\"cp\":18}]}"
#define STOCKFISH_C5 "{\"success\":true,\"evaluation\":-1.5,\"mate\":null,\"bestmove\":\"bestmove c7c5\"}"
#define NO_CLOUD "{\"error\":\"No cloud evaluation available for that position\"}"

static bool eval_shown(void) { return strcmp(lv_label_get_text(ui->eval_label), "+0.2") == 0; }
static bool eval_black(void) { return strcmp(lv_label_get_text(ui->eval_label), "-1.5") == 0; }
static bool hint_shown(void) { return strstr(lv_label_get_text(ui->status), "Hint:") != NULL; }

static void test_analysis(void)
{
    new_game(0, 0, 1);                                  /* a friend game */
    CHECK(hidden(ui->eval_bar));                        /* off until asked for */

    /* Hint: lichess's cloud knows the start position. */
    fake_http_reset();
    fake_http_reply_for("/api/cloud-eval", 200, CLOUD_START);
    tap_obj(ui->draw);
    CHECK(wait_until(hint_shown));
    CHECK(status_is("White to move\nHint: e4 (lichess cloud, depth 22)."));
    int from, to;
    board_view_hint(ui->board, &from, &to);
    CHECK(from == CC_SQ(4, 1) && to == CC_SQ(4, 3));
    CHECK(fake_http_find("/api/cloud-eval")->bearer[0] == '\0');   /* anonymous */
    run(200);
    shot("27_hint");

    /* The eval bar, from the menu: the same answer, no new request. */
    open_menu();
    if (!ui->menu) return;
    CHECK(strcmp(button_text(ui->menu_eval), "Eval bar: off") == 0);
    run(200);
    shot("29_menu_eval");
    tap_obj(ui->menu_eval);
    CHECK(wait_until(menu_closed));
    CHECK(!hidden(ui->eval_bar) && wait_until(eval_shown));
    CHECK(fake_http_count() == 1);

    /* A move: the hint goes, the bar follows (Stockfish, as lichess has nothing). */
    fake_http_reply_for("/api/cloud-eval", 404, NO_CLOUD);
    fake_http_reply_for("stockfish.online", 200, STOCKFISH_C5);
    play("d2d4");
    CHECK(status_is("Black to move"));
    board_view_hint(ui->board, &from, &to);
    CHECK(from == -1 && to == -1);
    CHECK(wait_until(eval_black));
    run(200);
    shot("28_eval_bar");

    /* Not in lichess games or puzzles: the bar goes away. Off again for the rest. */
    open_menu();
    if (!ui->menu) return;
    CHECK(strcmp(button_text(ui->menu_eval), "Eval bar: on") == 0);
    tap_obj(ui->menu_eval);
    CHECK(wait_until(menu_closed) && hidden(ui->eval_bar));
}

static bool status_starts(const char *prefix)
{
    return strncmp(lv_label_get_text(ui->status), prefix, strlen(prefix)) == 0;
}
static bool best_shown(void) { return strstr(lv_label_get_text(ui->status), "Best move: e4") != NULL; }

static void test_review(void)
{
    /* A short game, saved when it ends. */
    new_game(0, 0, 1);
    play("f2f3");
    play("e7e5");
    play("g2g4");
    play("d8h4");
    CHECK(cc_status(ui->game) == CC_CHECKMATE);
    char saved[64];
    snprintf(saved, sizeof(saved), "%s", lv_label_get_text(ui->saved));   /* "Saved as game-NNNN.pgn" */
    CHECK(strncmp(saved, "Saved as game-", 14) == 0);

    /* The menu lists it first; a tap opens it at the start. */
    open_menu();
    if (!ui->menu) return;
    tap_obj(ui->menu_games);
    CHECK(wait_until(menu_closed) && ui->games != NULL);
    if (!ui->games || !ui->games_item[0]) return;
    run(200);
    shot("30_saved_games");
    tap_obj(ui->games_item[0]);
    run(100);
    CHECK(ui->games == NULL);
    CHECK(status_is("White vs Black, 0-1\nStart: 2 moves. Step through with the arrows."));
    CHECK(strcmp(lv_label_get_text(ui->saved), saved + 9) != 0 &&
          strstr(lv_label_get_text(ui->saved), saved + 9) != NULL);           /* "game-NNNN.pgn, <date>" */
    CHECK(cc_ply_count(ui->game) == 0 && cell_is(1, 2, "Qh4#"));             /* the whole game is listed */
    CHECK(!hidden(ui->nav) && disabled(ui->nav_back) && !disabled(ui->nav_next));
    CHECK(hidden(ui->undo) && strcmp(button_text(ui->draw), "Best move") == 0);
    tap_point(centre_of("e2"));                                              /* only to look at */
    CHECK(board_view_selected(ui->board) == -1);

    /* Forward, to the end, a tap on a move, back to the start. */
    tap_obj(ui->nav_next);
    CHECK(status_is("White vs Black, 0-1\n1. f3 (move 1 of 4)") && cc_ply_count(ui->game) == 1);
    tap_obj(ui->nav_last);
    CHECK(status_is("White vs Black, 0-1\n2... Qh4# (move 4 of 4)") && cc_status(ui->game) == CC_CHECKMATE);
    CHECK(disabled(ui->nav_next) && disabled(ui->draw));                     /* no best move after mate */
    run(200);
    shot("31_review");
    tap_obj(lv_obj_get_child(lv_obj_get_child(ui->moves, 0), 2));            /* 1... e5 */
    CHECK(status_is("White vs Black, 0-1\n1... e5 (move 2 of 4)") && cc_ply_count(ui->game) == 2);
    tap_obj(ui->nav_back);
    tap_obj(ui->nav_first);
    CHECK(status_starts("White vs Black, 0-1\nStart") && cc_ply_count(ui->game) == 0);

    /* The best move, as in a game. */
    fake_http_reset();
    fake_http_reply_for("/api/cloud-eval", 200, CLOUD_START);
    tap_obj(ui->draw);
    CHECK(wait_until(best_shown));
    CHECK(status_is("White vs Black, 0-1\nStart: 2 moves. Step through with the arrows.\n"
                    "Best move: e4 (lichess cloud, depth 22)."));

    /* A new game ends the review; nothing is saved for it. */
    new_game(0, 0, 1);
    CHECK(hidden(ui->nav) && status_is("White to move") && strcmp(lv_label_get_text(ui->saved), "") == 0);
}

static void test_puzzle(void)
{
    /* The puzzle of the day. */
    fake_http_reply_for("/api/puzzle/daily", 200, PUZZLE);
    open_menu();
    if (!ui->menu) return;
    run(200);
    shot("23_menu");
    tap_obj(ui->menu_daily);
    CHECK(wait_until(menu_closed));
    CHECK(wait_status("Puzzle hXNHy (rating 1728)\nFind the best move for white."));
    CHECK(fake_http_find("/api/puzzle/daily")->bearer[0] == '\0');   /* anonymous */
    CHECK(!board_view_flipped(ui->board) && cc_ply_count(ui->game) == 0);
    CHECK(hidden(ui->undo) && hidden(ui->clocks) && strcmp(button_text(ui->resign), "Solution") == 0);
    CHECK(strcmp(button_text(ui->draw), "Hint") == 0 && !disabled(ui->draw));

    /* A wrong move is taken back. */
    play("f4f2");
    CHECK(status_is("Puzzle hXNHy (rating 1728)\nThat is not the move: try again."));
    CHECK(cc_ply_count(ui->game) == 0);
    tap_obj(ui->draw);
    CHECK(status_is("Puzzle hXNHy (rating 1728)\nHint: move the rook on e2."));
    run(200);
    shot("24_puzzle");

    /* Right: lichess replies, and so on to the end. */
    play("e2f2");
    CHECK(status_is("Puzzle hXNHy (rating 1728)\nBest move! Keep going."));
    CHECK(disabled(ui->draw));                          /* lichess's turn */
    tap_point(centre_of("c2"));
    CHECK(board_view_selected(ui->board) == -1);        /* the board waits for the reply */
    run(700);
    CHECK(cc_ply_count(ui->game) == 2 && cell_is(0, 1, "Rexf2") && cell_is(0, 2, "exf2"));
    play("c2h7");
    run(700);
    CHECK(cc_ply_count(ui->game) == 4);
    play("f4f8");
    CHECK(status_is("Puzzle hXNHy (rating 1728)\nSolved, with help."));
    CHECK(strcmp(button_text(ui->resign), "Next") == 0 && !disabled(ui->resign));
    run(200);
    shot("25_puzzle_solved");

    /* Next: a random puzzle; Solution plays it out. */
    fake_http_reply_for("/api/puzzle/next", 200, PUZZLE);
    tap_obj(ui->resign);
    CHECK(wait_status("Puzzle hXNHy (rating 1728)\nFind the best move for white."));
    CHECK(fake_http_find("/api/puzzle/next") != NULL && cc_ply_count(ui->game) == 0);
    tap_obj(ui->resign);
    CHECK(wait_status("Puzzle hXNHy (rating 1728)\nSolved, with help."));
    CHECK(cc_ply_count(ui->game) == 5);

    /* No puzzle: lichess refuses; Next tries again. */
    fake_http_reply_for("/api/puzzle/next", 429, "{\"error\":\"Too many requests\"}");
    tap_obj(ui->resign);
    CHECK(wait_status("lichess: too many requests, wait a minute"));
    CHECK(wait_until(resign_enabled) && strcmp(button_text(ui->resign), "Next") == 0);

    /* Back to a game: the buttons are a game's again. */
    new_game(0, 0, 1);
    CHECK(status_is("White to move") && !hidden(ui->undo) && hidden(ui->resign));
    CHECK(!hidden(ui->draw) && strcmp(button_text(ui->draw), "Hint") == 0);
}

/* Wi-Fi from the menu (the simulator's fake networks: SIM_WIFI_FAKE). */
static bool networks_listed(void) { return ui->wifi_ap[0] != NULL; }
static bool pass_box_closed(void) { return ui->pass_box == NULL; }
static bool wifi_closed(void) { return ui->wifi == NULL; }
static const char *wifi_text(void) { return lv_label_get_text(ui->wifi_state); }
static bool wifi_says_failed(void) { return strstr(wifi_text(), "Could not join") != NULL; }
static bool wifi_says_joined(void) { return strstr(wifi_text(), "Joined") != NULL; }

static void type_password(int ap, const char *pass)
{
    tap_obj(ui->wifi_ap[ap]);
    CHECK(ui->pass_box != NULL);
    if (!ui->pass_box) return;
    run(50);
    lv_textarea_set_text(ui->pass_ta, pass);
    tap_obj(ui->pass_ok);
    run(50);
}

static void test_wifi(void)
{
    char ssid[33], pass[65];
    wifi_setup_credentials("OldNet", "oldpass12", ssid, sizeof(ssid), pass, sizeof(pass));
    CHECK(strcmp(ssid, "OldNet") == 0);                 /* nothing saved yet: the build's */

    /* The menu also opens a new game. */
    open_menu();
    if (!ui->menu) return;
    tap_obj(ui->menu_new);
    run(50);
    CHECK(ui->menu == NULL && ui->dialog != NULL);
    if (ui->dialog) tap_obj(ui->cancel);
    run(50);

    open_menu();
    if (!ui->menu) return;
    tap_obj(ui->menu_wifi);
    run(50);
    CHECK(ui->wifi != NULL);
    if (!ui->wifi) return;
    CHECK(wait_until(networks_listed));
    CHECK(strcmp(wifi_text(), "Connected.") == 0);
    CHECK(strcmp(lv_label_get_text(lv_obj_get_child(ui->wifi_ap[0], 0)), "HomeNet") == 0);
    CHECK(strcmp(lv_label_get_text(lv_obj_get_child(ui->wifi_ap[1], 1)), "open, good") == 0);
    CHECK(ui->wifi_ap[2] && strcmp(lv_label_get_text(lv_obj_get_child(ui->wifi_ap[2], 1)), "weak") == 0);
    run(300);
    shot("26_wifi");

    /* Too short, then wrong: back on the old network. */
    type_password(0, "short");
    CHECK(ui->pass_box != NULL);
    if (ui->pass_box) CHECK(strcmp(lv_label_get_text(ui->pass_hint), "A Wi-Fi password has 8 to 64 characters.") == 0);
    CHECK(lv_textarea_get_password_mode(ui->pass_ta));
    tap_obj(ui->pass_show);
    CHECK(!lv_textarea_get_password_mode(ui->pass_ta));
    run(200);
    shot("27_wifi_password");
    lv_textarea_set_text(ui->pass_ta, "wrongpass");
    tap_obj(ui->pass_ok);
    CHECK(wait_until(pass_box_closed));
    CHECK(wait_until(wifi_says_failed));
    CHECK(strcmp(wifi_text(), "Connected to OldNet (localhost).\nCould not join HomeNet (wrong password?). "
                              "Back on OldNet.") == 0);
    CHECK(!hal_storage_get_str("wifi_ssid", ssid, sizeof(ssid)) || strcmp(ssid, "HomeNet") != 0);

    /* Right: joined and saved; used at the next boot. */
    type_password(0, "goodpass1");
    CHECK(wait_until(wifi_says_joined));
    CHECK(strcmp(wifi_text(), "Connected to HomeNet (localhost).\nJoined HomeNet. The Tab5 will use it from now on.") == 0);
    wifi_setup_credentials("OldNet", "oldpass12", ssid, sizeof(ssid), pass, sizeof(pass));
    CHECK(strcmp(ssid, "HomeNet") == 0 && strcmp(pass, "goodpass1") == 0);

    /* An open network: no password asked. */
    tap_obj(ui->wifi_ap[1]);
    run(50);
    CHECK(ui->pass_box == NULL);
    CHECK(wait_until(wifi_says_joined));
    CHECK(strstr(wifi_text(), "Joined CafeOpen.") != NULL);

    tap_obj(ui->wifi_close);
    CHECK(wait_until(wifi_closed));
}

/* The lichess account box: a browser sets the token while it is open. */
static const char *label(lv_obj_t *l) { return lv_label_get_text(l); }
static bool account_saved(void) { return strncmp(label(ui->account_state), "Saved:", 6) == 0; }

static void test_account_box(void)
{
    open_menu();
    if (ui->menu) tap_obj(ui->menu_account);
    run(50);
    CHECK(ui->account != NULL);
    if (!ui->account) return;
    CHECK(strcmp(label(ui->account_who), "Signed in to lichess as Tab5Tester.") == 0);
    CHECK(strstr(label(ui->account_url), "http://localhost:18472/") != NULL);
    token_setup_status_t st;
    token_setup_status(&st);
    CHECK(strcmp(label(ui->account_code), st.code) == 0 && strlen(st.code) == 6);
    CHECK(ui->account_qr && !hidden(ui->account_qr));
    run(150);
    CHECK(strcmp(label(ui->account_state), "Waiting for the browser...") == 0);
    run(500);
    shot("12_account");

    /* The browser (on another thread in real life) sends a new token. */
    fake_http_reset();
    fake_http_reply(200, "{\"lip_OtherToken987\":{\"scopes\":\"board:play,challenge:write\",\"userId\":\"other\"}}");
    fake_http_reply(200, "{\"id\":\"other\",\"username\":\"Other\"}");
    char body[64], out[8192];
    const char *type;
    snprintf(body, sizeof(body), "code=%s&token=lip_OtherToken987", st.code);
    CHECK(token_setup_handle("POST", "/token", body, out, sizeof(out), &type, NULL) == 200);
    g_want = NULL;
    CHECK(wait_until(account_saved));
    CHECK(strcmp(label(ui->account_state), "Saved: signed in as Other.") == 0);
    CHECK(strcmp(label(ui->account_who), "Signed in to lichess as Other.") == 0);
    CHECK(strcmp(lichess_token(), "lip_OtherToken987") == 0);
    CHECK(strstr(label(ui->net_status), "Signed in as Other") != NULL);
    shot("13_account_saved");

    tap_obj(ui->account_sign_out);
    CHECK(!lichess_has_token() && lichess_account() == NULL);
    CHECK(strcmp(label(ui->account_who), "Not signed in: no lichess token.") == 0);
    CHECK(hidden(ui->account_sign_out));
    tap_obj(ui->account_close);
    run(50);
    CHECK(ui->account == NULL);
    CHECK(token_setup_handle("GET", "/", "", out, sizeof(out), &type, NULL) == 503);   /* page closed */

    tap_obj(ui->new_game);                              /* signed out: no lichess AI */
    CHECK(disabled(ui->opponent[2]));
    tap_obj(ui->cancel);
    run(50);
}

static hal_sound_t g_snd_last;
static int sounds(void) { return hal_audio_sim_played(&g_snd_last); }

/* Sounds: a move, a capture, check, the end of the game; nothing for a
 * move taken back or a new game. Sound and brightness in the menu step
 * through their levels and are kept. */
static void test_sounds(void)
{
    new_game(0, 0, 1);                                  /* against a friend */
    int n = sounds();
    play("e2e4");
    CHECK(sounds() == n + 1 && g_snd_last == HAL_SND_MOVE);
    play("d7d5 e4d5");
    CHECK(sounds() == n + 3 && g_snd_last == HAL_SND_CAPTURE);
    play("d8d5 b1c3 d5e5");
    CHECK(sounds() == n + 6 && g_snd_last == HAL_SND_CHECK);
    run(300);                                           /* the poll timer adds none */
    CHECK(sounds() == n + 6);
    tap_obj(ui->undo);                                  /* taken back: silent */
    run(300);
    CHECK(sounds() == n + 6);
    new_game(0, 0, 1);
    run(300);
    CHECK(sounds() == n + 6);
    play("f2f3 e7e5 g2g4 d8h4");                        /* fool's mate */
    CHECK(sounds() == n + 10 && g_snd_last == HAL_SND_GAME_END);
    run(300);
    CHECK(sounds() == n + 10);                          /* the end sounds once */

    /* Sound: loud -> off -> soft -> loud; off plays nothing. */
    open_menu();
    CHECK(strcmp(button_text(ui->menu_sound), "Sound: loud") == 0);
    CHECK(strcmp(button_text(ui->menu_bright), "Brightness: 100%") == 0);
    shot("33_menu_sound");
    tap_obj(ui->menu_sound);
    CHECK(ui->menu != NULL);                            /* stays open */
    CHECK(strcmp(button_text(ui->menu_sound), "Sound: off") == 0);
    CHECK(hal_audio_sim_volume() == 0);
    char v[4] = "";
    CHECK(hal_storage_get_str("sound", v, sizeof(v)) && strcmp(v, "0") == 0);
    tap_obj(ui->menu_sound);
    CHECK(strcmp(button_text(ui->menu_sound), "Sound: soft") == 0 && hal_audio_sim_volume() == 45);
    tap_obj(ui->menu_sound);
    CHECK(strcmp(button_text(ui->menu_sound), "Sound: loud") == 0 && hal_audio_sim_volume() == 80);
    for (int i = 0; i < 3; i++) tap_obj(ui->menu_bright);
    CHECK(strcmp(button_text(ui->menu_bright), "Brightness: 25%") == 0 && hal_display_sim_brightness() == 25);
    CHECK(hal_storage_get_str("bright", v, sizeof(v)) && strcmp(v, "3") == 0);
    tap_obj(ui->menu_bright);
    CHECK(strcmp(button_text(ui->menu_bright), "Brightness: 100%") == 0 && hal_display_sim_brightness() == 100);
    tap_obj(ui->menu_close);
    run(100);
    CHECK(ui->menu == NULL);
}

/* Board colours: the menu steps through them, the board follows, kept. */
static void test_board_theme(void)
{
    open_menu();
    CHECK(strcmp(button_text(ui->menu_board), "Board: Brown") == 0);
    tap_obj(ui->menu_board);
    CHECK(ui->menu != NULL);                            /* stays open */
    CHECK(strcmp(button_text(ui->menu_board), "Board: Blue") == 0);
    CHECK(board_view_theme(ui->board) == 1);
    char v[4] = "";
    CHECK(hal_storage_get_str("board", v, sizeof(v)) && strcmp(v, "1") == 0);
    shot("34_menu_board");
    for (int i = 1; i < board_view_theme_count(); i++) tap_obj(ui->menu_board);
    CHECK(strcmp(button_text(ui->menu_board), "Board: Brown") == 0 && board_view_theme(ui->board) == 0);
    tap_obj(ui->menu_board);
    tap_obj(ui->menu_close);
    run(100);
    shot("35_board_blue");
    tap_obj(ui->menu_button);                           /* back to brown for the tests after */
    run(100);
    for (int i = 1; i < board_view_theme_count(); i++) tap_obj(ui->menu_board);
    CHECK(board_view_theme(ui->board) == 0);
    tap_obj(ui->menu_close);
    run(100);
    CHECK(ui->menu == NULL);
}

/* The battery by the menu button, dimming and the screen off (the first
 * touch only wakes it), and switching off from the menu. */
static void test_power(void)
{
    setenv("SIM_BATTERY", "57", 1);
    setenv("SIM_ON_USB", "0", 1);
    run(10200);                                         /* read every 10 s */
    CHECK(!hidden(ui->battery) && strcmp(lv_label_get_text(ui->battery_pct), "57%") == 0);
    CHECK(hidden(ui->battery_bolt));                    /* on battery: no bolt */
    int lit = 0;                                        /* 57%: three bars of five, still */
    for (int i = 0; i < 5; i++) lit += lv_obj_get_style_bg_opa(ui->battery_bar[i], 0) == LV_OPA_COVER;
    CHECK(lit == 3);
    run(1000);
    lit = 0;
    for (int i = 0; i < 5; i++) lit += lv_obj_get_style_bg_opa(ui->battery_bar[i], 0) == LV_OPA_COVER;
    CHECK(lit == 3);
    setenv("SIM_ON_USB", "1", 1);
    run(10200);
    CHECK(!hidden(ui->battery_bolt));                   /* charging: the bolt */
    bool more = false;                                  /* and the bars fill up */
    for (int t = 0; t < 10 && !more; t++) {
        run(450);
        int n = 0;
        for (int i = 0; i < 5; i++) n += lv_obj_get_style_bg_opa(ui->battery_bar[i], 0) == LV_OPA_COVER;
        more = n > 3;
    }
    CHECK(more);
    setenv("SIM_BATTERY", "100", 1);                    /* the widest it gets */
    run(10200);
    shot("37_battery");
    setenv("SIM_ON_USB", "0", 1);
    setenv("SIM_BATTERY", "8", 1);                      /* low: red */
    run(10200);
    shot("37_battery_low");
    setenv("SIM_ON_USB", "1", 1);
    setenv("SIM_BATTERY", "57", 1);

    new_game(0, 0, 1);                                  /* a game against a friend */
    app_ui_set_sleep_ms(1000, 3000);
    lv_display_trigger_activity(NULL);
    run(500);
    CHECK(app_ui_sleep_level() == 0 && hal_display_sim_brightness() == 100);
    run(800);
    CHECK(app_ui_sleep_level() == 1 && hal_display_sim_brightness() == 25);
    tap_point(centre_of("h3"));                         /* dimmed: a touch wakes it */
    CHECK(app_ui_sleep_level() == 0 && hal_display_sim_brightness() == 100);
    run(3300);
    CHECK(app_ui_sleep_level() == 2 && hal_display_sim_brightness() == 0);
    tap_point(centre_of("e2"));                         /* off: the touch only wakes */
    CHECK(app_ui_sleep_level() == 0 && hal_display_sim_brightness() == 100);
    CHECK(board_view_selected(ui->board) == -1);
    play("e2e4");                                       /* then the board works */
    CHECK(cc_ply_count(ui->game) == 1);
    app_ui_set_sleep_ms(2 * 60 * 1000, 5 * 60 * 1000);

    /* On USB it cannot switch off: the box says so. */
    open_menu();
    tap_obj(ui->menu_power);
    run(100);
    CHECK(ui->menu == NULL && ui->power != NULL && ui->power_yes == NULL);
    shot("38_power_usb");
    tap_obj(ui->power_no);
    run(100);
    CHECK(ui->power == NULL);
    /* On battery: asked, then switched off (the sim stays on and says so). */
    setenv("SIM_ON_USB", "0", 1);
    open_menu();
    tap_obj(ui->menu_power);
    run(100);
    CHECK(ui->power != NULL && ui->power_yes != NULL);
    shot("39_power_ask");
    int offs = hal_power_sim_offs();
    tap_obj(ui->power_yes);
    run(100);
    CHECK(hal_power_sim_offs() == offs + 1);
    CHECK(ui->power != NULL && ui->power_yes == NULL);  /* "still on" */
    tap_obj(ui->power_no);
    run(100);
    CHECK(ui->power == NULL);

    unsetenv("SIM_BATTERY");                            /* no battery: nothing shown */
    run(10200);
    CHECK(hidden(ui->battery));
}

/* Updates: the menu asks GitHub; a newer release can be installed, and the
 * Tab5 restarts into it. */
#define REL(tag) "{\"tag_name\":\"" tag "\",\"draft\":false,\"prerelease\":false,\"body\":\"Faster hints.\"," \
    "\"assets\":[{\"name\":\"lichess_tab5.bin\",\"size\":2380864,\"browser_download_url\":" \
    "\"https://github.com/vezzini/Lichess-Tab5/releases/download/" tag "/lichess_tab5.bin\"}]}"

static bool update_settled(void)
{
    update_status_t st;
    update_status(&st);
    return st.state != UPDATE_CHECKING && st.state != UPDATE_INSTALLING;
}

static void test_updates(void)
{
    setenv("SIM_VERSION", "0.6.0", 1);
    fake_http_reset();
    fake_http_reply_for("/releases/latest", 200, REL("v0.6.0"));
    open_menu();
    CHECK(ui->menu_update != NULL);
    tap_obj(ui->menu_update);
    CHECK(ui->menu == NULL && ui->update != NULL);
    CHECK(wait_until(update_settled));
    run(200);
    CHECK(strstr(lv_label_get_text(ui->update_text), "version 0.6.0, the newest") != NULL);
    CHECK(ui->update_yes == NULL && ui->update_no != NULL);
    tap_obj(ui->update_no);
    run(100);
    CHECK(ui->update == NULL);

    fake_http_reset();
    fake_http_reply_for("/releases/latest", 200, REL("v0.7.0"));
    open_menu();
    tap_obj(ui->menu_update);
    CHECK(wait_until(update_settled));
    run(200);
    CHECK(strstr(lv_label_get_text(ui->update_text), "Version 0.7.0 is out; this is 0.6.0.\n\nFaster hints.") != NULL);
    CHECK(ui->update_yes != NULL && !disabled(ui->update_yes));
    shot("41_update");
    int restarts = hal_ota_sim_restarts();
    tap_obj(ui->update_yes);
    run(100);
    CHECK(ui->update_yes == NULL && ui->update_no == NULL);     /* no buttons while it installs */
    CHECK(!hidden(ui->update_bar));
    shot("42_update_installing");
    CHECK(wait_until(update_settled));
    run(200);
    CHECK(hal_ota_sim_restarts() == restarts + 1);
    /* The sim does not restart: the box says it starts next time. */
    CHECK(strstr(lv_label_get_text(ui->update_text), "it starts with the next restart") != NULL);
    tap_obj(ui->update_no);
    run(100);
    CHECK(ui->update == NULL);

    fake_http_reset();                                  /* GitHub away */
    open_menu();
    tap_obj(ui->menu_update);
    CHECK(wait_until(update_settled));
    run(200);
    CHECK(strncmp(lv_label_get_text(ui->update_text), "No update: ", 11) == 0);
    tap_obj(ui->update_no);
    run(100);
    CHECK(ui->update == NULL);
    unsetenv("SIM_VERSION");
}

/* A start after a crash says so (SIM_CRASH, set before app_ui_create). */
static void test_crash_box(void)
{
    CHECK(ui->power != NULL);
    CHECK(app_ui_sleep_level() == 0);
    shot("40_crash");
    tap_obj(ui->power_no);
    run(100);
    CHECK(ui->power == NULL);
    unsetenv("SIM_CRASH");
}

int main(void)
{
    char dir[] = "/tmp/app_ui_test.XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("TAB5_DATA_DIR", dir, 1);
    setenv("SIM_WEB_PORT", "18472", 1);                 /* the account box's page */
    setenv("SIM_WIFI_FAKE", "1", 1);                    /* networks to pick from */
    CHECK(hal_storage_init());

    engine_job_seed(1);
    engine_eval_set_interval_ms(0);
    harness_init();
    setenv("SIM_CRASH", "It restarted after a panic (LoadProhibited) in task lvgl, at 0x40012345.", 1);
    app_ui_create("Test");
    ui = app_ui_handles();
    run(50);

    test_crash_box();
    test_start();
    test_moves_and_undo();
    test_checkmate();
    test_new_game_dialog();
    test_draw_then_new_game();
    test_long_game_scrolls();
    test_vs_computer();
    test_computer_plays_white();
    test_lichess_needs_sign_in();
    test_vs_lichess();
    test_leave_lichess();
    test_online();
    test_challenges();
    test_resume();
    test_puzzle();
    test_tv();
    test_analysis();
    test_review();
    test_sounds();
    test_board_theme();
    test_power();
    test_updates();
    test_wifi();
    test_account_box();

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
