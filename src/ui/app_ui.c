#include "app_ui.h"
#include "app_ui_internal.h"
#include "games/game_store.h"
#include <stdint.h>
#include <stdio.h>

/* Start-up screen, M1 hot-seat: two players share the board (board_view) on
 * the left; the 560 px side panel on the right shows the game status, the move
 * list and the New game / Undo / Flip buttons, with the network status below.
 * Games are saved as PGN (games/game_store.h) when they end and when a new
 * game is started; a game keeps its file if it goes on after an undo. */

#define PANEL_TEXT   0xBABABA
#define PANEL_MUTED  0x999999
#define PANEL_BG     0x262421
#define BUTTON_BG    0x3A3936
#define CURRENT_BG   0x4A4844   /* the last move in the list */
#define GAME_OVER    0xE8C547
#define ERROR_RED    0xCC3333
#define FONT         (&lv_font_montserrat_28)

static app_ui_handles_t s_ui;
static lv_obj_t *s_net_status;
static lv_obj_t *s_current;     /* move-list label of the last move */
static char s_file[GAME_STORE_NAME_MAX];   /* the current game's file, "" until saved */

const app_ui_handles_t *app_ui_handles(void) { return &s_ui; }
const char *app_ui_game_file(void) { return s_file; }

/* ---- move list ---------------------------------------------------------- */

static lv_obj_t *move_label(lv_obj_t *row, int32_t width, uint32_t color)
{
    lv_obj_t *l = lv_label_create(row);
    lv_obj_set_width(l, width);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_pad_hor(l, 8, 0);
    lv_obj_set_style_pad_ver(l, 2, 0);
    lv_obj_set_style_radius(l, 4, 0);
    lv_label_set_text(l, "");
    return l;
}

static void add_row(void)
{
    lv_obj_t *row = lv_obj_create(s_ui.moves);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    move_label(row, 88, PANEL_MUTED);
    move_label(row, 170, PANEL_TEXT);
    move_label(row, 170, PANEL_TEXT);
}

const char *app_ui_move_cell(int row, int col)
{
    if (row < 0 || row >= (int)lv_obj_get_child_count(s_ui.moves) || col < 0 || col > 2) return NULL;
    return lv_label_get_text(lv_obj_get_child(lv_obj_get_child(s_ui.moves, row), col));
}

/* Bring the list in line with the game: rows are only added or removed at the
 * end, so only the last two rows can have changed. Games start from the
 * standard position (cc_new / cc_reset), so white's move opens every row. */
static void sync_moves(void)
{
    if (s_current) {
        lv_obj_set_style_bg_opa(s_current, LV_OPA_TRANSP, 0);
        s_current = NULL;
    }
    int n = cc_ply_count(s_ui.game);
    int rows = (n + 1) / 2;
    while ((int)lv_obj_get_child_count(s_ui.moves) > rows) lv_obj_delete(lv_obj_get_child(s_ui.moves, -1));
    while ((int)lv_obj_get_child_count(s_ui.moves) < rows) add_row();

    for (int r = rows >= 2 ? rows - 2 : 0; r < rows; r++) {
        lv_obj_t *row = lv_obj_get_child(s_ui.moves, r);
        lv_label_set_text_fmt(lv_obj_get_child(row, 0), "%d.", cc_move_number_of(s_ui.game, 2 * r));
        lv_label_set_text(lv_obj_get_child(row, 1), cc_san_at(s_ui.game, 2 * r));
        lv_label_set_text(lv_obj_get_child(row, 2), 2 * r + 1 < n ? cc_san_at(s_ui.game, 2 * r + 1) : "");
    }
    if (n > 0) {
        lv_obj_t *last = lv_obj_get_child(s_ui.moves, rows - 1);
        s_current = lv_obj_get_child(last, 1 + (n - 1) % 2);
        lv_obj_set_style_bg_color(s_current, lv_color_hex(CURRENT_BG), 0);
        lv_obj_set_style_bg_opa(s_current, LV_OPA_COVER, 0);
        lv_obj_update_layout(s_ui.moves);
        lv_obj_scroll_to_view(last, LV_ANIM_OFF);
    }
}

/* ---- status and buttons ------------------------------------------------- */

static void set_enabled(lv_obj_t *btn, bool on)
{
    if (on) lv_obj_remove_state(btn, LV_STATE_DISABLED);
    else lv_obj_add_state(btn, LV_STATE_DISABLED);
}

static void update_panel(void)
{
    cc_game_t *g = s_ui.game;
    cc_status_t st = cc_status(g);
    bool white = cc_side_to_move(g) == CC_WHITE;
    if (st == CC_CHECKMATE) {
        lv_label_set_text_fmt(s_ui.status, "Checkmate: %s wins\n%s", white ? "Black" : "White", cc_result(g));
    } else if (st != CC_ONGOING) {
        lv_label_set_text_fmt(s_ui.status, "%s\n%s", cc_status_text(st), cc_result(g));
    } else {
        lv_label_set_text_fmt(s_ui.status, "%s to move%s", white ? "White" : "Black",
                              cc_in_check(g) ? "\nCheck!" : "");
    }
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(st == CC_ONGOING ? PANEL_TEXT : GAME_OVER), 0);
    board_view_set_input_enabled(s_ui.board, st == CC_ONGOING);

    bool moved = cc_ply_count(g) > 0;
    set_enabled(s_ui.undo, moved);
    set_enabled(s_ui.new_game, moved);
    sync_moves();
}

static void save_game(void)
{
    if (cc_ply_count(s_ui.game) == 0) return;
    if (game_store_save(s_ui.game, s_file)) {
        lv_label_set_text_fmt(s_ui.saved, "Saved as %s", s_file);
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(PANEL_MUTED), 0);
    } else {
        lv_label_set_text(s_ui.saved, "Could not save the game");
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(ERROR_RED), 0);
    }
}

static void on_move(board_view_t *bv, const char *san, void *user)
{
    (void)bv; (void)san; (void)user;
    update_panel();
    if (cc_status(s_ui.game) != CC_ONGOING) save_game();
}

static void start_new_game(void)
{
    save_game();
    s_file[0] = '\0';
    cc_reset(s_ui.game);
    board_view_refresh(s_ui.board);
    update_panel();
}

static void confirm_clicked(lv_event_t *e)
{
    bool yes = (bool)(uintptr_t)lv_event_get_user_data(e);
    lv_msgbox_close_async(s_ui.confirm);
    s_ui.confirm = NULL;
    if (yes) start_new_game();
}

static void new_game_clicked(lv_event_t *e)
{
    (void)e;
    if (cc_status(s_ui.game) != CC_ONGOING) {   /* game over: nothing to lose */
        start_new_game();
        return;
    }
    lv_obj_t *mb = lv_msgbox_create(NULL);       /* modal: blocks the board */
    lv_obj_set_style_text_font(mb, FONT, 0);
    lv_obj_set_width(mb, 560);
    lv_obj_t *title = lv_msgbox_add_title(mb, "New game?");
    lv_obj_set_style_text_color(title, lv_color_hex(PANEL_TEXT), 0);
    lv_msgbox_add_text(mb, "This game will be saved and a new one started.");
    lv_obj_t *no = lv_msgbox_add_footer_button(mb, "Cancel");
    lv_obj_t *yes = lv_msgbox_add_footer_button(mb, "New game");
    lv_obj_t *footer = lv_msgbox_get_footer(mb);
    lv_obj_set_height(footer, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(footer, 12, 0);
    lv_obj_set_style_bg_color(mb, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_style_text_color(mb, lv_color_hex(PANEL_TEXT), 0);
    lv_obj_set_style_border_width(mb, 0, 0);
    lv_obj_set_style_radius(mb, 12, 0);
    lv_obj_t *header = lv_msgbox_get_header(mb);
    lv_obj_set_style_bg_color(header, lv_color_hex(BUTTON_BG), 0);
    lv_obj_set_style_pad_hor(header, 16, 0);
    lv_obj_set_style_pad_hor(lv_msgbox_get_content(mb), 16, 0);
    lv_obj_set_style_pad_ver(lv_msgbox_get_content(mb), 16, 0);
    lv_obj_set_style_bg_color(footer, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_size(no, 200, 64);
    lv_obj_set_size(yes, 200, 64);
    lv_obj_set_style_bg_color(no, lv_color_hex(BUTTON_BG), 0);
    lv_obj_set_style_bg_color(yes, lv_color_hex(0x629924), 0);
    lv_obj_set_style_shadow_width(no, 0, 0);
    lv_obj_set_style_shadow_width(yes, 0, 0);
    lv_obj_add_event_cb(no, confirm_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)false);
    lv_obj_add_event_cb(yes, confirm_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)true);
    s_ui.confirm = mb;
}

static void undo_clicked(lv_event_t *e)
{
    (void)e;
    if (!cc_undo(s_ui.game)) return;
    board_view_refresh(s_ui.board);
    update_panel();
}

static void flip_clicked(lv_event_t *e)
{
    (void)e;
    board_view_set_flipped(s_ui.board, !board_view_flipped(s_ui.board));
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

static lv_obj_t *panel_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, 64);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_bg_color(b, lv_color_hex(BUTTON_BG), 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, FONT, 0);
    lv_obj_center(l);
    return b;
}

void app_ui_create(const char *platform_name)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x161512), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    if (!s_ui.game) s_ui.game = cc_new();
    s_ui.board = board_view_create(scr, s_ui.game);
    lv_obj_align(board_view_obj(s_ui.board), LV_ALIGN_LEFT_MID, 0, 0);
    board_view_set_move_cb(s_ui.board, on_move, NULL);

    lv_obj_t *panel = lv_obj_create(scr);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 1280 - BOARD_VIEW_SIZE_PX, BOARD_VIEW_SIZE_PX);
    lv_obj_align(panel, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_pad_hor(panel, 32, 0);
    lv_obj_set_style_pad_ver(panel, 24, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 14, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = panel_label(panel, &lv_font_montserrat_48, PANEL_TEXT);
    lv_label_set_text(title, "Lichess-Tab5");

    s_ui.status = panel_label(panel, FONT, PANEL_TEXT);

    s_ui.moves = lv_obj_create(panel);
    lv_obj_remove_style_all(s_ui.moves);
    lv_obj_set_width(s_ui.moves, lv_pct(100));
    lv_obj_set_flex_grow(s_ui.moves, 1);
    lv_obj_set_flex_flow(s_ui.moves, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(s_ui.moves, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_style_bg_opa(s_ui.moves, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_ui.moves, 8, 0);
    lv_obj_set_style_pad_all(s_ui.moves, 10, 0);
    lv_obj_set_style_pad_row(s_ui.moves, 2, 0);
    lv_obj_set_style_text_font(s_ui.moves, FONT, 0);
    lv_obj_set_scroll_dir(s_ui.moves, LV_DIR_VER);

    lv_obj_t *buttons = lv_obj_create(panel);
    lv_obj_remove_style_all(buttons);
    lv_obj_set_size(buttons, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(buttons, 12, 0);
    s_ui.new_game = panel_button(buttons, LV_SYMBOL_PLUS " New", new_game_clicked);
    s_ui.undo = panel_button(buttons, LV_SYMBOL_LEFT " Undo", undo_clicked);
    s_ui.flip = panel_button(buttons, LV_SYMBOL_REFRESH " Flip", flip_clicked);

    s_ui.saved = panel_label(panel, FONT, PANEL_MUTED);
    lv_label_set_long_mode(s_ui.saved, LV_LABEL_LONG_DOT);
    lv_label_set_text(s_ui.saved, "");

    s_net_status = panel_label(panel, FONT, PANEL_MUTED);
    lv_label_set_text_fmt(s_net_status, "%s\nNetwork: checking...", platform_name);

    update_panel();
}

void app_ui_set_status(const char *text, bool ok)
{
    if (!s_net_status) return;
    lv_label_set_text(s_net_status, text);
    lv_obj_set_style_text_color(s_net_status, lv_color_hex(ok ? 0x629924 : ERROR_RED), 0);
}
