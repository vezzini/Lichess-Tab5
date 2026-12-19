// The objects app_ui builds, for the headless test (tests/app_ui_test.c).
// Not for application code: go through app_ui.h.
#pragma once
#include "lvgl.h"
#include "board_view/board_view.h"
#include "chess_core/chess_core.h"
#include "engine/engine.h"

typedef struct {
    cc_game_t *game;
    board_view_t *board;
    lv_obj_t *status;        /* game status label */
    lv_obj_t *moves;         /* move list: one row per full move */
    lv_obj_t *new_game;
    lv_obj_t *undo;
    lv_obj_t *flip;
    lv_obj_t *retry;         /* shown after an engine error */
    lv_obj_t *saved;         /* "Saved as game-0001.pgn" */

    /* The new-game dialog while it is open (else all NULL). */
    lv_obj_t *dialog;
    lv_obj_t *opponent[2];   /* Friend, Computer */
    lv_obj_t *color[3];      /* White, Random, Black: the player's colour */
    lv_obj_t *level[ENGINE_LEVEL_MAX];
    lv_obj_t *start;
    lv_obj_t *cancel;
} app_ui_handles_t;

const app_ui_handles_t *app_ui_handles(void);

/* File name of the current game ("" until it is first saved). */
const char *app_ui_game_file(void);

/* Text of a move-list cell: row 0.., col 0 = number, 1 = white, 2 = black. */
const char *app_ui_move_cell(int row, int col);

/* True while waiting for the engine's move. */
bool app_ui_engine_thinking(void);
