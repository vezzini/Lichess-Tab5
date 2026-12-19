// Headless tests for src/board_view: a display without a window and a scripted
// virtual finger drive the real LVGL input path (pressed / pressing / released /
// clicked). With BOARD_TEST_SHOTS=<dir>, also writes PPM screenshots for review.
#include "board_view/board_view.h"
#include "chess_core/chess_core.h"
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

/* ---- fake clock, display and finger ------------------------------------- */

static uint32_t g_ms;
static uint32_t tick_cb(void) { return g_ms; }

static lv_point_t g_pt;
static bool g_pressed;
static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = g_pt;
    data->state = g_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    (void)area; (void)px;
    lv_display_flush_ready(disp);
}

static void run(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        g_ms += 10;
        lv_timer_handler();
    }
}

static board_view_t *g_bv;
static cc_game_t *g_game;
static char g_last_san[CC_SAN_MAX];
static int g_moves;

static void on_move(board_view_t *bv, const char *san, void *user)
{
    (void)bv; (void)user;
    snprintf(g_last_san, sizeof(g_last_san), "%s", san);
    g_moves++;
}

static int sq(const char *s) { return CC_SQ(s[0] - 'a', s[1] - '1'); }

static lv_point_t centre_of(int square)
{
    int32_t x, y;
    board_view_square_pos(g_bv, square, &x, &y);
    lv_area_t a;
    lv_obj_get_coords(board_view_obj(g_bv), &a);
    lv_point_t p = { a.x1 + x + BOARD_VIEW_SQ_PX / 2, a.y1 + y + BOARD_VIEW_SQ_PX / 2 };
    return p;
}

static void tap_point(lv_point_t p)
{
    g_pt = p;
    run(50);
    g_pressed = true;
    run(80);
    g_pressed = false;
    run(80);
}
static void tap(const char *s) { tap_point(centre_of(sq(s))); }

static void drag(const char *from, const char *to)
{
    lv_point_t a = centre_of(sq(from)), b = centre_of(sq(to));
    g_pt = a;
    run(50);
    g_pressed = true;
    run(60);
    for (int i = 1; i <= 6; i++) {
        g_pt.x = a.x + (b.x - a.x) * i / 6;
        g_pt.y = a.y + (b.y - a.y) * i / 6;
        run(40);
    }
    g_pressed = false;
    run(80);
}

static void set_position(const char *fen)
{
    if (fen) CHECK(cc_set_fen(g_game, fen)); else cc_reset(g_game);
    board_view_refresh(g_bv);
    run(30);
}

static void play_uci(const char *const *moves, int n)
{
    for (int i = 0; i < n; i++) CHECK(cc_move_uci(g_game, moves[i], NULL, 0));
    board_view_refresh(g_bv);
    run(30);
}

/* ---- screenshots -------------------------------------------------------- */

static void shot(const char *name)
{
    const char *dir = getenv("BOARD_TEST_SHOTS");
    if (!dir) return;
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!buf) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%u %u\n255\n", (unsigned)buf->header.w, (unsigned)buf->header.h);
        for (uint32_t y = 0; y < buf->header.h; y++) {
            const uint8_t *row = buf->data + y * buf->header.stride;
            for (uint32_t x = 0; x < buf->header.w; x++) {
                const uint8_t px[3] = { row[x * 3 + 2], row[x * 3 + 1], row[x * 3] };
                fwrite(px, 1, 3, f);
            }
        }
        fclose(f);
    }
    lv_draw_buf_destroy(buf);
}

/* ---- tests -------------------------------------------------------------- */

static void test_tap_tap_and_drag(void)
{
    set_position(NULL);
    CHECK(board_view_selected(g_bv) == -1);

    tap("e2");
    CHECK(board_view_selected(g_bv) == sq("e2"));
    CHECK(board_view_targets(g_bv) == ((1ULL << sq("e3")) | (1ULL << sq("e4"))));
    shot("01_e2_selected");

    tap("e4");
    CHECK(g_moves == 1 && strcmp(g_last_san, "e4") == 0);
    CHECK(cc_piece_at(g_game, sq("e4")) == CC_WP);
    CHECK(board_view_selected(g_bv) == -1);

    drag("g8", "f6");                                   /* black, by drag & drop */
    CHECK(g_moves == 2 && strcmp(g_last_san, "Nf6") == 0);
    CHECK(cc_piece_at(g_game, sq("f6")) == CC_BN);

    tap("f6");                                          /* not white's piece: nothing */
    CHECK(board_view_selected(g_bv) == -1);

    drag("d2", "d5");                                   /* illegal drop */
    CHECK(g_moves == 2);
    CHECK(cc_piece_at(g_game, sq("d2")) == CC_WP);
    CHECK(board_view_selected(g_bv) == sq("d2"));       /* piece back, still selected */
    tap("d2");                                          /* second tap deselects */
    CHECK(board_view_selected(g_bv) == -1);

    tap("b1");
    tap("c3");
    CHECK(g_moves == 3 && strcmp(g_last_san, "Nc3") == 0);

    tap("e7");                                          /* reselect: e7, then d7 */
    tap("d7");
    CHECK(board_view_selected(g_bv) == sq("d7"));
    tap("h4");                                          /* empty, not a target: deselect */
    CHECK(board_view_selected(g_bv) == -1);
}

static void test_capture_and_check_visuals(void)
{
    static const char *const moves[] = { "e2e4", "d7d5" };
    set_position(NULL);
    play_uci(moves, 2);
    tap("e4");
    CHECK(board_view_targets(g_bv) == ((1ULL << sq("e5")) | (1ULL << sq("d5"))));
    shot("02_capture_ring");
    tap("d5");
    CHECK(strcmp(g_last_san, "exd5") == 0);

    static const char *const check_moves[] = { "e2e4", "f7f5", "d1h5" };
    set_position(NULL);
    play_uci(check_moves, 3);
    CHECK(cc_in_check(g_game));
    tap("g7");
    CHECK(board_view_targets(g_bv) == (1ULL << sq("g6")));
    shot("03_check");
    tap("g6");
    CHECK(strcmp(g_last_san, "g6") == 0);
}

static void test_castling(void)
{
    set_position("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    tap("e1");
    CHECK(board_view_targets(g_bv) & (1ULL << sq("g1")));
    tap("g1");
    CHECK(strcmp(g_last_san, "O-O") == 0);
    drag("e8", "c8");
    CHECK(strcmp(g_last_san, "O-O-O") == 0);
    CHECK(cc_piece_at(g_game, sq("d8")) == CC_BR);
}

static void test_promotion(void)
{
    set_position("8/4P3/8/8/8/8/k7/4K3 w - - 0 1");
    int moves_before = g_moves;
    tap("e7");
    tap("e8");
    CHECK(board_view_promotion_pending(g_bv));
    CHECK(g_moves == moves_before);                     /* nothing played yet */
    shot("04_promotion");
    tap("e7");                                          /* 2nd button: knight (Q, N, R, B downwards) */
    CHECK(!board_view_promotion_pending(g_bv));
    CHECK(strcmp(g_last_san, "e8=N") == 0);
    CHECK(cc_piece_at(g_game, sq("e8")) == CC_WN);

    set_position("8/4P3/8/8/8/8/k7/4K3 w - - 0 1");
    drag("e7", "e8");
    CHECK(board_view_promotion_pending(g_bv));
    tap("a1");                                          /* outside the picker: cancel */
    CHECK(!board_view_promotion_pending(g_bv));
    CHECK(cc_piece_at(g_game, sq("e7")) == CC_WP);
    CHECK(board_view_selected(g_bv) == -1);

    set_position("4k3/8/8/8/8/8/p7/4K3 b - - 0 1");    /* black promotes at the bottom */
    tap("a2");
    tap("a1");
    CHECK(board_view_promotion_pending(g_bv));
    tap("a1");                                          /* first button: queen */
    CHECK(strcmp(g_last_san, "a1=Q+") == 0);
}

static void test_flip_and_disable(void)
{
    set_position(NULL);
    board_view_set_flipped(g_bv, true);
    CHECK(board_view_flipped(g_bv));
    int32_t x, y;
    board_view_square_pos(g_bv, sq("h1"), &x, &y);
    CHECK(x == 0 && y == 0);                            /* black at the bottom: h1 top-left */
    board_view_square_pos(g_bv, sq("a8"), &x, &y);
    CHECK(x == 7 * BOARD_VIEW_SQ_PX && y == 7 * BOARD_VIEW_SQ_PX);
    shot("05_flipped");
    tap("e2");
    CHECK(board_view_selected(g_bv) == sq("e2"));
    tap("e4");
    CHECK(strcmp(g_last_san, "e4") == 0);
    board_view_set_flipped(g_bv, false);

    board_view_set_input_enabled(g_bv, false);
    tap("e7");
    CHECK(board_view_selected(g_bv) == -1);
    board_view_set_input_enabled(g_bv, true);
    tap("e7");
    CHECK(board_view_selected(g_bv) == sq("e7"));
}

int main(void)
{
    lv_init();
    lv_tick_set_cb(tick_cb);

    lv_display_t *disp = lv_display_create(1280, 720);
    static uint8_t buf[1280 * 72 * 2];
    lv_display_set_buffers(disp, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_cb);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x161512), 0);

    g_game = cc_new();
    g_bv = board_view_create(scr, g_game);
    board_view_set_move_cb(g_bv, on_move, NULL);
    run(50);

    test_tap_tap_and_drag();
    test_capture_and_check_visuals();
    test_castling();
    test_promotion();
    test_flip_and_disable();

    board_view_delete(g_bv);
    cc_free(g_game);
    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all board_view tests passed\n");
    return 0;
}
