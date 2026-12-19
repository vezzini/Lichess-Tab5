#include "app_ui.h"
#include "lvgl.h"
#include "board_view/board_view.h"
#include "chess_core/chess_core.h"
#include <stdio.h>

/* Start-up screen: the interactive board (board_view) on the left and the
 * 560 px side panel on the right. M1 preview: two players on one device;
 * move list, undo and new game come with the hot-seat step. */

#define PANEL_TEXT   0xBABABA
#define PANEL_MUTED  0x999999

static cc_game_t *s_game;
static board_view_t *s_board;
static lv_obj_t *s_game_status;
static lv_obj_t *s_last_move;
static lv_obj_t *s_net_status;

static void update_panel(void)
{
    cc_status_t st = cc_status(s_game);
    bool white = cc_side_to_move(s_game) == CC_WHITE;
    if (st == CC_CHECKMATE) {
        lv_label_set_text_fmt(s_game_status, "Checkmate: %s wins", white ? "Black" : "White");
    } else if (st != CC_ONGOING) {
        lv_label_set_text(s_game_status, cc_status_text(st));
    } else {
        lv_label_set_text_fmt(s_game_status, "%s%s to move", cc_in_check(s_game) ? "Check! " : "",
                              white ? "White" : "Black");
    }
    board_view_set_input_enabled(s_board, st == CC_ONGOING);

    int n = cc_ply_count(s_game);
    if (n == 0) {
        lv_label_set_text(s_last_move, "");
    } else {
        int ply = n - 1;
        bool black_moved = cc_side_to_move(s_game) == CC_WHITE;
        lv_label_set_text_fmt(s_last_move, "Last move: %d.%s %s", cc_move_number_of(s_game, ply),
                              black_moved ? ".." : "", cc_san_at(s_game, ply));
    }
}

static void on_move(board_view_t *bv, const char *san, void *user)
{
    (void)bv; (void)san; (void)user;
    update_panel();
}

static void flip_clicked(lv_event_t *e)
{
    (void)e;
    board_view_set_flipped(s_board, !board_view_flipped(s_board));
}

static lv_obj_t *panel_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

void app_ui_create(const char *platform_name)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x161512), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    if (!s_game) s_game = cc_new();
    s_board = board_view_create(scr, s_game);
    lv_obj_align(board_view_obj(s_board), LV_ALIGN_LEFT_MID, 0, 0);
    board_view_set_move_cb(s_board, on_move, NULL);

    lv_obj_t *panel = lv_obj_create(scr);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 1280 - BOARD_VIEW_SIZE_PX, BOARD_VIEW_SIZE_PX);
    lv_obj_align(panel, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_pad_all(panel, 32, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 16, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = panel_label(panel, &lv_font_montserrat_48, PANEL_TEXT);
    lv_label_set_text(title, "Lichess-Tab5");

    lv_obj_t *sub = panel_label(panel, &lv_font_montserrat_28, PANEL_MUTED);
    lv_label_set_text_fmt(sub, "Two players, one board\n%s", platform_name);

    s_game_status = panel_label(panel, &lv_font_montserrat_28, PANEL_TEXT);
    s_last_move = panel_label(panel, &lv_font_montserrat_28, PANEL_MUTED);

    lv_obj_t *flip = lv_button_create(panel);
    lv_obj_set_size(flip, 200, 64);
    lv_obj_set_style_bg_color(flip, lv_color_hex(0x3A3936), 0);
    lv_obj_add_event_cb(flip, flip_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *flip_lbl = lv_label_create(flip);
    lv_label_set_text(flip_lbl, LV_SYMBOL_REFRESH "  Flip");
    lv_obj_set_style_text_font(flip_lbl, &lv_font_montserrat_28, 0);
    lv_obj_center(flip_lbl);

    s_net_status = panel_label(panel, &lv_font_montserrat_28, PANEL_MUTED);
    lv_label_set_text(s_net_status, "Network: checking...");

    update_panel();
}

void app_ui_set_status(const char *text, bool ok)
{
    if (!s_net_status) return;
    lv_label_set_text(s_net_status, text);
    lv_obj_set_style_text_color(s_net_status, lv_color_hex(ok ? 0x629924 : 0xCC3333), 0);
}
