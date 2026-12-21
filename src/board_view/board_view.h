// board_view: the 720x720 interactive chess board (LVGL), on top of chess_core.
// Tap-tap and drag & drop moves, legal-move dots, last-move / selection / check
// highlights, promotion picker, flip, coordinates. Shared by firmware and sim.
// All functions must be called with the LVGL lock held (hal_display_lock).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "chess_core/chess_core.h"
#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_VIEW_SQ_PX   90
#define BOARD_VIEW_SIZE_PX (8 * BOARD_VIEW_SQ_PX)

typedef struct board_view board_view_t;

/* Called after a move was played on the board (SAN, e.g. "Nf3", "e8=Q#"). */
typedef void (*board_view_move_cb_t)(board_view_t *bv, const char *san, void *user);

/* The board shows and edits `game` (not owned; must outlive the view). */
board_view_t *board_view_create(lv_obj_t *parent, cc_game_t *game);
void board_view_delete(board_view_t *bv);
lv_obj_t *board_view_obj(board_view_t *bv);

void board_view_set_move_cb(board_view_t *bv, board_view_move_cb_t cb, void *user);

/* Redraw from the game, e.g. after undo or a new game. Clears any selection. */
void board_view_refresh(board_view_t *bv);

/** The move that led to the game's start position (a FEN), shown as the last
 *  move until the game has one of its own; -1, -1 for none. */
void board_view_set_move_before(board_view_t *bv, int from, int to);

/** Mark a suggested move (a hint) in blue; -1, -1 clears it. */
void board_view_set_hint(board_view_t *bv, int from, int to);
void board_view_hint(const board_view_t *bv, int *from, int *to);

void board_view_set_flipped(board_view_t *bv, bool flipped);   /* true: black at the bottom */
bool board_view_flipped(const board_view_t *bv);

/* Colour themes for the squares: 0 (Brown, the default) .. count-1. */
int board_view_theme_count(void);
const char *board_view_theme_name(int theme);   /* "Brown", "Blue", ...; NULL if out of range */
void board_view_set_theme(board_view_t *bv, int theme);   /* out of range: ignored */
int board_view_theme(const board_view_t *bv);
/** A square's colour as drawn now (0xRRGGBB), highlights included. */
uint32_t board_view_square_color(const board_view_t *bv, int sq);

/* false: the board ignores input (e.g. game over, or the opponent's turn online). */
void board_view_set_input_enabled(board_view_t *bv, bool enabled);

/* State, for the side panel and tests. */
int  board_view_selected(const board_view_t *bv);        /* square, or -1 */
uint64_t board_view_targets(const board_view_t *bv);     /* legal targets of the selection */
bool board_view_promotion_pending(const board_view_t *bv);
/* Screen-independent geometry: top-left of a square inside the board object. */
void board_view_square_pos(const board_view_t *bv, int sq, int32_t *x, int32_t *y);

#ifdef __cplusplus
}
#endif
