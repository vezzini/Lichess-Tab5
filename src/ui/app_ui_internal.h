// The objects app_ui builds, for the headless test (tests/app_ui_test.c).
// Not for application code: go through app_ui.h.
#pragma once
#include "lvgl.h"
#include "board_view/board_view.h"
#include "chess_core/chess_core.h"
#include "engine/engine.h"

#define APP_UI_GAMES_MAX 30          /* saved games listed, newest first */

typedef struct {
    cc_game_t *game;
    board_view_t *board;
    lv_obj_t *title;         /* "Lichess-Tab5" */
    lv_obj_t *menu_button;   /* top right: the menu */
    lv_obj_t *status;        /* game status label */
    lv_obj_t *moves;         /* move list: one row per full move */
    lv_obj_t *new_game;
    lv_obj_t *undo;          /* lichess games: asks the opponent for a takeback */
    lv_obj_t *flip;
    lv_obj_t *retry;         /* shown after an engine error */
    lv_obj_t *resign;        /* lichess games: Resign (Abort before both sides moved) */
    lv_obj_t *draw;          /* lichess games: offer a draw */
    lv_obj_t *offer;         /* lichess games: the opponent's offer, or that they left */
    lv_obj_t *offer_text;
    lv_obj_t *offer_yes;     /* Accept, or Claim win */
    lv_obj_t *offer_no;      /* Decline */
    lv_obj_t *clocks;        /* lichess games: the two clocks */
    lv_obj_t *clock_name[2]; /* white, black */
    lv_obj_t *clock_time[2];
    lv_obj_t *clock_rating[2];
    lv_obj_t *saved;         /* "Saved as game-0001.pgn" */

    /* The new-game dialog while it is open (else all NULL). */
    lv_obj_t *dialog;
    lv_obj_t *opponent[4];   /* Friend, Computer, lichess AI, Online */
    lv_obj_t *color[3];      /* White, Random, Black: the player's colour */
    lv_obj_t *level[ENGINE_LEVEL_MAX];
    lv_obj_t *clock[4];      /* lichess clocks: 5+3, 10+0, 15+10, 30+0 */
    lv_obj_t *rated[2];      /* online: Casual, Rated */
    lv_obj_t *player;        /* online: "Anyone", or the player to challenge */

    /* Typing the player's name (else all NULL). */
    lv_obj_t *name_box;
    lv_obj_t *name_ta;
    lv_obj_t *name_ok;
    lv_obj_t *name_anyone;
    lv_obj_t *name_hint;

    /* A challenge to us while it is shown (else all NULL). */
    lv_obj_t *challenge;
    lv_obj_t *challenge_text;
    lv_obj_t *challenge_accept;
    lv_obj_t *challenge_decline;
    lv_obj_t *challenge_later;

    /* A lichess game in progress that the Tab5 is not following (else NULL). */
    lv_obj_t *resume;
    lv_obj_t *resume_text;
    lv_obj_t *resume_yes;    /* Resume */
    lv_obj_t *resume_no;     /* Later */
    lv_obj_t *start;
    lv_obj_t *cancel;

    lv_obj_t *net_status;    /* bottom line: Wi-Fi, lichess.org, the account */

    /* The menu while it is open (else NULL). */
    lv_obj_t *nav;               /* review: first, back, next, last */
    lv_obj_t *nav_first, *nav_back, *nav_next, *nav_last;
    lv_obj_t *games;             /* the saved games box */
    lv_obj_t *games_list;
    lv_obj_t *games_item[APP_UI_GAMES_MAX];
    lv_obj_t *games_close;
    lv_obj_t *eval_bar;          /* hidden unless on (menu) in a game against a friend or the computer */
    lv_obj_t *eval_white;
    lv_obj_t *eval_label;
    lv_obj_t *menu;
    lv_obj_t *menu_new;
    lv_obj_t *menu_games;
    lv_obj_t *menu_daily;
    lv_obj_t *menu_puzzle;
    lv_obj_t *menu_tv;
    lv_obj_t *menu_wifi;
    lv_obj_t *menu_account;
    lv_obj_t *menu_eval;
    lv_obj_t *menu_sound, *menu_bright, *menu_board, *menu_update, *menu_power;
    lv_obj_t *battery;            /* charge left, by the menu button (hidden without one) */
    lv_obj_t *battery_body, *battery_tip, *battery_bar[5], *battery_bolt, *battery_pct;
    lv_obj_t *wake_cover;         /* over everything while the screen is off */
    lv_obj_t *power, *power_yes, *power_no;   /* the "Switch off?" box */
    lv_obj_t *update, *update_text, *update_bar, *update_yes, *update_no;   /* the "Updates" box */
    lv_obj_t *menu_close;

    /* The Wi-Fi box while it is open (else NULL). */
    lv_obj_t *wifi;
    lv_obj_t *wifi_state;    /* connected to ..., joining ..., ... */
    lv_obj_t *wifi_list;
    lv_obj_t *wifi_ap[16];   /* the networks found, strongest first */
    lv_obj_t *wifi_scan;
    lv_obj_t *wifi_close;

    /* Typing a Wi-Fi password (else NULL). */
    lv_obj_t *pass_box;
    lv_obj_t *pass_ta;
    lv_obj_t *pass_ok;
    lv_obj_t *pass_show;
    lv_obj_t *pass_hint;

    /* The lichess account box while it is open (else NULL). */
    lv_obj_t *account;
    lv_obj_t *account_who;   /* "Signed in as ..." */
    lv_obj_t *account_url;   /* how to reach the setup page */
    lv_obj_t *account_code;
    lv_obj_t *account_qr;    /* QR code of the page with the code filled in */
    lv_obj_t *account_state; /* waiting / checking / saved / refused */
    lv_obj_t *account_close;
    lv_obj_t *account_sign_out;

    /* "Resign this game?" while it is open (else NULL). */
    lv_obj_t *confirm;
    lv_obj_t *confirm_yes;
    lv_obj_t *confirm_no;
} app_ui_handles_t;

const app_ui_handles_t *app_ui_handles(void);

/* File name of the current game ("" until it is first saved). */
const char *app_ui_game_file(void);

/* Text of a move-list cell: row 0.., col 0 = number, 1 = white, 2 = black. */
const char *app_ui_move_cell(int row, int col);

/* True while waiting for the engine's move. */
bool app_ui_engine_thinking(void);

/** Dim after `dim_ms` without a touch, screen off after `off_ms` (tests use short ones). */
void app_ui_set_sleep_ms(uint32_t dim_ms, uint32_t off_ms);
/** 0 awake, 1 dimmed, 2 screen off. */
int app_ui_sleep_level(void);
