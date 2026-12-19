// The objects app_ui builds, for the headless test (tests/app_ui_test.c).
// Not for application code: go through app_ui.h.
#pragma once
#include "lvgl.h"
#include "board_view/board_view.h"
#include "chess_core/chess_core.h"

typedef struct {
    cc_game_t *game;
    board_view_t *board;
    lv_obj_t *status;        /* game status label */
    lv_obj_t *moves;         /* move list: one row per full move */
    lv_obj_t *new_game;
    lv_obj_t *undo;
    lv_obj_t *flip;
    lv_obj_t *confirm;       /* the "new game?" message box while it is open, else NULL */
} app_ui_handles_t;

const app_ui_handles_t *app_ui_handles(void);

/* Text of a move-list cell: row 0.., col 0 = number, 1 = white, 2 = black. */
const char *app_ui_move_cell(int row, int col);
