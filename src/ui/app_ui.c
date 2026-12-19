#include "app_ui.h"
#include "app_ui_internal.h"
#include "engine/engine_job.h"
#include "games/game_store.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The game screen: the board (board_view) on the left; the 560 px side panel
 * on the right shows the game status, the move list and the New / Undo / Flip
 * buttons, with the network status below.
 *
 * - New opens a dialog: play a friend on this board (hot-seat) or the
 *   computer (engine/engine.h), with the player's colour and a level 1..8.
 * - Against the computer the engine runs on a background thread
 *   (engine/engine_job.h); a 100 ms LVGL timer picks up its move, so LVGL is
 *   only touched from its own task. An engine error shows a Retry button.
 * - Games are saved as PGN (games/game_store.h) when they end and when a new
 *   game is started; a game keeps its file if it goes on after an undo. */

#define PANEL_TEXT   0xBABABA
#define PANEL_MUTED  0x999999
#define PANEL_BG     0x262421
#define BUTTON_BG    0x3A3936
#define CURRENT_BG   0x4A4844   /* the last move in the list */
#define ACCENT       0x629924
#define GAME_OVER    0xE8C547
#define ERROR_RED    0xCC3333
#define FONT         (&lv_font_montserrat_28)

typedef enum { MODE_FRIEND, MODE_COMPUTER } game_mode_t;
typedef enum { PICK_WHITE, PICK_RANDOM, PICK_BLACK } color_pick_t;

static app_ui_handles_t s_ui;
static lv_obj_t *s_net_status;
static lv_obj_t *s_current;     /* move-list label of the last move */
static char s_file[GAME_STORE_NAME_MAX];   /* the current game's file, "" until saved */

/* The game being played. */
static game_mode_t s_mode = MODE_FRIEND;
static cc_color_t s_human = CC_WHITE;      /* against the computer */
static int s_level = 3;
static const engine_provider_t *s_engine = &engine_stockfish;
static bool s_thinking;
static char s_engine_err[96];               /* last engine error, "" if none */

/* What the new-game dialog shows selected (the last choices). */
static game_mode_t s_pick_mode = MODE_COMPUTER;
static color_pick_t s_pick_color = PICK_WHITE;
static int s_pick_level = 3;

const app_ui_handles_t *app_ui_handles(void) { return &s_ui; }
const char *app_ui_game_file(void) { return s_file; }
bool app_ui_engine_thinking(void) { return s_thinking; }
void app_ui_set_engine(const engine_provider_t *engine) { s_engine = engine ? engine : &engine_stockfish; }

static void update_panel(void);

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

/* ---- saving ------------------------------------------------------------- */

static void save_game(void)
{
    if (cc_ply_count(s_ui.game) == 0) return;
    char engine_name[64];
    cc_pgn_tags_t tags = { .event = "Hot-seat game", .round = "-", .white = "White", .black = "Black" };
    if (s_mode == MODE_COMPUTER) {
        snprintf(engine_name, sizeof(engine_name), "Computer level %d (%s)", s_level, s_engine->name);
        tags.event = "Game vs computer";
        tags.white = s_human == CC_WHITE ? "Player" : engine_name;
        tags.black = s_human == CC_BLACK ? "Player" : engine_name;
    }
    if (game_store_save(s_ui.game, &tags, s_file)) {
        lv_label_set_text_fmt(s_ui.saved, "Saved as %s", s_file);
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(PANEL_MUTED), 0);
    } else {
        lv_label_set_text(s_ui.saved, "Could not save the game");
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(ERROR_RED), 0);
    }
}

/* ---- the computer's moves ----------------------------------------------- */

static bool computer_to_move(void)
{
    return s_mode == MODE_COMPUTER && cc_status(s_ui.game) == CC_ONGOING &&
           cc_side_to_move(s_ui.game) != s_human;
}

static void stop_engine(void)
{
    engine_job_cancel();
    s_thinking = false;
    s_engine_err[0] = '\0';
}

static void maybe_start_engine(void)
{
    if (!computer_to_move() || s_thinking || s_engine_err[0]) return;
    char fen[100];
    cc_get_fen(s_ui.game, fen, sizeof(fen));
    s_thinking = true;
    engine_job_start(s_engine, fen, s_level);
    update_panel();
}

static void after_move(void)
{
    update_panel();
    if (cc_status(s_ui.game) != CC_ONGOING) save_game();
    else maybe_start_engine();
}

static void poll_engine(lv_timer_t *t)
{
    (void)t;
    if (!s_thinking) return;
    engine_move_t move;
    char err[96];
    engine_job_state_t st = engine_job_poll(&move, err, sizeof(err));
    if (st == ENGINE_JOB_DONE) {
        s_thinking = false;
        if (cc_move_uci(s_ui.game, move.uci, NULL, 0)) {
            board_view_refresh(s_ui.board);
            after_move();
        } else {
            snprintf(s_engine_err, sizeof(s_engine_err), "%s sent an illegal move (%s)", s_engine->name, move.uci);
            update_panel();
        }
    } else if (st == ENGINE_JOB_FAILED) {
        s_thinking = false;
        snprintf(s_engine_err, sizeof(s_engine_err), "%s", err);
        update_panel();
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
    const char *check = cc_in_check(g) ? "\nCheck!" : "";
    uint32_t color = PANEL_TEXT;
    if (st == CC_CHECKMATE) {
        lv_label_set_text_fmt(s_ui.status, "Checkmate: %s wins\n%s", white ? "Black" : "White", cc_result(g));
        color = GAME_OVER;
    } else if (st != CC_ONGOING) {
        lv_label_set_text_fmt(s_ui.status, "%s\n%s", cc_status_text(st), cc_result(g));
        color = GAME_OVER;
    } else if (s_mode == MODE_FRIEND) {
        lv_label_set_text_fmt(s_ui.status, "%s to move%s", white ? "White" : "Black", check);
    } else if (s_engine_err[0]) {
        lv_label_set_text_fmt(s_ui.status, "Engine error: %s", s_engine_err);
        color = ERROR_RED;
    } else if (computer_to_move()) {
        lv_label_set_text_fmt(s_ui.status, "Computer (level %d) is thinking...", s_level);
    } else {
        lv_label_set_text_fmt(s_ui.status, "Your move (vs level %d)%s", s_level, check);
    }
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(color), 0);
    board_view_set_input_enabled(s_ui.board, st == CC_ONGOING && !computer_to_move());

    /* Undo takes back the player's last move (and the reply to it). */
    int n = cc_ply_count(g);
    bool can_undo = s_mode == MODE_FRIEND ? n > 0 : n >= (s_human == CC_WHITE ? 1 : 2);
    set_enabled(s_ui.undo, can_undo);
    lv_obj_update_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN, s_engine_err[0] == '\0' || st != CC_ONGOING);
    sync_moves();
}

static void on_move(board_view_t *bv, const char *san, void *user)
{
    (void)bv; (void)san; (void)user;
    after_move();
}

static void undo_clicked(lv_event_t *e)
{
    (void)e;
    if (s_mode == MODE_FRIEND) {
        if (!cc_undo(s_ui.game)) return;
    } else {
        stop_engine();
        if (!cc_undo(s_ui.game)) return;
        while (cc_ply_count(s_ui.game) > 0 && cc_side_to_move(s_ui.game) != s_human) cc_undo(s_ui.game);
    }
    board_view_refresh(s_ui.board);
    update_panel();
    maybe_start_engine();       /* the computer opens as white */
}

static void retry_clicked(lv_event_t *e)
{
    (void)e;
    s_engine_err[0] = '\0';
    update_panel();
    maybe_start_engine();
}

static void flip_clicked(lv_event_t *e)
{
    (void)e;
    board_view_set_flipped(s_ui.board, !board_view_flipped(s_ui.board));
}

static void start_game(game_mode_t mode, color_pick_t pick, int level)
{
    save_game();
    s_file[0] = '\0';
    stop_engine();
    s_mode = mode;
    s_level = level;
    if (pick == PICK_RANDOM) s_human = (lv_tick_get() & 1) ? CC_BLACK : CC_WHITE;
    else s_human = pick == PICK_BLACK ? CC_BLACK : CC_WHITE;
    cc_reset(s_ui.game);
    board_view_set_flipped(s_ui.board, mode == MODE_COMPUTER && s_human == CC_BLACK);
    board_view_refresh(s_ui.board);
    update_panel();
    maybe_start_engine();
}

/* ---- new-game dialog ---------------------------------------------------- */

static void style_choice(lv_obj_t *b, bool on)
{
    lv_obj_set_style_bg_color(b, lv_color_hex(on ? ACCENT : BUTTON_BG), 0);
}

static void sync_dialog(void)
{
    for (int i = 0; i < 2; i++) style_choice(s_ui.opponent[i], (int)s_pick_mode == i);
    for (int i = 0; i < 3; i++) {
        style_choice(s_ui.color[i], (int)s_pick_color == i);
        set_enabled(s_ui.color[i], s_pick_mode == MODE_COMPUTER);
    }
    for (int i = 0; i < ENGINE_LEVEL_MAX; i++) {
        style_choice(s_ui.level[i], s_pick_level == i + 1);
        set_enabled(s_ui.level[i], s_pick_mode == MODE_COMPUTER);
    }
}

static void choice_clicked(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target(e);
    for (int i = 0; i < 2; i++) if (b == s_ui.opponent[i]) s_pick_mode = (game_mode_t)i;
    for (int i = 0; i < 3; i++) if (b == s_ui.color[i]) s_pick_color = (color_pick_t)i;
    for (int i = 0; i < ENGINE_LEVEL_MAX; i++) if (b == s_ui.level[i]) s_pick_level = i + 1;
    sync_dialog();
}

static void close_dialog(void)
{
    lv_msgbox_close_async(s_ui.dialog);
    s_ui.dialog = s_ui.start = s_ui.cancel = NULL;
    memset(s_ui.opponent, 0, sizeof(s_ui.opponent));
    memset(s_ui.color, 0, sizeof(s_ui.color));
    memset(s_ui.level, 0, sizeof(s_ui.level));
}

static void dialog_clicked(lv_event_t *e)
{
    bool start = (bool)(uintptr_t)lv_event_get_user_data(e);
    close_dialog();
    if (start) start_game(s_pick_mode, s_pick_color, s_pick_level);
}

static void style_dialog_button(lv_obj_t *b, int32_t w, lv_event_cb_t cb, void *user)
{
    lv_obj_set_size(b, w, 64);
    lv_obj_set_style_bg_color(b, lv_color_hex(BUTTON_BG), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
}

static lv_obj_t *dialog_button(lv_obj_t *parent, const char *text, int32_t w, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = lv_button_create(parent);
    style_dialog_button(b, w, cb, user);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *dialog_row(lv_obj_t *parent, const char *caption)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_t *l = lv_label_create(row);
    lv_label_set_text(l, caption);
    lv_obj_set_width(l, 160);
    return row;
}

static void new_game_clicked(lv_event_t *e)
{
    (void)e;
    lv_obj_t *mb = lv_msgbox_create(NULL);       /* modal: blocks the board */
    s_ui.dialog = mb;
    lv_obj_set_style_text_font(mb, FONT, 0);
    lv_obj_set_width(mb, 900);
    lv_obj_set_style_bg_color(mb, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_style_text_color(mb, lv_color_hex(PANEL_TEXT), 0);
    lv_obj_set_style_border_width(mb, 0, 0);
    lv_obj_set_style_radius(mb, 12, 0);
    lv_obj_t *title = lv_msgbox_add_title(mb, "New game");
    lv_obj_set_style_text_color(title, lv_color_hex(PANEL_TEXT), 0);
    lv_obj_t *header = lv_msgbox_get_header(mb);
    lv_obj_set_style_bg_color(header, lv_color_hex(BUTTON_BG), 0);
    lv_obj_set_style_pad_hor(header, 16, 0);

    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_hor(content, 16, 0);
    lv_obj_set_style_pad_ver(content, 16, 0);
    lv_obj_set_style_pad_row(content, 14, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);

    static const char *const opp[] = { "Friend", "Computer" };
    static const char *const col[] = { "White", "Random", "Black" };
    lv_obj_t *row = dialog_row(content, "Opponent");
    for (int i = 0; i < 2; i++) s_ui.opponent[i] = dialog_button(row, opp[i], 200, choice_clicked, NULL);
    row = dialog_row(content, "You play");
    for (int i = 0; i < 3; i++) s_ui.color[i] = dialog_button(row, col[i], 160, choice_clicked, NULL);
    row = dialog_row(content, "Level");
    for (int i = 0; i < ENGINE_LEVEL_MAX; i++) {
        char t[4];
        snprintf(t, sizeof(t), "%d", i + 1);
        s_ui.level[i] = dialog_button(row, t, 72, choice_clicked, NULL);
    }
    if (cc_status(s_ui.game) == CC_ONGOING && cc_ply_count(s_ui.game) > 0) {
        lv_obj_t *note = lv_label_create(content);
        lv_label_set_text(note, "The current game will be saved.");
        lv_obj_set_style_text_color(note, lv_color_hex(PANEL_MUTED), 0);
    }

    s_ui.cancel = lv_msgbox_add_footer_button(mb, "Cancel");    /* creates the footer */
    s_ui.start = lv_msgbox_add_footer_button(mb, "Start");
    style_dialog_button(s_ui.cancel, 200, dialog_clicked, (void *)(uintptr_t)false);
    style_dialog_button(s_ui.start, 200, dialog_clicked, (void *)(uintptr_t)true);
    lv_obj_t *footer = lv_msgbox_get_footer(mb);
    lv_obj_set_height(footer, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(footer, 12, 0);
    lv_obj_set_style_bg_color(footer, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_style_bg_color(s_ui.start, lv_color_hex(ACCENT), 0);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    sync_dialog();
}

/* ---- layout ------------------------------------------------------------- */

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
    s_ui.retry = panel_button(buttons, LV_SYMBOL_REFRESH " Retry", retry_clicked);
    s_ui.flip = panel_button(buttons, LV_SYMBOL_LOOP " Flip", flip_clicked);
    lv_obj_set_style_bg_color(s_ui.retry, lv_color_hex(ERROR_RED), 0);
    lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);

    s_ui.saved = panel_label(panel, FONT, PANEL_MUTED);
    lv_label_set_long_mode(s_ui.saved, LV_LABEL_LONG_DOT);
    lv_label_set_text(s_ui.saved, "");

    s_net_status = panel_label(panel, FONT, PANEL_MUTED);
    lv_label_set_text_fmt(s_net_status, "%s\nNetwork: checking...", platform_name);

    lv_timer_create(poll_engine, 100, NULL);
    update_panel();
}

void app_ui_set_status(const char *text, bool ok)
{
    if (!s_net_status) return;
    lv_label_set_text(s_net_status, text);
    lv_obj_set_style_text_color(s_net_status, lv_color_hex(ok ? ACCENT : ERROR_RED), 0);
}
