// board_view: see board_view.h.
//
// Structure: one container object (the board) receives all touch input; the 64
// square objects, their piece images, move dots and coordinate labels are not
// clickable, so tap-tap and drag & drop share one event handler. Dragging
// moves a copy of the piece on lv_layer_top(); the promotion picker is a modal
// overlay on top of the squares.
#include "board_view/board_view.h"
#include "board_view/pieces.h"
#include <stdlib.h>
#include <string.h>

#define SQ BOARD_VIEW_SQ_PX
#define DRAG_THRESHOLD_PX 8          /* finger movement before a press becomes a drag */

/* lichess "brown" theme */
#define COLOR_LASTMOVE  0x9BC700     /* mixed in at ~41 % */
#define COLOR_SELECTED  0x14551E     /* mixed in at 50 % */
#define COLOR_CHECK     0xE0281E     /* mixed in at ~55 % */
#define COLOR_MOVE_HINT 0x14551E     /* dots and capture rings, 50 % opacity */

typedef struct {
    lv_obj_t *bg;        /* square background, carries the highlight colour */
    lv_obj_t *piece;     /* lv_image */
    lv_obj_t *dot;       /* legal move to an empty square */
    lv_obj_t *ring;      /* legal capture */
    lv_obj_t *rank_lbl;  /* "1".."8" on the left edge */
    lv_obj_t *file_lbl;  /* "a".."h" on the bottom edge */
} cell_t;

struct board_view {
    lv_obj_t *obj;
    cc_game_t *game;
    cell_t cells[64];            /* by display position: row * 8 + col, row 0 at the top */
    bool flipped;
    bool input_enabled;
    int theme;                   /* index into THEMES */

    int selected;                /* square or -1 */
    int before_from, before_to;  /* the move before the game's start position, or -1 */
    int hint_from, hint_to;      /* a suggested move, or -1 */
    uint64_t targets;

    /* current press */
    int press_from;              /* own piece pressed (drag candidate), or -1 */
    bool press_was_selected;     /* the pressed piece was already selected */
    int press_target;            /* tap-tap: target square pressed, or -1 */
    lv_point_t press_point;
    bool dragging;
    lv_obj_t *drag_img;

    /* promotion picker */
    lv_obj_t *promo_overlay;
    int promo_from, promo_to;

    board_view_move_cb_t move_cb;
    void *move_cb_user;
};

/* Board colours: light and dark squares, and the hint (blue, or orange
 * where the squares are blue themselves). */
typedef struct {
    const char *name;
    uint32_t light, dark, hint;
} theme_t;

static const theme_t THEMES[] = {
    { "Brown",  0xF0D9B5, 0xB58863, 0x2F7FD8 },
    { "Blue",   0xDEE3E6, 0x8CA2AD, 0xE8862A },
    { "Green",  0xEEEED2, 0x769656, 0x2F7FD8 },
    { "Grey",   0xDCDCDC, 0x9A9A9A, 0x2F7FD8 },
    { "Purple", 0xE6DDF0, 0x9C82B8, 0x2F7FD8 },
};
#define THEME_COUNT ((int)(sizeof(THEMES) / sizeof(THEMES[0])))

int board_view_theme_count(void) { return THEME_COUNT; }

const char *board_view_theme_name(int theme)
{
    return theme >= 0 && theme < THEME_COUNT ? THEMES[theme].name : NULL;
}

/* ---- geometry ----------------------------------------------------------- */

static int square_at(const board_view_t *bv, int row, int col)
{
    return bv->flipped ? CC_SQ(7 - col, row) : CC_SQ(col, 7 - row);
}

static void square_to_rc(const board_view_t *bv, int sq, int *row, int *col)
{
    if (bv->flipped) { *row = CC_RANK(sq); *col = 7 - CC_FILE(sq); }
    else             { *row = 7 - CC_RANK(sq); *col = CC_FILE(sq); }
}

static cell_t *cell_of(board_view_t *bv, int sq)
{
    int row, col;
    square_to_rc(bv, sq, &row, &col);
    return &bv->cells[row * 8 + col];
}

/* Square under a screen point, or -1 if outside the board. */
static int square_from_point(const board_view_t *bv, const lv_point_t *p)
{
    lv_area_t a;
    lv_obj_get_coords(bv->obj, &a);
    int32_t x = p->x - a.x1, y = p->y - a.y1;
    if (x < 0 || y < 0 || x >= BOARD_VIEW_SIZE_PX || y >= BOARD_VIEW_SIZE_PX) return -1;
    return square_at(bv, y / SQ, x / SQ);
}

void board_view_square_pos(const board_view_t *bv, int sq, int32_t *x, int32_t *y)
{
    int row, col;
    square_to_rc(bv, sq, &row, &col);
    *x = col * SQ;
    *y = row * SQ;
}

static bool own_piece(const board_view_t *bv, int sq)
{
    cc_piece_t p = cc_piece_at(bv->game, sq);
    if (p == CC_EMPTY) return false;
    return cc_side_to_move(bv->game) == CC_WHITE ? p <= CC_WK : p >= CC_BP;
}

/* ---- drawing ------------------------------------------------------------ */

static void draw_coordinates(board_view_t *bv)
{
    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            cell_t *c = &bv->cells[row * 8 + col];
            int sq = square_at(bv, row, col);
            bool light = ((CC_FILE(sq) + CC_RANK(sq)) % 2) == 1;
            const theme_t *t = &THEMES[bv->theme];
            lv_color_t ink = lv_color_hex(light ? t->dark : t->light);
            if (col == 0) {
                lv_label_set_text_fmt(c->rank_lbl, "%c", '1' + CC_RANK(sq));
                lv_obj_set_style_text_color(c->rank_lbl, ink, 0);
            }
            if (row == 7) {
                lv_label_set_text_fmt(c->file_lbl, "%c", 'a' + CC_FILE(sq));
                lv_obj_set_style_text_color(c->file_lbl, ink, 0);
            }
        }
    }
}

static void redraw(board_view_t *bv)
{
    int last_from = bv->before_from, last_to = bv->before_to;
    cc_last_move(bv->game, &last_from, &last_to);
    int check_sq = cc_in_check(bv->game) ? cc_king_square(bv->game, cc_side_to_move(bv->game)) : -1;

    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            cell_t *c = &bv->cells[row * 8 + col];
            int sq = square_at(bv, row, col);
            bool light = ((CC_FILE(sq) + CC_RANK(sq)) % 2) == 1;
            const theme_t *t = &THEMES[bv->theme];
            lv_color_t base = lv_color_hex(light ? t->light : t->dark);
            lv_color_t bg = base;
            if (sq == last_from || sq == last_to) bg = lv_color_mix(lv_color_hex(COLOR_LASTMOVE), base, 105);
            if (sq == bv->hint_from || sq == bv->hint_to) bg = lv_color_mix(lv_color_hex(t->hint), base, 140);
            if (sq == bv->selected)               bg = lv_color_mix(lv_color_hex(COLOR_SELECTED), base, 128);
            if (sq == check_sq)                   bg = lv_color_mix(lv_color_hex(COLOR_CHECK), base, 140);
            lv_obj_set_style_bg_color(c->bg, bg, 0);

            cc_piece_t p = cc_piece_at(bv->game, sq);
            if (p == CC_EMPTY) {
                lv_obj_add_flag(c->piece, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_image_set_src(c->piece, board_pieces_cburnett[p]);
                lv_obj_remove_flag(c->piece, LV_OBJ_FLAG_HIDDEN);
            }

            bool target = (bv->targets >> sq) & 1;
            /* A target with a piece on it is a capture (en passant shows as a dot). */
            lv_obj_update_flag(c->dot, LV_OBJ_FLAG_HIDDEN, !(target && p == CC_EMPTY));
            lv_obj_update_flag(c->ring, LV_OBJ_FLAG_HIDDEN, !(target && p != CC_EMPTY));
        }
    }
    /* While dragging, the piece is shown under the finger, not on its square. */
    if (bv->dragging && bv->press_from >= 0) {
        lv_obj_add_flag(cell_of(bv, bv->press_from)->piece, LV_OBJ_FLAG_HIDDEN);
    }
}

static void select_square(board_view_t *bv, int sq)
{
    bv->selected = sq;
    bv->targets = sq >= 0 ? cc_legal_targets(bv->game, sq) : 0;
}

/* ---- moves -------------------------------------------------------------- */

static void finish_move(board_view_t *bv, int from, int to, cc_promo_t promo)
{
    char san[CC_SAN_MAX];
    bool ok = cc_move(bv->game, from, to, promo, san, sizeof(san));
    select_square(bv, -1);
    redraw(bv);
    if (ok && bv->move_cb) bv->move_cb(bv, san, bv->move_cb_user);
}

static void close_promotion(board_view_t *bv)
{
    if (bv->promo_overlay) {
        lv_obj_delete(bv->promo_overlay);
        bv->promo_overlay = NULL;
    }
}

static void promo_choice_cb(lv_event_t *e)
{
    board_view_t *bv = lv_event_get_user_data(e);
    cc_promo_t promo = (cc_promo_t)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    int from = bv->promo_from, to = bv->promo_to;
    close_promotion(bv);
    finish_move(bv, from, to, promo);
}

static void promo_cancel_cb(lv_event_t *e)
{
    board_view_t *bv = lv_event_get_user_data(e);
    close_promotion(bv);
    select_square(bv, -1);
    redraw(bv);
}

/* lichess-style picker: Q, N, R, B stacked from the promotion square inwards. */
static void open_promotion(board_view_t *bv, int from, int to)
{
    bv->promo_from = from;
    bv->promo_to = to;

    lv_obj_t *ov = lv_obj_create(bv->obj);
    lv_obj_remove_style_all(ov);
    lv_obj_set_size(ov, BOARD_VIEW_SIZE_PX, BOARD_VIEW_SIZE_PX);
    lv_obj_set_style_bg_color(ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_50, 0);
    lv_obj_add_flag(ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ov, promo_cancel_cb, LV_EVENT_CLICKED, bv);
    bv->promo_overlay = ov;

    bool white = cc_side_to_move(bv->game) == CC_WHITE;
    static const cc_promo_t order[4] = { CC_PROMO_Q, CC_PROMO_N, CC_PROMO_R, CC_PROMO_B };
    static const cc_piece_t white_pc[5] = { CC_EMPTY, CC_WN, CC_WB, CC_WR, CC_WQ };
    static const cc_piece_t black_pc[5] = { CC_EMPTY, CC_BN, CC_BB, CC_BR, CC_BQ };

    int32_t x, y;
    board_view_square_pos(bv, to, &x, &y);
    int step = (y == 0) ? SQ : -SQ;       /* grow away from the edge the pawn reached */
    for (int i = 0; i < 4; i++) {
        lv_obj_t *btn = lv_obj_create(ov);
        lv_obj_remove_style_all(btn);
        lv_obj_set_size(btn, SQ, SQ);
        lv_obj_set_pos(btn, x, y + i * step);
        lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(0xB0B0B0), 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(0xF2A23A), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(btn, (void *)(intptr_t)order[i]);
        lv_obj_add_event_cb(btn, promo_choice_cb, LV_EVENT_CLICKED, bv);

        lv_obj_t *img = lv_image_create(btn);
        lv_image_set_src(img, board_pieces_cburnett[white ? white_pc[order[i]] : black_pc[order[i]]]);
        lv_obj_center(img);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    }
}

static void try_move(board_view_t *bv, int from, int to)
{
    if (cc_needs_promotion(bv->game, from, to)) {
        bv->selected = from;
        bv->targets = 0;
        redraw(bv);
        open_promotion(bv, from, to);
        return;
    }
    finish_move(bv, from, to, CC_PROMO_NONE);
}

/* ---- input -------------------------------------------------------------- */

static void drag_place(board_view_t *bv, const lv_point_t *p)
{
    /* Centre the piece on the finger. */
    lv_obj_set_pos(bv->drag_img, p->x - SQ / 2, p->y - SQ / 2);
}

static void drag_start(board_view_t *bv, const lv_point_t *p)
{
    bv->dragging = true;
    bv->drag_img = lv_image_create(lv_layer_top());
    lv_image_set_src(bv->drag_img, board_pieces_cburnett[cc_piece_at(bv->game, bv->press_from)]);
    lv_obj_remove_flag(bv->drag_img, LV_OBJ_FLAG_CLICKABLE);
    drag_place(bv, p);
    lv_obj_add_flag(cell_of(bv, bv->press_from)->piece, LV_OBJ_FLAG_HIDDEN);
}

static void drag_end(board_view_t *bv)
{
    if (bv->drag_img) {
        lv_obj_delete(bv->drag_img);
        bv->drag_img = NULL;
    }
    bv->dragging = false;
}

static void reset_press(board_view_t *bv)
{
    drag_end(bv);
    bv->press_from = -1;
    bv->press_target = -1;
    bv->press_was_selected = false;
}

static void on_pressed(board_view_t *bv, const lv_point_t *p)
{
    reset_press(bv);
    int sq = square_from_point(bv, p);
    if (sq < 0) return;
    bv->press_point = *p;

    if (bv->selected >= 0 && ((bv->targets >> sq) & 1)) {
        bv->press_target = sq;                 /* tap-tap: move on release */
        return;
    }
    if (own_piece(bv, sq)) {
        bv->press_was_selected = (bv->selected == sq);
        bv->press_from = sq;
        select_square(bv, sq);
    } else {
        select_square(bv, -1);
    }
    redraw(bv);
}

static void on_pressing(board_view_t *bv, const lv_point_t *p)
{
    if (bv->press_from < 0) return;
    if (!bv->dragging) {
        int32_t dx = p->x - bv->press_point.x, dy = p->y - bv->press_point.y;
        if (dx * dx + dy * dy < DRAG_THRESHOLD_PX * DRAG_THRESHOLD_PX) return;
        drag_start(bv, p);
    }
    drag_place(bv, p);
}

static void on_released(board_view_t *bv, const lv_point_t *p)
{
    int sq = square_from_point(bv, p);

    if (bv->dragging) {
        int from = bv->press_from;
        reset_press(bv);
        if (sq >= 0 && sq != from && ((bv->targets >> sq) & 1)) {
            try_move(bv, from, sq);
        } else {
            redraw(bv);                        /* dropped off target: piece goes back, stays selected */
        }
        return;
    }
    if (bv->press_target >= 0) {
        int from = bv->selected, to = bv->press_target;
        reset_press(bv);
        if (sq == to) try_move(bv, from, to);
        return;
    }
    if (bv->press_from >= 0 && bv->press_was_selected && sq == bv->press_from) {
        select_square(bv, -1);                 /* second tap on the selected piece */
        redraw(bv);
    }
    reset_press(bv);
}

static void board_event_cb(lv_event_t *e)
{
    board_view_t *bv = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (!bv->input_enabled || bv->promo_overlay) return;

    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    switch (code) {
    case LV_EVENT_PRESSED:    on_pressed(bv, &p); break;
    case LV_EVENT_PRESSING:   on_pressing(bv, &p); break;
    case LV_EVENT_RELEASED:   on_released(bv, &p); break;
    case LV_EVENT_PRESS_LOST: reset_press(bv); redraw(bv); break;
    default: break;
    }
}

/* ---- lifecycle and public API ------------------------------------------- */

static lv_obj_t *plain_child(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

board_view_t *board_view_create(lv_obj_t *parent, cc_game_t *game)
{
    board_view_t *bv = calloc(1, sizeof(*bv));
    if (!bv) return NULL;
    bv->game = game;
    bv->input_enabled = true;
    bv->selected = -1;
    bv->before_from = bv->before_to = -1;
    bv->hint_from = bv->hint_to = -1;
    bv->press_from = -1;
    bv->press_target = -1;

    bv->obj = lv_obj_create(parent);
    lv_obj_remove_style_all(bv->obj);
    lv_obj_set_size(bv->obj, BOARD_VIEW_SIZE_PX, BOARD_VIEW_SIZE_PX);
    lv_obj_add_flag(bv->obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(bv->obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(bv->obj, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(bv->obj, board_event_cb, LV_EVENT_ALL, bv);

    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            cell_t *c = &bv->cells[row * 8 + col];
            c->bg = plain_child(bv->obj);
            lv_obj_set_size(c->bg, SQ, SQ);
            lv_obj_set_pos(c->bg, col * SQ, row * SQ);
            lv_obj_set_style_bg_opa(c->bg, LV_OPA_COVER, 0);

            c->rank_lbl = NULL;
            c->file_lbl = NULL;
            if (col == 0) {
                c->rank_lbl = lv_label_create(c->bg);
                lv_obj_set_style_text_font(c->rank_lbl, &lv_font_montserrat_14, 0);
                lv_obj_align(c->rank_lbl, LV_ALIGN_TOP_LEFT, 3, 1);
            }
            if (row == 7) {
                c->file_lbl = lv_label_create(c->bg);
                lv_obj_set_style_text_font(c->file_lbl, &lv_font_montserrat_14, 0);
                lv_obj_align(c->file_lbl, LV_ALIGN_BOTTOM_RIGHT, -3, -1);
            }

            c->piece = lv_image_create(c->bg);
            lv_obj_remove_flag(c->piece, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_center(c->piece);

            c->dot = plain_child(c->bg);
            lv_obj_set_size(c->dot, 28, 28);
            lv_obj_center(c->dot);
            lv_obj_set_style_radius(c->dot, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(c->dot, lv_color_hex(COLOR_MOVE_HINT), 0);
            lv_obj_set_style_bg_opa(c->dot, LV_OPA_50, 0);

            c->ring = plain_child(c->bg);
            lv_obj_set_size(c->ring, SQ, SQ);
            lv_obj_center(c->ring);
            lv_obj_set_style_radius(c->ring, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_border_color(c->ring, lv_color_hex(COLOR_MOVE_HINT), 0);
            lv_obj_set_style_border_opa(c->ring, LV_OPA_50, 0);
            lv_obj_set_style_border_width(c->ring, 7, 0);
        }
    }
    draw_coordinates(bv);
    redraw(bv);
    return bv;
}

void board_view_delete(board_view_t *bv)
{
    if (!bv) return;
    reset_press(bv);
    close_promotion(bv);
    lv_obj_delete(bv->obj);
    free(bv);
}

lv_obj_t *board_view_obj(board_view_t *bv) { return bv->obj; }

void board_view_set_move_cb(board_view_t *bv, board_view_move_cb_t cb, void *user)
{
    bv->move_cb = cb;
    bv->move_cb_user = user;
}

void board_view_refresh(board_view_t *bv)
{
    reset_press(bv);
    close_promotion(bv);
    select_square(bv, -1);
    redraw(bv);
}

void board_view_set_flipped(board_view_t *bv, bool flipped)
{
    if (bv->flipped == flipped) return;
    bv->flipped = flipped;
    reset_press(bv);
    close_promotion(bv);
    draw_coordinates(bv);
    redraw(bv);
}

bool board_view_flipped(const board_view_t *bv) { return bv->flipped; }

void board_view_set_theme(board_view_t *bv, int theme)
{
    if (theme < 0 || theme >= THEME_COUNT || bv->theme == theme) return;
    bv->theme = theme;
    draw_coordinates(bv);
    redraw(bv);
}

int board_view_theme(const board_view_t *bv) { return bv->theme; }

uint32_t board_view_square_color(const board_view_t *bv, int sq)
{
    int row, col;
    square_to_rc(bv, sq, &row, &col);
    lv_color_t c = lv_obj_get_style_bg_color(bv->cells[row * 8 + col].bg, 0);
    return lv_color_to_u32(c) & 0xFFFFFF;
}

void board_view_set_input_enabled(board_view_t *bv, bool enabled)
{
    bv->input_enabled = enabled;
    if (!enabled) board_view_refresh(bv);
}

int board_view_selected(const board_view_t *bv) { return bv->selected; }
uint64_t board_view_targets(const board_view_t *bv) { return bv->targets; }
bool board_view_promotion_pending(const board_view_t *bv) { return bv->promo_overlay != NULL; }

void board_view_set_move_before(board_view_t *bv, int from, int to)
{
    bv->before_from = from;
    bv->before_to = to;
    redraw(bv);
}

void board_view_set_hint(board_view_t *bv, int from, int to)
{
    if (bv->hint_from == from && bv->hint_to == to) return;
    bv->hint_from = from;
    bv->hint_to = to;
    redraw(bv);
}

void board_view_hint(const board_view_t *bv, int *from, int *to)
{
    *from = bv->hint_from;
    *to = bv->hint_to;
}
