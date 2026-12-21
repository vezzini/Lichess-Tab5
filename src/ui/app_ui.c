#include "app_ui.h"
#include "app_ui_internal.h"
#include "engine/engine_job.h"
#include "games/game_store.h"
#include "hal/audio.h"
#include "hal/display_input.h"
#include "hal/ota.h"
#include "hal/platform.h"
#include "hal/storage.h"
#include "lichess/lichess_challenge.h"
#include "lichess/lichess_events.h"
#include "lichess/lichess_puzzle.h"
#include "lichess/lichess_tv.h"
#include "lichess/lichess_eval.h"
#include "engine/engine_eval.h"
#include <math.h>
#include "lichess/lichess_seek.h"
#include "lichess/lichess_session.h"
#include "setup/token_setup.h"
#include "setup/wifi_setup.h"
#include "update/update.h"
#include <stdint.h>
#include <stdlib.h>
#include <strings.h>
#include <stdio.h>
#include <string.h>

/* The game screen: the board (board_view) on the left; the 560 px side panel
 * on the right shows the game status, the move list and the New / Undo / Flip (icon)
 * buttons, with the network status below.
 *
 * - New opens a dialog: play a friend on this board (hot-seat), the computer
 *   (engine/engine.h) or lichess's AI on lichess.org, with the player's
 *   colour and a level 1..8 (and a clock for lichess).
 * - Against the computer the engine runs on a background thread
 *   (engine/engine_job.h); a 100 ms LVGL timer picks up its move, so LVGL is
 *   only touched from its own task. An engine error shows a Retry button.
 * - A lichess game (against its AI, or an online player found by a seek,
 *   lichess/lichess_seek.h) is followed by lichess/lichess_session.h on its
 *   own threads; the same timer polls it. While signed in, the account's
 *   event stream (lichess/lichess_events.h) is open: it announces the game a
 *   seek found. The board is rebuilt from lichess's
 *   move list, two clocks show the time left, and Resign / Draw replace Undo.
 * - Games are saved as PGN (games/game_store.h) when they end and when a new
 *   game is started; a game keeps its file if it goes on after an undo.
 * - The menu (top right): a new game, puzzles, Wi-Fi (setup/wifi_setup.h) and
 *   the lichess account box, which while open lets a page on the local
 *   network take a new token (setup/token_setup.h). */

#define PANEL_TEXT   0xBABABA
#define PANEL_MUTED  0x999999
#define PANEL_BG     0x262421
#define BUTTON_BG    0x3A3936
#define CURRENT_BG   0x4A4844   /* the last move in the list */
#define CLOCK_ON_BG  0x5D6B3F   /* the clock that is running */
#define ACCENT       0x629924
#define GAME_OVER    0xE8C547
#define ERROR_RED    0xCC3333
#define FONT         (&lv_font_montserrat_28)

/* The first OPPONENTS are the new-game dialog's opponents, in its order. */
typedef enum { MODE_FRIEND, MODE_COMPUTER, MODE_LICHESS, MODE_ONLINE, MODE_PUZZLE, MODE_TV, MODE_REVIEW } game_mode_t;
#define OPPONENTS 4
typedef enum { PICK_WHITE, PICK_RANDOM, PICK_BLACK } color_pick_t;

/* lichess allows blitz or slower on the Board API. */
static const struct { int limit_s, increment_s; const char *label; } k_clocks[] = {
    { 300, 3, "5+3" }, { 600, 0, "10+0" }, { 900, 10, "15+10" }, { 1800, 0, "30+0" },
};
#define CLOCK_PICKS ((int)(sizeof(k_clocks) / sizeof(k_clocks[0])))

static app_ui_handles_t s_ui;
static lv_obj_t *s_net_status;
static lv_obj_t *s_current;     /* move-list label of the last move */
static char s_file[GAME_STORE_NAME_MAX];   /* the current game's file, "" until saved */

/* The game being played. */
static game_mode_t s_mode = MODE_FRIEND;
static cc_color_t s_human = CC_WHITE;      /* against the computer or lichess */
static int s_level = 3;
static const engine_provider_t *s_engine = &engine_stockfish;
static bool s_thinking;
static char s_engine_err[96];               /* last engine error, "" if none */

/* A lichess game: the latest state from the session. */
static lichess_game_t s_lg;
static unsigned s_lseen;
static lichess_session_status_t s_lst;
static uint32_t s_lstate_at;                /* lv_tick when s_lg arrived (for the clocks) */
static bool s_lsaved_end;                   /* saved since it ended */
static bool s_lpending;                     /* our move is on its way to lichess */
static char s_lerr[192];                    /* a refused move or action, "" if none */
static bool s_seeking;                      /* online: waiting for a game (a seek or our challenge) */
static char s_seek_text[48];                /* "10+0 rated" */
static char s_challenged[LICHESS_USERNAME_MAX];   /* the player we challenged ("" for a seek) */
static char s_challenge_id[LICHESS_GAME_ID_MAX];  /* our challenge, once lichess gave its id */
/* Challenges to us, oldest first; the first one is shown when nothing else is. */
#define INCOMING_MAX 4
static lichess_event_t s_incoming[INCOMING_MAX];
static int s_incoming_n;
/* Games in progress on lichess that the Tab5 is not following (after a
 * restart, say): offered one at a time. */
static lichess_event_t s_resumable[INCOMING_MAX];
static int s_resumable_n;
/* Challenges and games put off with "Later": not offered again when the
 * event stream reopens and lichess sends them again. */
#define DISMISSED_MAX 8
static char s_dismissed[DISMISSED_MAX][LICHESS_GAME_ID_MAX];
static int s_dismissed_next;
static char s_accepted_id[LICHESS_GAME_ID_MAX];   /* a challenge we accepted: its game is coming */
static char s_accepted_name[LICHESS_USERNAME_MAX];
static uint32_t s_accepted_at;
static uint32_t s_seek_closed_at;           /* lichess ended the seek; the game should follow */
static char s_events_for[LICHESS_USERNAME_MAX];   /* the account the event stream is open for */
/* A puzzle (MODE_PUZZLE). */
static lichess_puzzle_t s_pz;
static bool s_pz_loading;
static bool s_pz_ready;                     /* s_pz is on the board */
static int s_pz_step;                       /* the next move of the solution */
static bool s_pz_helped;                    /* a mistake, a hint or the solution */
static bool s_pz_showing;                   /* playing the rest of the solution */
static uint32_t s_pz_next_at;               /* when lichess's reply (or the next shown move) comes; 0 none */
static char s_pz_msg[128];                  /* feedback, or why there is no puzzle */
static bool s_pz_msg_bad;
/* lichess TV (MODE_TV): the latest from the feed. */
static lichess_tv_t s_tv;
static unsigned s_tv_seen;
static uint32_t s_tv_at;                    /* lv_tick when s_tv arrived (for the clocks) */
static char s_tv_game[LICHESS_GAME_ID_MAX]; /* the game on the board */
/* Analysis (games against a friend or the computer): lichess's cloud eval,
 * Stockfish for positions lichess does not have. Never in lichess games. */
#define ANALYSIS_DEPTH 14
#define EVAL_BAR_X 722                      /* in the panel's left padding, next to the board */
#define EVAL_BAR_W 26
#define EVAL_BAR_H 704
static engine_fallback_t s_analysis_fb = { &lichess_cloud_eval, &engine_stockfish, 0, 0 };
static const engine_provider_t s_analysis = { "analysis", engine_fallback_best_move, &s_analysis_fb };
static bool s_evalbar_on;                   /* the setting ("evalbar") */

/* Sounds and brightness (settings "sound" and "bright": an index below). */
static const int SOUND_VOLUMES[] = { 0, 45, 80 };
static const char *const SOUND_NAMES[] = { "off", "soft", "loud" };
static const int BRIGHT_LEVELS[] = { 100, 75, 50, 25 };
static int s_sound_level = 2, s_bright_level, s_board_theme;
/* What the last sound check saw: a new move in the same game plays one. */
static struct {
    int mode;                                   /* -1: nothing seen yet */
    char id[32];                                /* the game (lichess, TV, puzzle) */
    int plies;
    char last[8];                               /* UCI of the last move */
    bool over;
    bool low_time;                              /* warned once this game */
} s_snd = { .mode = -1 };
static void sound_check(void);
static void wake_pressed(lv_event_t *e);
static lv_obj_t *new_box(const char *title_text, int32_t width);
static void style_dialog_button(lv_obj_t *b, int32_t w, lv_event_cb_t cb, void *user);
static void finish_footer(lv_obj_t *mb, lv_obj_t *primary);

/* Dimming and sleep: no touch for a while dims the screen, then turns it
 * off; the first touch after that only wakes it. */
#define BATTERY_EVERY_MS 10000
static uint32_t s_dim_after_ms = 2 * 60 * 1000, s_off_after_ms = 5 * 60 * 1000;
static int s_sleep;                         /* 0 awake, 1 dimmed, 2 off */
static uint32_t s_battery_at;
static char s_an_fen[ENGINE_EVAL_FEN_MAX];  /* the position the hint and eval are about */
static char s_an_asked[ENGINE_EVAL_FEN_MAX];/* the position asked about last */
static engine_eval_result_t s_an;           /* the answer for s_an_fen, if s_an_have */
static bool s_an_have;
static uint32_t s_an_at;                    /* when s_an came (a failure is asked again later) */
#define ANALYSIS_RETRY_MS 10000
static bool s_hint_wanted;                  /* Hint tapped: show it when the answer comes */
static char s_hint_text[160];               /* the hint, or why there is none, "" if none */
static float s_bar_white = 0.5f;            /* the eval bar: white's share */
/* Reviewing a saved game (MODE_REVIEW): the whole game, and the position
 * on the board (s_ui.game) after s_rv_ply of its moves. */
#define REVIEW_PGN_MAX (32 * 1024)
static cc_game_t *s_rv_full;
static int s_rv_ply;
static cc_pgn_info_t s_rv_info;
static char s_rv_name[GAME_STORE_NAME_MAX];
static char s_rv_err[100];                  /* the PGN did not read to the end: why */
/* The bar under the move list: an offer from the opponent, ours, or that the
 * opponent left (with lichess's countdown to claiming the win). */
typedef enum { OFFER_NONE, OFFER_GONE, OFFER_TAKEBACK, OFFER_DRAW, OFFER_MY_TAKEBACK, OFFER_MY_DRAW } offer_t;
static offer_t s_offer;
static bool s_offer_answered;               /* Accept/Decline/Claim tapped: wait for lichess */
static bool s_gone;                         /* the last opponentGone, and when it came */
static int s_gone_secs = -1;
static uint32_t s_gone_at;

/* What the new-game dialog shows selected (the last choices). */
static game_mode_t s_pick_mode = MODE_COMPUTER;
static color_pick_t s_pick_color = PICK_WHITE;
static int s_pick_level = 3;
static int s_pick_clock = 1;
static bool s_pick_rated;
static char s_pick_player[LICHESS_USERNAME_MAX];  /* online: challenge this player ("" seeks anyone) */
static bool s_pick_player_loaded;

const app_ui_handles_t *app_ui_handles(void) { return &s_ui; }
const char *app_ui_game_file(void) { return s_file; }
bool app_ui_engine_thinking(void) { return s_thinking; }
void app_ui_set_engine(const engine_provider_t *engine) { s_engine = engine ? engine : &engine_stockfish; }

static void update_panel(void);
static void update_offer(void);
static void poll_puzzle(void);
static void poll_tv(void);
static void poll_analysis(void);
static void move_cell_clicked(lv_event_t *e);
static void poll_wifi(void);
static void menu_button_clicked(lv_event_t *e);
static void close_challenge_box(void);
static void maybe_show_challenge(void);
static void close_resume_box(void);
static void maybe_show_resume(void);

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
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);              /* review: jump to that move */
    lv_obj_add_event_cb(l, move_cell_clicked, LV_EVENT_CLICKED, NULL);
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
 * end, so only the last two rows can have changed (a lichess resync can change
 * more: then `all` redoes every row). White's move opens every row; a game
 * from a position with black to move (a puzzle, lichess TV) starts with "..."
 * in white's column. */
static void sync_moves_from(bool all)
{
    if (s_current) {
        lv_obj_set_style_bg_opa(s_current, LV_OPA_TRANSP, 0);
        s_current = NULL;
    }
    cc_game_t *lg = s_mode == MODE_REVIEW && s_rv_full ? s_rv_full : s_ui.game;   /* review: the whole game */
    int n = cc_ply_count(lg);
    bool black_first = (cc_side_to_move(lg) == CC_BLACK) == (n % 2 == 0);
    int skip = black_first ? 1 : 0;              /* cells before the first move */
    int rows = n ? (n + skip + 1) / 2 : 0;
    while ((int)lv_obj_get_child_count(s_ui.moves) > rows) lv_obj_delete(lv_obj_get_child(s_ui.moves, -1));
    while ((int)lv_obj_get_child_count(s_ui.moves) < rows) add_row();

    for (int r = all ? 0 : rows >= 2 ? rows - 2 : 0; r < rows; r++) {
        lv_obj_t *row = lv_obj_get_child(s_ui.moves, r);
        int w = 2 * r - skip, b = w + 1;         /* the plies in this row; w is -1 in a "..." row */
        lv_label_set_text_fmt(lv_obj_get_child(row, 0), "%d.", cc_move_number_of(lg, b));
        lv_label_set_text(lv_obj_get_child(row, 1), w >= 0 ? cc_san_at(lg, w) : "...");
        lv_label_set_text(lv_obj_get_child(row, 2), b < n ? cc_san_at(lg, b) : "");
    }
    int cur = s_mode == MODE_REVIEW ? s_rv_ply : n;    /* the move last played on the board */
    if (cur > 0) {
        lv_obj_t *last = lv_obj_get_child(s_ui.moves, (cur - 1 + skip) / 2);
        s_current = lv_obj_get_child(last, 1 + (cur - 1 + skip) % 2);
        lv_obj_set_style_bg_color(s_current, lv_color_hex(CURRENT_BG), 0);
        lv_obj_set_style_bg_opa(s_current, LV_OPA_COVER, 0);
        lv_obj_update_layout(s_ui.moves);
        lv_obj_scroll_to_view(last, LV_ANIM_OFF);
    }
}

static void sync_moves(void) { sync_moves_from(false); }

/* ---- lichess helpers ---------------------------------------------------- */

static bool on_lichess(void) { return s_mode == MODE_LICHESS || s_mode == MODE_ONLINE; }

static bool lichess_live(void)
{
    return on_lichess() && s_lg.full && !lichess_game_over(&s_lg);
}

static const char *player_name(const lichess_player_t *p)
{
    return p->name[0] ? p->name : p->id[0] ? p->id : "?";
}

/* Short enough for a clock box. */
static void clock_name(int i, const lichess_player_t *p)
{
    if (p->ai_level > 0) lv_label_set_text_fmt(s_ui.clock_name[i], "AI level %d", p->ai_level);
    else lv_label_set_text_fmt(s_ui.clock_name[i], "%s%s%s", p->title, p->title[0] ? " " : "", player_name(p));
    if (p->rating > 0) lv_label_set_text_fmt(s_ui.clock_rating[i], "%d", p->rating);
    else lv_label_set_text(s_ui.clock_rating[i], "");
}

static const char *opponent_name(void)
{
    return player_name(s_human == CC_WHITE ? &s_lg.black : &s_lg.white);
}

/* "1-0", "0-1", "1/2-1/2", or NULL for an aborted game. */
static const char *lichess_result(void)
{
    if (strcmp(s_lg.status, "aborted") == 0 || strcmp(s_lg.status, "noStart") == 0) return NULL;
    if (strcmp(s_lg.winner, "white") == 0) return "1-0";
    if (strcmp(s_lg.winner, "black") == 0) return "0-1";
    return "1/2-1/2";
}

/* Why the game ended, e.g. "Black resigned" or "White wins on time". */
static void lichess_end_text(char *out, size_t len)
{
    const char *st = s_lg.status, *w = s_lg.winner;
    const char *winner = strcmp(w, "white") == 0 ? "White" : "Black";
    const char *loser = strcmp(w, "white") == 0 ? "Black" : "White";
    if (strcmp(st, "mate") == 0) snprintf(out, len, "Checkmate: %s wins", winner);
    else if (strcmp(st, "resign") == 0) snprintf(out, len, "%s resigned", loser);
    else if (strcmp(st, "outoftime") == 0)
        snprintf(out, len, w[0] ? "%s wins on time" : "Draw: time out", winner);
    else if (strcmp(st, "timeout") == 0)        /* claimed: the other side left */
        snprintf(out, len, w[0] ? "%s wins: %s left" : "Draw: a player left", winner, loser);
    else if (strcmp(st, "stalemate") == 0) snprintf(out, len, "Stalemate");
    else if (strcmp(st, "draw") == 0) snprintf(out, len, "Draw");
    else if (strcmp(st, "aborted") == 0) snprintf(out, len, "Game aborted");
    else if (strcmp(st, "noStart") == 0) snprintf(out, len, "Game aborted: no first move");
    else if (strcmp(st, "insufficientMaterialClaim") == 0) snprintf(out, len, "Draw: insufficient material");
    else if (w[0]) snprintf(out, len, "%s wins (%s)", winner, st);
    else snprintf(out, len, "Game over (%s)", st);
}

/* ---- saving ------------------------------------------------------------- */

/* `result` NULL: from the board (or from lichess in a lichess game). */
static void save_game_as(const char *result)
{
    if (cc_ply_count(s_ui.game) == 0) return;
    char engine_name[64], event[48], site[48];
    cc_pgn_tags_t tags = { .event = "Hot-seat game", .round = "-", .white = "White", .black = "Black",
                           .result = result };
    if (s_mode == MODE_COMPUTER) {
        snprintf(engine_name, sizeof(engine_name), "Computer level %d (%s)", s_level, s_engine->name);
        tags.event = "Game vs computer";
        tags.white = s_human == CC_WHITE ? "Player" : engine_name;
        tags.black = s_human == CC_BLACK ? "Player" : engine_name;
    } else if (on_lichess()) {
        snprintf(event, sizeof(event), "%s %s game", s_lg.rated ? "Rated" : "Casual",
                 s_lg.speed[0] ? s_lg.speed : "lichess");
        snprintf(site, sizeof(site), "https://lichess.org/%s", s_lg.id);
        tags.event = event;
        tags.site = site;
        tags.white = player_name(&s_lg.white);
        tags.black = player_name(&s_lg.black);
        if (!result && lichess_game_over(&s_lg)) {
            tags.result = lichess_result();
            if (!tags.result) return;           /* aborted: nothing to keep */
        }
    }
    if (game_store_save(s_ui.game, &tags, s_file)) {
        lv_label_set_text_fmt(s_ui.saved, "Saved as %s", s_file);
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(PANEL_MUTED), 0);
    } else {
        lv_label_set_text(s_ui.saved, "Could not save the game");
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(ERROR_RED), 0);
    }
}

/* A game on the board that New (or a lichess game) would save first. */
static bool board_game_unsaved(void)
{
    return (s_mode == MODE_FRIEND || s_mode == MODE_COMPUTER) && cc_status(s_ui.game) == CC_ONGOING &&
           cc_ply_count(s_ui.game) > 0;
}

static void save_game(void)
{
    if (s_mode == MODE_FRIEND || s_mode == MODE_COMPUTER || on_lichess()) save_game_as(NULL);   /* games only */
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

static void poll_engine(void)
{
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

/* ---- lichess games ------------------------------------------------------ */

/* Set the board to lichess's moves. */
static void lichess_replay(void)
{
    lichess_game_replay(&s_lg, s_ui.game);
    s_lpending = false;
    board_view_refresh(s_ui.board);
    sync_moves_from(true);
}

static void fmt_clock(char *out, size_t len, int ms)
{
    if (ms < 0) ms = 0;
    int s = ms / 1000;
    if (ms < 10000) snprintf(out, len, "0:%02d.%d", s, ms % 1000 / 100);
    else if (s >= 3600) snprintf(out, len, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else snprintf(out, len, "%d:%02d", s / 60, s % 60);
}

/* The clocks run between updates from lichess: the side to move loses the
 * time since the last state arrived (once both sides have moved). */
static void update_clocks(void)
{
    if (!on_lichess() || !s_lg.full) return;
    int plies = lichess_game_ply_count(&s_lg);
    int running = lichess_live() && plies >= 2 ? plies % 2 : -1;   /* 0 white, 1 black */
    uint32_t elapsed = lv_tick_elaps(s_lstate_at);
    int left[2] = { s_lg.wtime_ms, s_lg.btime_ms };
    for (int i = 0; i < 2; i++) {
        int ms = left[i] - (running == i ? (int)elapsed : 0);
        char t[16];
        fmt_clock(t, sizeof(t), ms);
        lv_label_set_text(s_ui.clock_time[i], t);
        lv_obj_set_style_text_color(s_ui.clock_time[i], lv_color_hex(ms < 20000 && running == i ? ERROR_RED :
                                                                     PANEL_TEXT), 0);
        /* Low time: once a game, when the player's own clock runs low. */
        int low = s_lg.clock_initial_ms > 0 && s_lg.clock_initial_ms / 8 < 20000 ? s_lg.clock_initial_ms / 8 : 20000;
        if (running == i && i == (int)s_human && ms < low && !s_snd.low_time && s_snd.mode == (int)s_mode &&
            strcmp(s_snd.id, s_lg.id) == 0) {
            s_snd.low_time = true;
            hal_audio_play(HAL_SND_LOW_TIME);
        }
        lv_obj_set_style_bg_color(lv_obj_get_parent(lv_obj_get_parent(s_ui.clock_time[i])),
                                  lv_color_hex(running == i ? CLOCK_ON_BG : PANEL_BG), 0);
    }
}

static void poll_lichess(void)
{
    if (!on_lichess()) return;
    lichess_session_status_t prev = s_lst;
    bool had_full = s_lg.full;
    bool changed = lichess_session_poll(&s_lg, &s_lseen, &s_lst);
    if (changed) s_lstate_at = lv_tick_get();
    bool refresh = changed || prev.state != s_lst.state || strcmp(prev.err, s_lst.err) != 0;

    if (s_lst.action_err[0]) {
        snprintf(s_lerr, sizeof(s_lerr), "%s", s_lst.action_err);
        if (s_lst.failed_action == LICHESS_ACTION_MOVE) lichess_replay();   /* take the refused move back */
        s_offer_answered = false;               /* let the player try again */
        refresh = true;
    }
    if (changed && (s_lg.opponent_gone != s_gone || s_lg.claim_win_in_s != s_gone_secs)) {
        s_gone = s_lg.opponent_gone;
        s_gone_secs = s_lg.claim_win_in_s;
        s_gone_at = lv_tick_get();
    }
    if (changed && s_lg.full) {
        const lichess_account_t *me = lichess_account();
        char mine = lichess_game_my_color(&s_lg, me ? me->id : "");
        if (!had_full) {
            s_human = mine == 'b' ? CC_BLACK : CC_WHITE;
            board_view_set_flipped(s_ui.board, s_human == CC_BLACK);
            clock_name(0, &s_lg.white);
            clock_name(1, &s_lg.black);
        }
        /* Keep our move on the board while lichess has not echoed it yet. */
        if (!s_lpending || lichess_game_ply_count(&s_lg) >= cc_ply_count(s_ui.game)) lichess_replay();
        if (lichess_game_over(&s_lg) && !s_lsaved_end) {
            s_lsaved_end = true;
            save_game();
        }
    }
    if (refresh) update_panel();
    else update_offer();                        /* the countdown to claiming the win */
    update_clocks();
}

static void begin_lichess_game(void)
{
    s_lsaved_end = s_lpending = false;
    s_lerr[0] = '\0';
    memset(&s_lg, 0, sizeof(s_lg));
    s_lseen = 0;
    s_offer = OFFER_NONE;
    s_offer_answered = s_gone = false;
    s_gone_secs = -1;
    lv_label_set_text(s_ui.clock_name[0], "White");
    lv_label_set_text(s_ui.clock_name[1], "Black");
    for (int i = 0; i < 2; i++) {
        lv_label_set_text(s_ui.clock_time[i], "");
        lv_label_set_text(s_ui.clock_rating[i], "");
    }
}

/* Follow a game that lichess started for us (a seek, a challenge). */
static void follow_game(const char *id)
{
    begin_lichess_game();
    lichess_session_start(id);
    lichess_session_poll(&s_lg, &s_lseen, &s_lst);
    update_panel();
}

/* Stop waiting for a game. `withdraw`: take the seek or challenge back. */
static void stop_waiting(bool withdraw)
{
    if (!s_seeking) return;
    if (s_challenged[0]) lichess_challenge_stop(withdraw);
    else lichess_seek_stop();
    s_seeking = false;
}

static void remove_incoming(const char *id)
{
    for (int i = 0; i < s_incoming_n; i++) {
        if (strcmp(s_incoming[i].id, id) != 0) continue;
        memmove(&s_incoming[i], &s_incoming[i + 1], (size_t)(s_incoming_n - i - 1) * sizeof(s_incoming[0]));
        s_incoming_n--;
        if (i == 0 && s_ui.challenge) close_challenge_box();   /* it was on screen */
        return;
    }
}

static bool dismissed(const char *id)
{
    for (int i = 0; i < DISMISSED_MAX; i++)
        if (strcmp(s_dismissed[i], id) == 0) return true;
    return false;
}

static void dismiss(const char *id)
{
    snprintf(s_dismissed[s_dismissed_next], sizeof(s_dismissed[0]), "%s", id);
    s_dismissed_next = (s_dismissed_next + 1) % DISMISSED_MAX;
}

/* Add `ev` to a list of up to INCOMING_MAX, once. */
static void add_event(lichess_event_t *list, int *n, const lichess_event_t *ev)
{
    if (dismissed(ev->id)) return;
    for (int i = 0; i < *n; i++)
        if (strcmp(list[i].id, ev->id) == 0) return;          /* resent when the stream reopens */
    if (*n == INCOMING_MAX) return;
    list[(*n)++] = *ev;
}

static void add_incoming(const lichess_event_t *ev) { add_event(s_incoming, &s_incoming_n, ev); }

static void remove_resumable(const char *id)
{
    for (int i = 0; i < s_resumable_n; i++) {
        if (strcmp(s_resumable[i].id, id) != 0) continue;
        memmove(&s_resumable[i], &s_resumable[i + 1], (size_t)(s_resumable_n - i - 1) * sizeof(s_resumable[0]));
        s_resumable_n--;
        if (i == 0 && s_ui.resume) close_resume_box();
        return;
    }
}

/* Busy with a lichess game: playing, starting or waiting for one. */
static bool lichess_busy(void)
{
    if (!on_lichess()) return false;
    if (s_seeking || s_accepted_id[0]) return true;
    if (s_lg.full) return !lichess_game_over(&s_lg) && s_lst.state != LICHESS_SESSION_FAILED;
    return s_lst.state == LICHESS_SESSION_CHALLENGING || s_lst.state == LICHESS_SESSION_CONNECTING ||
           s_lst.state == LICHESS_SESSION_LIVE || s_lst.state == LICHESS_SESSION_RECONNECTING;
}

static void on_event(const lichess_event_t *ev)
{
    if (s_seeking && s_challenged[0]) {        /* our challenge's id may be newer than the last poll */
        lichess_challenge_status_t cs;
        lichess_challenge_status(&cs);
        if (cs.id[0]) snprintf(s_challenge_id, sizeof(s_challenge_id), "%s", cs.id);
    }
    switch (ev->kind) {
    case LICHESS_EVENT_GAME_START: {
        bool waiting = s_seeking && s_mode == MODE_ONLINE;
        bool ours = waiting && (s_challenged[0]
            ? (s_challenge_id[0] && strcmp(ev->id, s_challenge_id) == 0) ||
              (strcmp(ev->source, "friend") == 0 && strcasecmp(ev->opponent_id, s_challenged) == 0)
            : strcmp(ev->source, "lobby") == 0);
        if (ours) {
            stop_waiting(false);                /* the game started: never cancel now */
            follow_game(ev->id);
        } else if (s_accepted_id[0] && strcmp(ev->id, s_accepted_id) == 0 && s_mode == MODE_ONLINE && !s_lseen) {
            s_accepted_id[0] = '\0';
            follow_game(ev->id);
        } else if (strcmp(ev->id, s_lst.game_id) != 0 && strcmp(ev->id, s_lg.id) != 0 &&
                   strcmp(ev->speed, "correspondence") != 0 &&
                   (!ev->variant[0] || strcmp(ev->variant, "standard") == 0)) {
            add_event(s_resumable, &s_resumable_n, ev);   /* a game we are not following */
        }
        break;
    }
    case LICHESS_EVENT_GAME_FINISH:
        remove_resumable(ev->id);
        break;
    case LICHESS_EVENT_CHALLENGE:
        if (ev->incoming) add_incoming(ev);
        break;
    case LICHESS_EVENT_CHALLENGE_CANCELED:
        remove_incoming(ev->id);
        break;
    case LICHESS_EVENT_CHALLENGE_DECLINED:
        remove_incoming(ev->id);
        /* Ours: say why (lichess's words), whether or not the stream said so first. */
        if (!ev->incoming && s_mode == MODE_ONLINE && !s_lseen && s_challenged[0] &&
            ((s_challenge_id[0] && strcmp(ev->id, s_challenge_id) == 0) ||
             (s_seeking && strcasecmp(ev->opponent_id, s_challenged) == 0))) {
            stop_waiting(false);
            snprintf(s_lerr, sizeof(s_lerr), "%s declined the challenge%s%s", s_challenged,
                     ev->decline_reason[0] ? ":\n" : ".", ev->decline_reason);
            update_panel();
        }
        break;
    default:
        break;
    }
}

/* Our challenge, while we wait for the player. */
static void poll_challenge(void)
{
    lichess_challenge_status_t cs;
    lichess_challenge_status(&cs);
    if (cs.id[0]) snprintf(s_challenge_id, sizeof(s_challenge_id), "%s", cs.id);
    const char *why = NULL;
    char text[160];
    if (cs.state == LICHESS_CHALLENGE_FAILED) why = cs.err;
    else if (cs.state == LICHESS_CHALLENGE_DECLINED) {
        snprintf(text, sizeof(text), "%s declined the challenge.", s_challenged);
        why = text;
    } else if (cs.state == LICHESS_CHALLENGE_CANCELED) why = "The challenge ended without a game.";
    else if (cs.state == LICHESS_CHALLENGE_ACCEPTED) {
        if (!s_seek_closed_at) s_seek_closed_at = lv_tick_get();
        else if (lv_tick_elaps(s_seek_closed_at) > 15000) why = "The challenge was accepted, but no game came.";
    }
    if (why) {
        snprintf(s_lerr, sizeof(s_lerr), "%s", why);
        stop_waiting(false);
        update_panel();
    }
}

/* The event stream: open while signed in (for that account); games from a
 * seek or a challenge start here, and challenges to us arrive here. */
static void poll_events(void)
{
    const lichess_account_t *me = lichess_account();
    if (!me) {
        if (s_events_for[0]) lichess_events_stop();
        s_events_for[0] = '\0';
        s_incoming_n = s_resumable_n = 0;
    } else if (strcmp(s_events_for, me->id) != 0 || lichess_events_state(NULL, 0) == LICHESS_EVENTS_OFF) {
        snprintf(s_events_for, sizeof(s_events_for), "%s", me->id);
        s_incoming_n = s_resumable_n = 0;
        lichess_events_start();
    }
    lichess_event_t ev;
    while (lichess_events_poll(&ev)) on_event(&ev);

    char err[128];
    lichess_challenge_answer_error(err, sizeof(err));
    if (err[0] && s_accepted_id[0]) {
        s_accepted_id[0] = '\0';
        snprintf(s_lerr, sizeof(s_lerr), "%s", err);
        update_panel();
    } else if (s_accepted_id[0] && lv_tick_elaps(s_accepted_at) > 20000) {
        s_accepted_id[0] = '\0';
        snprintf(s_lerr, sizeof(s_lerr), "lichess did not start the game: try again.");
        update_panel();
    }

    if (s_seeking && s_challenged[0]) {
        poll_challenge();
    } else if (s_seeking) {
        lichess_seek_state_t st = lichess_seek_state(err, sizeof(err));
        if (st == LICHESS_SEEK_FAILED) {
            s_seeking = false;
            snprintf(s_lerr, sizeof(s_lerr), "%s", err);
            update_panel();
        } else if (st == LICHESS_SEEK_CLOSED) {
            if (!s_seek_closed_at) s_seek_closed_at = lv_tick_get();
            else if (lv_tick_elaps(s_seek_closed_at) > 15000) {   /* closed, but no game came */
                s_seeking = false;
                lichess_seek_stop();
                snprintf(s_lerr, sizeof(s_lerr), "The seek ended without a game: try again with New.");
                update_panel();
            }
        }
    }
    maybe_show_challenge();
    maybe_show_resume();
}

static void poll_account(void);

static void poll_power(void);
static void poll_update(void);

static void poll_timer(lv_timer_t *t)
{
    (void)t;
    poll_engine();
    poll_puzzle();
    poll_tv();
    poll_analysis();
    poll_wifi();
    poll_events();
    poll_lichess();
    poll_account();
    sound_check();
    poll_power();
    poll_update();
}

/* Leave the lichess game (for a new one): resign it, or abort it if it has
 * barely started, and save it. The session sends that on its way out. */
static void leave_lichess(void)
{
    if (!on_lichess()) return;
    stop_waiting(true);
    s_accepted_id[0] = '\0';
    if (lichess_live()) {
        int plies = lichess_game_ply_count(&s_lg);
        if (plies < 2) {
            lichess_session_send(LICHESS_ACTION_ABORT, NULL);
        } else {
            lichess_session_send(LICHESS_ACTION_RESIGN, NULL);
            save_game_as(s_human == CC_WHITE ? "0-1" : "1-0");
        }
    } else if (!s_lsaved_end) {
        save_game();
    }
    lichess_session_stop();
    memset(&s_lg, 0, sizeof(s_lg));
    memset(&s_lst, 0, sizeof(s_lst));
    s_lseen = 0;
}

static bool my_lichess_turn(void)
{
    return lichess_live() && s_lst.state == LICHESS_SESSION_LIVE && !s_lpending &&
           cc_side_to_move(s_ui.game) == s_human && cc_ply_count(s_ui.game) == lichess_game_ply_count(&s_lg);
}

static void lichess_on_move(void)
{
    char uci[8];
    int n = cc_ply_count(s_ui.game);
    s_lerr[0] = '\0';
    if (n > 0 && cc_uci_at(s_ui.game, n - 1, uci, sizeof(uci)) && lichess_session_send(LICHESS_ACTION_MOVE, uci)) {
        s_lpending = true;
    } else {
        snprintf(s_lerr, sizeof(s_lerr), "Could not send the move");
        lichess_replay();
    }
    update_panel();
}

/* ---- status and buttons ------------------------------------------------- */

static void set_enabled(lv_obj_t *btn, bool on)
{
    if (on) lv_obj_remove_state(btn, LV_STATE_DISABLED);
    else lv_obj_add_state(btn, LV_STATE_DISABLED);
}

static void set_button_text(lv_obj_t *btn, const char *text)
{
    lv_label_set_text(lv_obj_get_child(btn, 0), text);
}

static offer_t current_offer(void)
{
    if (!lichess_live()) return OFFER_NONE;
    bool white = s_human == CC_WHITE;
    if (s_lg.opponent_gone) return OFFER_GONE;
    if (white ? s_lg.btakeback : s_lg.wtakeback) return OFFER_TAKEBACK;
    if (white ? s_lg.bdraw : s_lg.wdraw) return OFFER_DRAW;
    if (white ? s_lg.wtakeback : s_lg.btakeback) return OFFER_MY_TAKEBACK;
    if (white ? s_lg.wdraw : s_lg.bdraw) return OFFER_MY_DRAW;
    return OFFER_NONE;
}

static void set_text_if_changed(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

static void update_offer(void)
{
    offer_t o = current_offer();
    if (o != s_offer) {
        s_offer = o;
        s_offer_answered = false;
    }
    lv_obj_update_flag(s_ui.offer, LV_OBJ_FLAG_HIDDEN, o == OFFER_NONE);
    if (o == OFFER_NONE) return;

    char text[96];
    const char *yes = NULL, *no = NULL;
    const char *who = opponent_name();
    switch (o) {
    case OFFER_GONE: {
        int left = s_gone_secs < 0 ? 0 : s_gone_secs - (int)(lv_tick_elaps(s_gone_at) / 1000);
        if (left > 0) snprintf(text, sizeof(text), "%s left the game.\nYou can claim the win in %d s.", who, left);
        else {
            snprintf(text, sizeof(text), "%s left the game.", who);
            yes = "Claim win";
        }
        break;
    }
    case OFFER_TAKEBACK:
        snprintf(text, sizeof(text), "%s asks to take back a move.", who);
        yes = "Accept"; no = "Decline";
        break;
    case OFFER_DRAW:
        snprintf(text, sizeof(text), "%s offers a draw.", who);
        yes = "Accept"; no = "Decline";
        break;
    case OFFER_MY_TAKEBACK:
        snprintf(text, sizeof(text), "You asked to take back your move.");
        break;
    default:
        snprintf(text, sizeof(text), "You offered a draw.");
        break;
    }
    set_text_if_changed(s_ui.offer_text, text);
    lv_obj_update_flag(s_ui.offer_yes, LV_OBJ_FLAG_HIDDEN, !yes);
    lv_obj_update_flag(s_ui.offer_no, LV_OBJ_FLAG_HIDDEN, !no);
    if (yes) set_text_if_changed(lv_obj_get_child(s_ui.offer_yes, 0), yes);
    set_enabled(s_ui.offer_yes, !s_offer_answered);
    set_enabled(s_ui.offer_no, !s_offer_answered);
}

static void update_lichess_status(void)
{
    uint32_t color = PANEL_TEXT;
    const char *check = cc_in_check(s_ui.game) ? "\nCheck!" : "";
    update_offer();
    if (s_mode == MODE_ONLINE && !s_lseen) {           /* no game yet: the seek */
        if (s_seeking && s_challenged[0]) {
            lv_label_set_text_fmt(s_ui.status, "Waiting for %s to accept\n(%s)...", s_challenged, s_seek_text);
        } else if (s_seeking) {
            lv_label_set_text_fmt(s_ui.status, "Searching for an opponent\n(%s)...", s_seek_text);
        } else if (s_accepted_id[0]) {
            lv_label_set_text_fmt(s_ui.status, "Starting the game against %s...", s_accepted_name);
        } else {
            lv_label_set_text(s_ui.status, s_lerr[0] ? s_lerr
                              : s_challenged[0] ? "No game: tap New to challenge again."
                                                : "No game: tap New to search again.");
            color = s_lerr[0] ? ERROR_RED : PANEL_TEXT;
        }
        lv_obj_set_style_text_color(s_ui.status, lv_color_hex(color), 0);
        board_view_set_input_enabled(s_ui.board, false);
        lv_obj_add_flag(s_ui.clocks, LV_OBJ_FLAG_HIDDEN);
        set_button_text(s_ui.resign, "Cancel");
        set_enabled(s_ui.resign, s_seeking);
        set_enabled(s_ui.draw, false);
        set_enabled(s_ui.undo, false);
        return;
    }
    if (s_lst.state == LICHESS_SESSION_FAILED) {
        lv_label_set_text(s_ui.status, s_lst.err);
        color = ERROR_RED;
    } else if (s_lg.full && lichess_game_over(&s_lg)) {
        char why[64];
        lichess_end_text(why, sizeof(why));
        const char *res = lichess_result();
        lv_label_set_text_fmt(s_ui.status, "%s\n%s", why, res ? res : "");
        color = GAME_OVER;
    } else if (s_lst.state == LICHESS_SESSION_CHALLENGING) {
        lv_label_set_text_fmt(s_ui.status, "Asking lichess for a game (AI level %d)...", s_level);
    } else if (!s_lg.full) {
        lv_label_set_text(s_ui.status, "Connecting to lichess...");
    } else if (s_lst.state == LICHESS_SESSION_RECONNECTING) {
        lv_label_set_text_fmt(s_ui.status, "Reconnecting to lichess\n(%s)", s_lst.err);
        color = ERROR_RED;
    } else if (s_lerr[0]) {
        lv_label_set_text(s_ui.status, s_lerr);
        color = ERROR_RED;
    } else {
        if (s_lpending) lv_label_set_text(s_ui.status, "Sending your move...");
        else if (cc_side_to_move(s_ui.game) == s_human)
            lv_label_set_text_fmt(s_ui.status, "Your move (vs %s)%s", opponent_name(), check);
        else lv_label_set_text_fmt(s_ui.status, "%s is thinking...", opponent_name());
    }
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(color), 0);
    board_view_set_input_enabled(s_ui.board, my_lichess_turn());

    bool live = lichess_live() && s_lst.state == LICHESS_SESSION_LIVE;
    int plies = lichess_game_ply_count(&s_lg);
    set_button_text(s_ui.resign, plies < 2 ? "Abort" : "Resign");
    set_enabled(s_ui.resign, live);
    bool white = s_human == CC_WHITE;
    bool draws = s_lg.wdraw || s_lg.bdraw, takebacks = s_lg.wtakeback || s_lg.btakeback;
    set_enabled(s_ui.draw, live && plies >= 2 && !draws);
    /* Undo asks the opponent to take back our last move. */
    set_enabled(s_ui.undo, live && plies >= (white ? 1 : 2) && !takebacks && !s_lpending);
}

/* ---- puzzles ------------------------------------------------------------ */

static int uci_square(const char *s) { return CC_SQ(s[0] - 'a', s[1] - '1'); }

static bool pz_solved(void) { return s_pz_ready && s_pz_step >= s_pz.solution_len; }

/* The solver's turn: their move is next and nothing is being played for them. */
static bool pz_my_turn(void)
{
    return s_pz_ready && !pz_solved() && !s_pz_showing && !s_pz_next_at && s_pz_step % 2 == 0;
}

static void pz_say(const char *msg, bool bad)
{
    snprintf(s_pz_msg, sizeof(s_pz_msg), "%s", msg);
    s_pz_msg_bad = bad;
}

static void update_puzzle_panel(void)
{
    uint32_t color = PANEL_TEXT;
    const char *side = s_human == CC_WHITE ? "white" : "black";
    if (s_pz_loading) {
        lv_label_set_text(s_ui.status, "Loading the puzzle...");
    } else if (!s_pz_ready) {
        lv_label_set_text(s_ui.status, s_pz_msg[0] ? s_pz_msg : "No puzzle.");
        color = ERROR_RED;
    } else if (pz_solved()) {
        lv_label_set_text_fmt(s_ui.status, "Puzzle %s (rating %d)\n%s", s_pz.id, s_pz.rating,
                              s_pz_helped ? "Solved, with help." : "Solved!");
        color = GAME_OVER;
    } else {
        if (s_pz_msg[0]) lv_label_set_text_fmt(s_ui.status, "Puzzle %s (rating %d)\n%s", s_pz.id, s_pz.rating, s_pz_msg);
        else lv_label_set_text_fmt(s_ui.status, "Puzzle %s (rating %d)\nFind the best move for %s.",
                                   s_pz.id, s_pz.rating, side);
        if (s_pz_msg_bad) color = ERROR_RED;
    }
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(color), 0);
    board_view_set_input_enabled(s_ui.board, pz_my_turn());

    lv_obj_add_flag(s_ui.undo, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_ui.resign, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_ui.draw, LV_OBJ_FLAG_HIDDEN);
    /* Solution / Next, and Hint. */
    bool done = pz_solved() || (!s_pz_ready && !s_pz_loading);
    set_button_text(s_ui.resign, done ? "Next" : "Solution");
    set_enabled(s_ui.resign, done || (s_pz_ready && !s_pz_showing));
    set_button_text(s_ui.draw, "Hint");
    set_enabled(s_ui.draw, pz_my_turn());
    sync_moves();
}

static void start_puzzle(bool daily);

/* The solver moved: right (lichess replies), or not (taken back). */
static void puzzle_on_move(void)
{
    int n = cc_ply_count(s_ui.game);
    char uci[8];
    if (!s_pz_ready || n == 0 || !cc_uci_at(s_ui.game, n - 1, uci, sizeof(uci))) return;
    /* lichess takes any mate where the solution mates. */
    if (strcmp(uci, s_pz.solution[s_pz_step]) == 0 || cc_status(s_ui.game) == CC_CHECKMATE) {
        s_pz_step++;
        pz_say(pz_solved() ? "" : "Best move! Keep going.", false);
        if (!pz_solved()) s_pz_next_at = lv_tick_get();      /* lichess's reply, shortly */
    } else {
        cc_undo(s_ui.game);
        s_pz_helped = true;
        pz_say("That is not the move: try again.", true);
        board_view_refresh(s_ui.board);
    }
    update_panel();
}

/* Play the next move of the solution for the board (a reply, or a shown move). */
static void puzzle_play_next(void)
{
    s_pz_next_at = 0;
    if (pz_solved()) return;
    if (!cc_move_uci(s_ui.game, s_pz.solution[s_pz_step], NULL, 0)) {
        pz_say("The Tab5 could not play the solution.", true);
        s_pz_showing = false;
    } else {
        s_pz_step++;
        if (s_pz_showing && !pz_solved()) s_pz_next_at = lv_tick_get();
        else s_pz_showing = false;
    }
    board_view_refresh(s_ui.board);
    update_panel();
}

static void poll_puzzle(void)
{
    if (s_mode != MODE_PUZZLE) return;
    if (s_pz_loading) {
        char err[128];
        lichess_puzzle_state_t st = lichess_puzzle_take(&s_pz, err, sizeof(err));
        if (st == LICHESS_PUZZLE_LOADING) return;
        s_pz_loading = false;
        if (st == LICHESS_PUZZLE_READY && cc_set_fen(s_ui.game, s_pz.fen)) {
            s_pz_ready = true;
            s_human = cc_side_to_move(s_ui.game);
            board_view_set_flipped(s_ui.board, s_human == CC_BLACK);
            if (strlen(s_pz.last_move) >= 4)
                board_view_set_move_before(s_ui.board, uci_square(s_pz.last_move), uci_square(s_pz.last_move + 2));
            board_view_refresh(s_ui.board);
        } else {
            pz_say(st == LICHESS_PUZZLE_READY ? "lichess sent a puzzle the Tab5 cannot read." : err, true);
        }
        update_panel();
        return;
    }
    /* lichess's reply after a pause, the shown solution a move at a time. */
    if (s_pz_next_at && lv_tick_elaps(s_pz_next_at) > (s_pz_showing ? 900u : 500u)) puzzle_play_next();
}

static void hint_clicked_puzzle(void)
{
    if (!pz_my_turn()) return;
    static const char *const names[] = { "", "pawn", "knight", "bishop", "rook", "queen", "king" };
    int from = uci_square(s_pz.solution[s_pz_step]);
    cc_piece_t p = cc_piece_at(s_ui.game, from);
    int kind = (int)p >= (int)CC_BP ? (int)p - (int)CC_BP + 1 : (int)p;
    char msg[64];
    snprintf(msg, sizeof(msg), "Hint: move the %s on %c%c.", names[kind], s_pz.solution[s_pz_step][0],
             s_pz.solution[s_pz_step][1]);
    s_pz_helped = true;
    pz_say(msg, false);
    update_panel();
}

static void solution_clicked_puzzle(void)
{
    if (pz_solved() || (!s_pz_ready && !s_pz_loading)) {   /* Next */
        start_puzzle(false);
        return;
    }
    if (!s_pz_ready || s_pz_showing) return;
    s_pz_helped = s_pz_showing = true;
    pz_say("The solution:", false);
    s_pz_next_at = lv_tick_get() - 1000;        /* the first move at once */
    update_panel();
}

/* ---- lichess TV ---------------------------------------------------------- */

/* The FEN's position and side to move ("board w"), for comparing positions. */
static void fen_position(const char *fen, char *out, size_t len)
{
    snprintf(out, len, "%s", fen);
    char *sp = strchr(out, ' ');
    if (sp && sp[1]) sp[2] = '\0';
}

/* The board's position, as fen_position gives it. */
static void board_position(char *out, size_t len)
{
    char fen[100];
    cc_get_fen(s_ui.game, fen, sizeof(fen));
    fen_position(fen, out, len);
}

static void tv_player_text(int i)
{
    const lichess_tv_player_t *p = &s_tv.player[i];
    char name[48];
    if (!s_tv.id[0]) snprintf(name, sizeof(name), "%s", i ? "Black" : "White");
    else if (p->title[0]) snprintf(name, sizeof(name), "%s %s", p->title, p->name);
    else snprintf(name, sizeof(name), "%s", p->name);
    set_text_if_changed(s_ui.clock_name[i], name);
    char rating[16] = "";
    if (s_tv.id[0] && p->rating > 0) snprintf(rating, sizeof(rating), "%d", p->rating);
    set_text_if_changed(s_ui.clock_rating[i], rating);
}

/* The side to move loses the time since the last line arrived. */
static void update_tv_clocks(void)
{
    int running = s_tv.id[0] && cc_status(s_ui.game) == CC_ONGOING &&
                  lichess_tv_state(NULL, 0) == LICHESS_TV_LIVE ? (cc_side_to_move(s_ui.game) == CC_BLACK) : -1;
    for (int i = 0; i < 2; i++) {
        int secs = s_tv.player[i].seconds;
        char t[16] = "";
        int ms = secs * 1000 - (running == i ? (int)lv_tick_elaps(s_tv_at) : 0);
        if (s_tv.id[0] && secs >= 0) fmt_clock(t, sizeof(t), ms);
        set_text_if_changed(s_ui.clock_time[i], t);
        lv_obj_set_style_text_color(s_ui.clock_time[i], lv_color_hex(ms < 20000 && running == i ? ERROR_RED :
                                                                     PANEL_TEXT), 0);
        lv_obj_set_style_bg_color(lv_obj_get_parent(lv_obj_get_parent(s_ui.clock_time[i])),
                                  lv_color_hex(running == i ? CLOCK_ON_BG : PANEL_BG), 0);
    }
}

static void update_tv_panel(void)
{
    char err[96];
    lichess_tv_state_t st = lichess_tv_state(err, sizeof(err));
    cc_status_t gs = cc_status(s_ui.game);
    uint32_t color = PANEL_TEXT;
    if (st == LICHESS_TV_OFF) {
        lv_label_set_text(s_ui.status, "Could not start lichess TV.");
        color = ERROR_RED;
    } else if (st == LICHESS_TV_RECONNECTING) {
        lv_label_set_text_fmt(s_ui.status, "lichess TV: %s.\nConnecting again...", err);
        color = ERROR_RED;
    } else if (!s_tv.id[0]) {
        lv_label_set_text(s_ui.status, "Connecting to lichess TV...");
    } else if (gs == CC_CHECKMATE) {
        lv_label_set_text_fmt(s_ui.status, "lichess TV: checkmate, %s wins.\nThe next game comes shortly.",
                              cc_side_to_move(s_ui.game) == CC_WHITE ? "black" : "white");
        color = GAME_OVER;
    } else if (gs != CC_ONGOING) {
        lv_label_set_text_fmt(s_ui.status, "lichess TV: %s.\nThe next game comes shortly.", cc_status_text(gs));
        color = GAME_OVER;
    } else {
        lv_label_set_text(s_ui.status, "lichess TV: the featured game.\nThe next one follows when it ends.");
    }
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(color), 0);
    board_view_set_input_enabled(s_ui.board, false);
    lv_obj_remove_flag(s_ui.clocks, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.offer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.undo, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.resign, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.draw, LV_OBJ_FLAG_HIDDEN);
    tv_player_text(0);
    tv_player_text(1);
    update_tv_clocks();
}

/* A line from the feed: the next move of the game on the board (kept in the
 * move list), or a new game (or a position that does not follow: set it). */
static void tv_show(void)
{
    s_tv_at = lv_tick_get();
    if (!s_tv.id[0]) return;
    char want[100], got[100];
    fen_position(s_tv.fen, want, sizeof(want));
    board_position(got, sizeof(got));
    if (strcmp(want, got) == 0) return;                 /* already there */
    bool followed = false;
    if (s_tv.last_move[0] && cc_move_uci(s_ui.game, s_tv.last_move, NULL, 0)) {
        board_position(got, sizeof(got));
        followed = strcmp(want, got) == 0;
        if (!followed) cc_undo(s_ui.game);
    }
    if (!followed) {
        if (!cc_set_fen(s_ui.game, s_tv.fen)) return;
        int from = -1, to = -1;
        if (strlen(s_tv.last_move) >= 4) {
            from = CC_SQ(s_tv.last_move[0] - 'a', s_tv.last_move[1] - '1');
            to = CC_SQ(s_tv.last_move[2] - 'a', s_tv.last_move[3] - '1');
        }
        board_view_set_move_before(s_ui.board, from, to);
        sync_moves_from(true);
    }
    board_view_refresh(s_ui.board);
}

static void poll_tv(void)
{
    if (s_mode != MODE_TV) {
        if (lichess_tv_state(NULL, 0) != LICHESS_TV_OFF) lichess_tv_stop();   /* left for a game */
        return;
    }
    static lichess_tv_state_t last_st;
    lichess_tv_state_t st = lichess_tv_state(NULL, 0);
    bool changed = st != last_st;
    last_st = st;
    if (lichess_tv_poll(&s_tv, &s_tv_seen)) {
        if (strcmp(s_tv_game, s_tv.id) != 0) {             /* the next game */
            snprintf(s_tv_game, sizeof(s_tv_game), "%s", s_tv.id);
            board_view_set_flipped(s_ui.board, s_tv.orientation == 'b');
        }
        tv_show();
        changed = true;
    }
    if (changed) update_panel();
    else update_tv_clocks();
}

/* ---- analysis: the eval bar and hints ------------------------------------ */

static bool analysis_allowed(void)
{
    return s_mode == MODE_FRIEND || s_mode == MODE_COMPUTER || s_mode == MODE_REVIEW;   /* never lichess games */
}

/* "+0.3", "-1.2", "+12", "#3", "#-2" (white's side). */
static void eval_text(const engine_move_t *m, char *out, size_t len)
{
    if (m->has_mate) {
        snprintf(out, len, "#%d", m->mate);
    } else {
        int cp = m->eval_cp, a = cp < 0 ? -cp : cp;
        if (a >= 1000) snprintf(out, len, "%c%d", cp < 0 ? '-' : '+', a / 100);
        else snprintf(out, len, "%c%d.%d", cp < 0 ? '-' : '+', (a + 5) / 100, (a + 5) / 10 % 10);   /* rounded */
    }
}

static void update_eval_bar(void)
{
    bool show = s_evalbar_on && analysis_allowed();
    lv_obj_update_flag(s_ui.eval_bar, LV_OBJ_FLAG_HIDDEN, !show);
    if (!show) return;
    char text[16] = "...";
    cc_status_t st = cc_status(s_ui.game);
    if (st == CC_CHECKMATE) {
        s_bar_white = cc_side_to_move(s_ui.game) == CC_WHITE ? 0.0f : 1.0f;
        snprintf(text, sizeof(text), "%s", cc_side_to_move(s_ui.game) == CC_WHITE ? "0-1" : "1-0");
    } else if (st != CC_ONGOING) {
        s_bar_white = 0.5f;
        snprintf(text, sizeof(text), "1/2");
    } else if (s_an_have && s_an.ok) {
        const engine_move_t *m = &s_an.move;
        if (m->has_mate) s_bar_white = m->mate > 0 ? 1.0f : m->mate < 0 ? 0.0f : 0.5f;
        else s_bar_white = 1.0f / (1.0f + expf(-0.00368208f * (float)m->eval_cp));   /* lichess's winning chances */
        eval_text(m, text, sizeof(text));
    } else if (s_an_have) {
        snprintf(text, sizeof(text), "?");
    }
    /* White's part grows from white's side of the board. */
    bool flipped = board_view_flipped(s_ui.board);
    int32_t h = lv_obj_get_content_height(s_ui.eval_bar);
    if (h <= 0) h = EVAL_BAR_H;
    int32_t wh = (int32_t)(s_bar_white * (float)h + 0.5f);
    lv_obj_set_height(s_ui.eval_white, wh);
    lv_obj_align(s_ui.eval_white, flipped ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID, 0, 0);
    /* The number at the end of the side that is better, in that side's ink. */
    bool white_better = s_bar_white >= 0.5f;
    lv_label_set_text(s_ui.eval_label, text);
    lv_obj_set_style_text_color(s_ui.eval_label, lv_color_hex(white_better ? 0x262421 : 0xE8E6E3), 0);
    lv_obj_align(s_ui.eval_label, white_better == !flipped ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_TOP_MID, 0,
                 white_better == !flipped ? -4 : 4);
}

/* The hint for the answer in s_an: the move on the board and in words. */
static void show_hint(void)
{
    if (!s_an.ok) {
        snprintf(s_hint_text, sizeof(s_hint_text), "No hint: %s.", s_an.err);
        return;
    }
    const char *u = s_an.move.uci;
    char san[16] = "";
    if (cc_move_uci(s_ui.game, u, san, sizeof(san))) cc_undo(s_ui.game);   /* only for its name */
    else snprintf(san, sizeof(san), "%s", u);
    board_view_set_hint(s_ui.board, CC_SQ(u[0] - 'a', u[1] - '1'), CC_SQ(u[2] - 'a', u[3] - '1'));
    const char *src = s_an.move.source ? s_an.move.source : "the engine";
    const char *what = s_mode == MODE_REVIEW ? "Best move" : "Hint";
    if (s_an.move.depth > 0)
        snprintf(s_hint_text, sizeof(s_hint_text), "%s: %s (%s, depth %d).", what, san, src, s_an.move.depth);
    else
        snprintf(s_hint_text, sizeof(s_hint_text), "%s: %s (%s).", what, san, src);
}

static void clear_hint(void)
{
    s_hint_wanted = false;
    s_hint_text[0] = '\0';
    board_view_set_hint(s_ui.board, -1, -1);
}

static void poll_analysis(void)
{
    if (!analysis_allowed()) {
        if (s_an_fen[0] || s_hint_text[0]) {
            engine_eval_cancel();
            s_an_fen[0] = s_an_asked[0] = '\0';
            s_an_have = false;
            clear_hint();
        }
        if (!lv_obj_has_flag(s_ui.eval_bar, LV_OBJ_FLAG_HIDDEN)) update_eval_bar();
        return;
    }
    char fen[ENGINE_EVAL_FEN_MAX];
    cc_get_fen(s_ui.game, fen, sizeof(fen));
    bool changed = false;
    if (strcmp(fen, s_an_fen) != 0) {               /* a move, an undo, a new game */
        snprintf(s_an_fen, sizeof(s_an_fen), "%s", fen);
        s_an_have = false;
        bool had_hint = s_hint_text[0] || s_hint_wanted;
        clear_hint();
        changed = true;
        if (had_hint) update_panel();
    }
    /* Offline (at boot, say) nothing is asked: that would only fail, and
     * Stockfish's first service would be skipped for minutes after. */
    bool want = (s_evalbar_on || s_hint_wanted) && cc_status(s_ui.game) == CC_ONGOING && hal_wifi_connected();
    if (s_an_have && !s_an.ok && s_evalbar_on && lv_tick_elaps(s_an_at) > ANALYSIS_RETRY_MS) {
        s_an_have = false;                          /* the bar asks again */
        s_an_asked[0] = '\0';
    }
    if (want && !s_an_have && strcmp(fen, s_an_asked) != 0) {
        snprintf(s_an_asked, sizeof(s_an_asked), "%s", fen);
        if (!engine_eval_ask(&s_analysis, fen, ANALYSIS_DEPTH)) s_an_asked[0] = '\0';   /* again next time */
    }
    engine_eval_result_t r;
    if (engine_eval_poll(&r) && strcmp(r.fen, s_an_fen) == 0) {
        s_an = r;
        s_an_have = true;
        s_an_at = lv_tick_get();
        changed = true;
        if (s_hint_wanted) {
            s_hint_wanted = false;
            show_hint();
            update_panel();
        }
    }
    if (changed) update_eval_bar();
}

static void hint_clicked(void)
{
    if (!analysis_allowed() || cc_status(s_ui.game) != CC_ONGOING) return;
    if (!s_an_have && !hal_wifi_connected()) {
        snprintf(s_hint_text, sizeof(s_hint_text), "%s: no network.", s_mode == MODE_REVIEW ? "No best move" : "No hint");
    } else if (s_an_have) {
        show_hint();
    } else {
        s_hint_wanted = true;
        snprintf(s_hint_text, sizeof(s_hint_text), "%s", s_mode == MODE_REVIEW ? "Looking for the best move..."
                                                                                : "Looking for a hint...");
    }
    update_panel();
    poll_analysis();
}

static void set_evalbar(bool on)
{
    s_evalbar_on = on;
    hal_storage_set_str("evalbar", on ? "1" : "0");
    s_an_asked[0] = '\0';
    update_eval_bar();
    poll_analysis();
}

/* ---- reviewing a saved game ---------------------------------------------- */

static void update_review_panel(void)
{
    int total = cc_ply_count(s_rv_full);
    const char *res = s_rv_info.result[0] && strcmp(s_rv_info.result, "*") != 0 ? s_rv_info.result : "unfinished";
    char line2[140];
    if (s_rv_err[0]) {
        snprintf(line2, sizeof(line2), "Could not read it all: %s", s_rv_err);
    } else if (s_rv_ply == 0) {
        snprintf(line2, sizeof(line2), "Start: %d moves. Step through with the arrows.", (total + 1) / 2);
    } else {
        int i = s_rv_ply - 1;
        bool white = (cc_side_to_move(s_ui.game) == CC_BLACK);    /* the move just played was white's */
        snprintf(line2, sizeof(line2), "%d%s %s (move %d of %d)", cc_move_number_of(s_rv_full, i),
                 white ? "." : "...", cc_san_at(s_rv_full, i), s_rv_ply, total);
    }
    char text[400];
    snprintf(text, sizeof(text), "%s vs %s, %s\n%s", s_rv_info.white[0] ? s_rv_info.white : "?",
             s_rv_info.black[0] ? s_rv_info.black : "?", res, line2);
    if (s_hint_text[0]) {
        size_t n = strlen(text);
        snprintf(text + n, sizeof(text) - n, "\n%s", s_hint_text);
    }
    lv_label_set_text(s_ui.status, text);
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(s_rv_err[0] ? ERROR_RED : PANEL_TEXT), 0);
    board_view_set_input_enabled(s_ui.board, false);
    lv_obj_add_flag(s_ui.clocks, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.offer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.undo, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.resign, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_ui.draw, LV_OBJ_FLAG_HIDDEN);
    set_button_text(s_ui.draw, "Best move");
    set_enabled(s_ui.draw, cc_status(s_ui.game) == CC_ONGOING && !s_hint_wanted);
    set_enabled(s_ui.nav_first, s_rv_ply > 0);
    set_enabled(s_ui.nav_back, s_rv_ply > 0);
    set_enabled(s_ui.nav_next, s_rv_ply < total);
    set_enabled(s_ui.nav_last, s_rv_ply < total);
    sync_moves();
}

/* Show the position after `ply` moves of the game under review. */
static void review_go(int ply)
{
    if (s_mode != MODE_REVIEW) return;
    int total = cc_ply_count(s_rv_full);
    if (ply < 0) ply = 0;
    if (ply > total) ply = total;
    char uci[8];
    while (s_rv_ply < ply && cc_uci_at(s_rv_full, s_rv_ply, uci, sizeof(uci)) && cc_move_uci(s_ui.game, uci, NULL, 0))
        s_rv_ply++;
    while (s_rv_ply > ply && cc_undo(s_ui.game)) s_rv_ply--;
    board_view_refresh(s_ui.board);
    update_panel();
}

static void nav_clicked(lv_event_t *e)
{
    int step = (int)(intptr_t)lv_event_get_user_data(e);    /* -2 first, -1 back, 1 next, 2 last */
    review_go(step == -2 ? 0 : step == 2 ? cc_ply_count(s_rv_full) : s_rv_ply + step);
}

/* A tap on a move in the list: the position after it. */
static void move_cell_clicked(lv_event_t *e)
{
    if (s_mode != MODE_REVIEW) return;
    lv_obj_t *cell = lv_event_get_target(e);
    int col = (int)lv_obj_get_index(cell), row = (int)lv_obj_get_index(lv_obj_get_parent(cell));
    if (col < 1) return;
    int n = cc_ply_count(s_rv_full);
    bool black_first = (cc_side_to_move(s_rv_full) == CC_BLACK) == (n % 2 == 0);
    int ply = 2 * row - (black_first ? 1 : 0) + (col - 1);     /* the move in that cell */
    if (ply >= 0 && ply < n) review_go(ply + 1);
}

static void update_panel(void)
{
    cc_game_t *g = s_ui.game;
    bool lichess = on_lichess();
    lv_obj_update_flag(s_ui.nav, LV_OBJ_FLAG_HIDDEN, s_mode != MODE_REVIEW);
    if (s_mode == MODE_REVIEW) {
        update_review_panel();
        return;
    }
    if (s_mode == MODE_PUZZLE) {
        lv_obj_add_flag(s_ui.clocks, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ui.offer, LV_OBJ_FLAG_HIDDEN);
        update_puzzle_panel();
        return;
    }
    if (s_mode == MODE_TV) {
        update_tv_panel();
        sync_moves();
        return;
    }
    lv_obj_remove_flag(s_ui.undo, LV_OBJ_FLAG_HIDDEN);
    set_button_text(s_ui.draw, lichess ? "Draw" : "Hint");     /* Hint: games against a friend or the computer */
    lv_obj_update_flag(s_ui.clocks, LV_OBJ_FLAG_HIDDEN, !lichess);
    if (!lichess) lv_obj_add_flag(s_ui.offer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_flag(s_ui.resign, LV_OBJ_FLAG_HIDDEN, !lichess);
    lv_obj_remove_flag(s_ui.draw, LV_OBJ_FLAG_HIDDEN);
    if (lichess) {
        lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
        update_lichess_status();
        sync_moves();
        return;
    }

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
    if (s_hint_text[0] && st == CC_ONGOING) {
        char cur[160];
        snprintf(cur, sizeof(cur), "%s", lv_label_get_text(s_ui.status));
        lv_label_set_text_fmt(s_ui.status, "%s\n%s", cur, s_hint_text);
    }
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(color), 0);
    board_view_set_input_enabled(s_ui.board, st == CC_ONGOING && !computer_to_move());

    /* Undo takes back the player's last move (and the reply to it). */
    int n = cc_ply_count(g);
    bool can_undo = s_mode == MODE_FRIEND ? n > 0 : n >= (s_human == CC_WHITE ? 1 : 2);
    set_enabled(s_ui.undo, can_undo);
    lv_obj_update_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN, s_engine_err[0] == '\0' || st != CC_ONGOING);
    set_enabled(s_ui.draw, st == CC_ONGOING && !computer_to_move() && !s_hint_wanted);
    sync_moves();
}

/* ---- sounds ------------------------------------------------------------ */

/* The game on the board has ended (a lichess game also by resignation,
 * time or agreement; a puzzle when it is solved). */
static bool game_over_now(void)
{
    if (on_lichess()) return s_lg.full && lichess_game_over(&s_lg);
    if (s_mode == MODE_PUZZLE) return pz_solved();
    return cc_status(s_ui.game) != CC_ONGOING;
}

static const char *sound_game_id(void)
{
    if (on_lichess()) return s_lg.id;
    if (s_mode == MODE_TV) return s_tv.id;
    if (s_mode == MODE_PUZZLE) return s_pz.id;
    return "";
}

/* One move more in the same game: its sound (the end of the game, check,
 * a capture or a move). A game that ends without a move (resigned, on time,
 * a puzzle solved) has the end sound. Anything else (a new game, a jump in a
 * review, a move taken back) is silent. Safe to call any time. */
static void sound_check(void)
{
    const char *id = sound_game_id();
    int n = cc_ply_count(s_ui.game);
    char last[8] = "", prev[8] = "";
    if (n > 0) cc_uci_at(s_ui.game, n - 1, last, sizeof(last));
    if (n > 1) cc_uci_at(s_ui.game, n - 2, prev, sizeof(prev));
    bool over = game_over_now();
    bool same = s_snd.mode == (int)s_mode && strcmp(s_snd.id, id) == 0;
    if (same && n == s_snd.plies + 1 && strcmp(prev, s_snd.last) == 0) {
        const char *san = cc_san_at(s_ui.game, n - 1);
        hal_sound_t snd = HAL_SND_MOVE;
        if (over && !s_snd.over) snd = HAL_SND_GAME_END;
        else if (san && strchr(san, '+')) snd = HAL_SND_CHECK;
        else if (san && strchr(san, 'x')) snd = HAL_SND_CAPTURE;
        hal_audio_play(snd);
    } else if (same && over && !s_snd.over && n == s_snd.plies) {
        hal_audio_play(HAL_SND_GAME_END);
    }
    if (!same) s_snd.low_time = false;
    s_snd.mode = (int)s_mode;
    snprintf(s_snd.id, sizeof(s_snd.id), "%s", id);
    s_snd.plies = n;
    snprintf(s_snd.last, sizeof(s_snd.last), "%s", last);
    s_snd.over = over;
}

static void set_sound_level(int level)
{
    s_sound_level = level;
    hal_audio_set_volume(SOUND_VOLUMES[level]);
    char v[4];
    snprintf(v, sizeof(v), "%d", level);
    hal_storage_set_str("sound", v);
}

static void set_bright_level(int level)
{
    s_bright_level = level;
    hal_display_set_brightness(BRIGHT_LEVELS[level]);
    char v[4];
    snprintf(v, sizeof(v), "%d", level);
    hal_storage_set_str("bright", v);
}

static void set_board_theme(int theme)
{
    s_board_theme = theme;
    board_view_set_theme(s_ui.board, theme);
    char v[12];
    snprintf(v, sizeof(v), "%d", theme);
    hal_storage_set_str("board", v);
}

/* ---- battery, sleep and switching off ------------------------------------ */

/* A small battery by the menu button: five bars for the charge left (one
 * for every 20%), red when it runs low; while it charges a bolt sits in it
 * and the bars fill up from the charge left, again and again. The
 * percentage is below it. Together they are as tall as the title. */
#define BATT_W 46
#define BATT_H 20
#define BATT_BARS 5
#define BATT_ANIM_MS 450
#define BOLT_COLOR 0xE8B931
static int s_batt_level = -1;               /* bars for the charge left, 1..5 */
static bool s_batt_charging;
static int s_batt_frame;

static void draw_battery_bars(void)
{
    int lit = s_batt_level;
    if (s_batt_charging && s_batt_level < BATT_BARS)
        lit = s_batt_level + s_batt_frame % (BATT_BARS - s_batt_level + 1);
    for (int i = 0; i < BATT_BARS; i++)
        lv_obj_set_style_bg_opa(s_ui.battery_bar[i], i < lit ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

static void battery_anim(lv_timer_t *t)
{
    (void)t;
    if (!s_batt_charging || s_batt_level >= BATT_BARS) return;
    s_batt_frame++;
    draw_battery_bars();
}

static void update_battery(void)
{
    int pct = hal_battery_percent();
    lv_obj_update_flag(s_ui.battery, LV_OBJ_FLAG_HIDDEN, pct < 0);
    if (pct < 0) return;
    bool charging = hal_power_external();
    bool low = pct <= 10 && !charging;
    uint32_t c = low ? ERROR_RED : PANEL_MUTED;
    lv_obj_set_style_border_color(s_ui.battery_body, lv_color_hex(c), 0);
    lv_obj_set_style_bg_color(s_ui.battery_tip, lv_color_hex(c), 0);
    for (int i = 0; i < BATT_BARS; i++) lv_obj_set_style_bg_color(s_ui.battery_bar[i], lv_color_hex(c), 0);
    int level = (pct + 19) / 20;
    s_batt_level = level < 1 ? 1 : level > BATT_BARS ? BATT_BARS : level;
    if (charging != s_batt_charging) s_batt_frame = 0;
    s_batt_charging = charging;
    draw_battery_bars();
    lv_obj_update_flag(s_ui.battery_bolt, LV_OBJ_FLAG_HIDDEN, !charging);
    lv_label_set_text_fmt(s_ui.battery_pct, "%d%%", pct);
    lv_obj_set_style_text_color(s_ui.battery_pct, lv_color_hex(c), 0);
}

static lv_obj_t *plain_obj(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void create_battery(lv_obj_t *parent)
{
    lv_obj_t *col = plain_obj(parent);
    s_ui.battery = col;
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 0, 0);
    lv_obj_set_style_translate_y(col, 1, 0);           /* centred on the title's digits */
    lv_obj_t *icon = plain_obj(col);
    lv_obj_set_size(icon, BATT_W + 4, BATT_H);
    s_ui.battery_body = plain_obj(icon);
    lv_obj_set_size(s_ui.battery_body, BATT_W, BATT_H);
    lv_obj_set_style_border_width(s_ui.battery_body, 2, 0);
    lv_obj_set_style_radius(s_ui.battery_body, 3, 0);
    lv_obj_set_style_pad_all(s_ui.battery_body, 2, 0);
    lv_obj_set_flex_flow(s_ui.battery_body, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_ui.battery_body, 2, 0);
    for (int i = 0; i < BATT_BARS; i++) {
        s_ui.battery_bar[i] = plain_obj(s_ui.battery_body);
        lv_obj_set_size(s_ui.battery_bar[i], (BATT_W - 8 - 2 * (BATT_BARS - 1)) / BATT_BARS, lv_pct(100));
        lv_obj_set_style_radius(s_ui.battery_bar[i], 1, 0);
    }
    s_ui.battery_tip = plain_obj(icon);
    lv_obj_set_size(s_ui.battery_tip, 3, 8);
    lv_obj_set_pos(s_ui.battery_tip, BATT_W, (BATT_H - 8) / 2);
    lv_obj_set_style_bg_opa(s_ui.battery_tip, LV_OPA_COVER, 0);
    s_ui.battery_bolt = lv_label_create(icon);          /* over the bars */
    lv_obj_set_style_text_font(s_ui.battery_bolt, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_ui.battery_bolt, lv_color_hex(BOLT_COLOR), 0);
    lv_label_set_text(s_ui.battery_bolt, LV_SYMBOL_CHARGE);
    lv_obj_align(s_ui.battery_bolt, LV_ALIGN_CENTER, -2, 0);
    s_ui.battery_pct = lv_label_create(col);
    lv_obj_set_style_text_font(s_ui.battery_pct, &lv_font_montserrat_16, 0);
    lv_label_set_text(s_ui.battery_pct, "");
    lv_obj_add_flag(col, LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(battery_anim, BATT_ANIM_MS, NULL);
}

static void set_sleep(int level)
{
    if (level == s_sleep) return;
    s_sleep = level;
    int full = BRIGHT_LEVELS[s_bright_level];
    hal_display_set_brightness(level == 0 ? full : level == 1 ? (full / 4 > 5 ? full / 4 : 5) : 0);
    if (level == 2 && !s_ui.wake_cover) {
        /* Over everything: the touch that wakes the screen does nothing else. */
        s_ui.wake_cover = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(s_ui.wake_cover);
        lv_obj_set_size(s_ui.wake_cover, lv_pct(100), lv_pct(100));
        lv_obj_add_flag(s_ui.wake_cover, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_ui.wake_cover, wake_pressed, LV_EVENT_PRESSED, NULL);
    } else if (level < 2 && s_ui.wake_cover) {
        lv_obj_delete_async(s_ui.wake_cover);
        s_ui.wake_cover = NULL;
    }
}

static void wake_pressed(lv_event_t *e)
{
    (void)e;
    set_sleep(0);
}

/* The screen stays on through a lichess game (the clock runs) and for a
 * challenge or a game to resume; lichess TV only dims. */
static void poll_power(void)
{
    if (!s_battery_at || lv_tick_elaps(s_battery_at) >= BATTERY_EVERY_MS) {
        s_battery_at = lv_tick_get() | 1;
        update_battery();
    }
    uint32_t idle = lv_display_get_inactive_time(NULL);
    bool stay_on = lichess_live() || s_ui.challenge || s_ui.resume || s_ui.power || s_ui.update;
    int want = 0;
    if (!stay_on) {
        if (idle >= s_off_after_ms && s_mode != MODE_TV) want = 2;
        else if (idle >= s_dim_after_ms) want = 1;
    }
    if (want > s_sleep || (want == 0 && s_sleep == 1) || (stay_on && s_sleep)) set_sleep(want);
}

void app_ui_set_sleep_ms(uint32_t dim_ms, uint32_t off_ms)
{
    s_dim_after_ms = dim_ms;
    s_off_after_ms = off_ms;
}

int app_ui_sleep_level(void) { return s_sleep; }

static void close_power_box(void)
{
    if (!s_ui.power) return;
    lv_msgbox_close_async(s_ui.power);
    s_ui.power = s_ui.power_yes = s_ui.power_no = NULL;
}

static void power_clicked(lv_event_t *e)
{
    bool yes = (bool)(uintptr_t)lv_event_get_user_data(e);
    close_power_box();
    if (!yes) return;
    if (board_game_unsaved()) save_game_as(NULL);
    if (!hal_power_off()) {                             /* still here: it could not */
        lv_obj_t *mb = new_box("The Tab5 is still on", 640);
        s_ui.power = mb;
        lv_obj_t *l = lv_label_create(lv_msgbox_get_content(mb));
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_text(l, hal_power_external() ? "It cannot switch off while the USB cable is plugged in."
                                                  : "It did not switch off. Use the power button: press it twice.");
        s_ui.power_no = lv_msgbox_add_footer_button(mb, "Close");
        style_dialog_button(s_ui.power_no, 200, power_clicked, (void *)(uintptr_t)false);
        finish_footer(mb, s_ui.power_no);
    }
}

/* ---- updates (from the menu): GitHub releases, src/update ---------------- */

static update_state_t s_update_shown = UPDATE_IDLE;

static void close_update_box(void)
{
    if (!s_ui.update) return;
    lv_msgbox_close_async(s_ui.update);
    s_ui.update = s_ui.update_text = s_ui.update_bar = s_ui.update_yes = s_ui.update_no = NULL;
    update_reset();
}

static void update_clicked(lv_event_t *e)
{
    bool yes = (bool)(uintptr_t)lv_event_get_user_data(e);
    if (!yes) {
        close_update_box();
        return;
    }
    if (lichess_live()) return;                         /* the button is off then: belt and braces */
    if (board_game_unsaved()) save_game_as(NULL);       /* before it restarts */
    update_install();
}

/* The box's buttons for a state: Close alone, Later and Install, or none
 * while it downloads. */
static void update_buttons(bool install, bool close)
{
    lv_obj_t *footer = lv_msgbox_get_footer(s_ui.update);
    if (footer) lv_obj_clean(footer);
    s_ui.update_yes = s_ui.update_no = NULL;
    if (close) {
        s_ui.update_no = lv_msgbox_add_footer_button(s_ui.update, install ? "Later" : "Close");
        style_dialog_button(s_ui.update_no, 180, update_clicked, (void *)(uintptr_t)false);
    }
    if (install) {
        s_ui.update_yes = lv_msgbox_add_footer_button(s_ui.update, "Install");
        style_dialog_button(s_ui.update_yes, 200, update_clicked, (void *)(uintptr_t)true);
        if (lichess_live()) lv_obj_add_state(s_ui.update_yes, LV_STATE_DISABLED);
    }
    finish_footer(s_ui.update, s_ui.update_yes ? s_ui.update_yes : s_ui.update_no);
}

static void poll_update(void)
{
    if (!s_ui.update) return;
    update_status_t st;
    update_status(&st);
    if (st.state == UPDATE_INSTALLING) lv_bar_set_value(s_ui.update_bar, st.percent, LV_ANIM_OFF);
    if (st.state == s_update_shown) return;
    s_update_shown = st.state;
    lv_obj_update_flag(s_ui.update_bar, LV_OBJ_FLAG_HIDDEN, st.state != UPDATE_INSTALLING);
    switch (st.state) {
    case UPDATE_IDLE:
    case UPDATE_CHECKING:
        lv_label_set_text_fmt(s_ui.update_text, "This is version %s.\nAsking GitHub for a newer one...",
                              hal_app_version());
        update_buttons(false, true);
        break;
    case UPDATE_UP_TO_DATE:
        lv_label_set_text_fmt(s_ui.update_text, "This is version %s, the newest.", hal_app_version());
        update_buttons(false, true);
        break;
    case UPDATE_AVAILABLE:
        lv_label_set_text_fmt(s_ui.update_text, "Version %s is out; this is %s.%s%s\n\n%s", st.release.version,
                              hal_app_version(), st.release.notes[0] ? "\n\n" : "", st.release.notes,
                              lichess_live() ? "Finish your lichess game first."
                                             : "Installing takes a minute; then the Tab5 restarts.");
        update_buttons(true, true);
        break;
    case UPDATE_INSTALLING:
        lv_label_set_text_fmt(s_ui.update_text, "Installing version %s...\nKeep the Tab5 on.",
                              st.release.version);
        lv_bar_set_value(s_ui.update_bar, st.percent, LV_ANIM_OFF);
        update_buttons(false, false);
        break;
    case UPDATE_INSTALLED:
        lv_label_set_text_fmt(s_ui.update_text, "Version %s is installed. Restarting...", st.release.version);
        update_buttons(false, false);
        lv_refr_now(NULL);
        hal_ota_restart();                              /* does not return on the Tab5 */
        lv_label_set_text_fmt(s_ui.update_text, "Version %s is installed: it starts with the next restart.",
                              st.release.version);
        update_buttons(false, true);
        break;
    case UPDATE_FAILED:
        lv_label_set_text_fmt(s_ui.update_text, "No update: %s.", st.err);
        update_buttons(false, true);
        break;
    }
}

static void open_update_box(void)
{
    if (s_ui.update) return;
    lv_obj_t *mb = new_box("Updates", 760);
    s_ui.update = mb;
    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(content, 16, 0);
    s_ui.update_text = lv_label_create(content);
    lv_label_set_long_mode(s_ui.update_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_ui.update_text, lv_pct(100));
    s_ui.update_bar = lv_bar_create(content);
    lv_obj_set_size(s_ui.update_bar, lv_pct(100), 16);
    lv_obj_set_style_bg_color(s_ui.update_bar, lv_color_hex(ACCENT), LV_PART_INDICATOR);
    lv_bar_set_range(s_ui.update_bar, 0, 100);
    s_update_shown = (update_state_t)-1;
    update_reset();
    update_check();
    poll_update();
}

/* After a crash, say so once at start-up (in the power box's place: a
 * device matter, and nothing else is open yet). */
static void show_crash_box(void)
{
    char what[160];
    if (s_ui.power || !hal_crash_last(what, sizeof(what))) return;
    lv_obj_t *mb = new_box("The Tab5 restarted", 760);
    s_ui.power = mb;
    lv_obj_t *l = lv_label_create(lv_msgbox_get_content(mb));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_text_fmt(l, "%s\nThe details are saved in crash.log on the Tab5.", what);
    s_ui.power_no = lv_msgbox_add_footer_button(mb, "Close");
    style_dialog_button(s_ui.power_no, 200, power_clicked, (void *)(uintptr_t)false);
    finish_footer(mb, s_ui.power_no);
}

static void open_power_box(void)
{
    if (s_ui.power) return;
    lv_obj_t *mb = new_box("Switch the Tab5 off?", 640);
    s_ui.power = mb;
    lv_obj_t *l = lv_label_create(lv_msgbox_get_content(mb));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    if (hal_power_external())
        lv_label_set_text(l, "It cannot switch off while the USB cable is plugged in: unplug it first.");
    else if (lichess_live())
        lv_label_set_text(l, "Your lichess game goes on without you: your clock keeps running.");
    else
        lv_label_set_text(l, "A game in progress is saved. Press the power button to switch it on again.");
    s_ui.power_no = lv_msgbox_add_footer_button(mb, hal_power_external() ? "Close" : "Cancel");
    style_dialog_button(s_ui.power_no, 200, power_clicked, (void *)(uintptr_t)false);
    if (!hal_power_external()) {
        s_ui.power_yes = lv_msgbox_add_footer_button(mb, "Switch off");
        style_dialog_button(s_ui.power_yes, 220, power_clicked, (void *)(uintptr_t)true);
        lv_obj_set_style_bg_color(s_ui.power_yes, lv_color_hex(ERROR_RED), 0);
    }
    finish_footer(mb, NULL);
}

static void on_move(board_view_t *bv, const char *san, void *user)
{
    (void)bv; (void)san; (void)user;
    if (on_lichess()) lichess_on_move();
    else if (s_mode == MODE_PUZZLE) puzzle_on_move();
    else after_move();
    sound_check();
}

static void undo_clicked(lv_event_t *e)
{
    (void)e;
    if (on_lichess()) {
        if (!lichess_live()) return;
        s_lerr[0] = '\0';
        lichess_session_send(LICHESS_ACTION_TAKEBACK_YES, NULL);   /* the opponent decides */
        lv_obj_add_state(s_ui.undo, LV_STATE_DISABLED);
        return;
    }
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
    update_eval_bar();
}

static void draw_clicked(lv_event_t *e)
{
    (void)e;
    if (s_mode == MODE_PUZZLE) {
        hint_clicked_puzzle();
        return;
    }
    if (analysis_allowed()) {
        hint_clicked();
        return;
    }
    if (!lichess_live()) return;
    s_lerr[0] = '\0';
    lichess_session_send(LICHESS_ACTION_DRAW_YES, NULL);
    lv_obj_add_state(s_ui.draw, LV_STATE_DISABLED);
}

static void offer_answered(lichess_action_t action)
{
    s_lerr[0] = '\0';
    if (lichess_live() && lichess_session_send(action, NULL)) s_offer_answered = true;
    update_panel();
}

static void offer_yes_clicked(lv_event_t *e)
{
    (void)e;
    if (s_offer == OFFER_GONE) offer_answered(LICHESS_ACTION_CLAIM_VICTORY);
    else if (s_offer == OFFER_TAKEBACK) offer_answered(LICHESS_ACTION_TAKEBACK_YES);
    else if (s_offer == OFFER_DRAW) offer_answered(LICHESS_ACTION_DRAW_YES);
}

static void offer_no_clicked(lv_event_t *e)
{
    (void)e;
    if (s_offer == OFFER_TAKEBACK) offer_answered(LICHESS_ACTION_TAKEBACK_NO);
    else if (s_offer == OFFER_DRAW) offer_answered(LICHESS_ACTION_DRAW_NO);
}

/* ---- the "Resign this game?" box ---------------------------------------- */

static lv_obj_t *new_box(const char *title_text, int32_t width);
static void style_dialog_button(lv_obj_t *b, int32_t w, lv_event_cb_t cb, void *user);
static void finish_footer(lv_obj_t *mb, lv_obj_t *primary);

static void confirm_clicked(lv_event_t *e)
{
    bool yes = (bool)(uintptr_t)lv_event_get_user_data(e);
    lv_msgbox_close_async(s_ui.confirm);
    s_ui.confirm = s_ui.confirm_yes = s_ui.confirm_no = NULL;
    if (!yes || !lichess_live()) return;
    s_lerr[0] = '\0';
    bool abort = lichess_game_ply_count(&s_lg) < 2;
    lichess_session_send(abort ? LICHESS_ACTION_ABORT : LICHESS_ACTION_RESIGN, NULL);
    lv_obj_add_state(s_ui.resign, LV_STATE_DISABLED);
}

static void resign_clicked(lv_event_t *e)
{
    (void)e;
    if (s_mode == MODE_PUZZLE) {
        solution_clicked_puzzle();
        return;
    }
    if (s_seeking) {                                    /* Cancel the search or the challenge */
        stop_waiting(true);
        s_lerr[0] = '\0';
        update_panel();
        return;
    }
    if (!lichess_live() || s_ui.confirm) return;
    bool abort = lichess_game_ply_count(&s_lg) < 2;
    lv_obj_t *mb = new_box(abort ? "Abort this game?" : "Resign this game?", 640);
    s_ui.confirm = mb;
    s_ui.confirm_no = lv_msgbox_add_footer_button(mb, "Keep playing");
    s_ui.confirm_yes = lv_msgbox_add_footer_button(mb, abort ? "Abort" : "Resign");
    style_dialog_button(s_ui.confirm_no, 240, confirm_clicked, (void *)(uintptr_t)false);
    style_dialog_button(s_ui.confirm_yes, 200, confirm_clicked, (void *)(uintptr_t)true);
    finish_footer(mb, NULL);
    lv_obj_set_style_bg_color(s_ui.confirm_yes, lv_color_hex(ERROR_RED), 0);
}

/* ---- starting a game ---------------------------------------------------- */

static void start_game(game_mode_t mode, color_pick_t pick, int level, int clock, bool rated)
{
    if (s_mode == MODE_REVIEW) lv_label_set_text(s_ui.saved, "");
    clear_hint();                               /* even where the position is the same */
    if (on_lichess()) leave_lichess();
    else save_game();
    s_file[0] = '\0';
    stop_engine();
    s_mode = mode;
    s_level = level;
    board_view_set_move_before(s_ui.board, -1, -1);
    if (pick == PICK_RANDOM) s_human = (lv_tick_get() & 1) ? CC_BLACK : CC_WHITE;
    else s_human = pick == PICK_BLACK ? CC_BLACK : CC_WHITE;
    cc_reset(s_ui.game);
    static const lichess_color_t colors[] = { LICHESS_COLOR_WHITE, LICHESS_COLOR_RANDOM, LICHESS_COLOR_BLACK };
    if (mode == MODE_LICHESS) {
        begin_lichess_game();
        if (!lichess_session_challenge_ai(level, k_clocks[clock].limit_s, k_clocks[clock].increment_s, colors[pick]))
            snprintf(s_lerr, sizeof(s_lerr), "Could not start the lichess game");
        lichess_session_poll(&s_lg, &s_lseen, &s_lst);
        if (pick == PICK_RANDOM) s_human = CC_WHITE;     /* lichess decides; known from the first state */
    } else if (mode == MODE_ONLINE) {
        begin_lichess_game();
        memset(&s_lst, 0, sizeof(s_lst));
        s_seek_closed_at = 0;
        s_challenge_id[0] = '\0';
        snprintf(s_challenged, sizeof(s_challenged), "%s", s_pick_player);
        snprintf(s_seek_text, sizeof(s_seek_text), "%s %s", k_clocks[clock].label, rated ? "rated" : "casual");
        int limit = k_clocks[clock].limit_s, inc = k_clocks[clock].increment_s;
        if (s_challenged[0]) {
            s_seeking = lichess_challenge_start(s_challenged, limit, inc, rated, colors[pick]);
            if (!s_seeking) snprintf(s_lerr, sizeof(s_lerr), "Could not send the challenge");
        } else {
            s_seeking = lichess_seek_start(limit, inc, rated, colors[pick]);
            if (!s_seeking) snprintf(s_lerr, sizeof(s_lerr), "Could not start the search");
        }
        if (pick == PICK_RANDOM) s_human = CC_WHITE;
    }
    board_view_set_flipped(s_ui.board, mode != MODE_FRIEND && s_human == CC_BLACK);
    board_view_refresh(s_ui.board);
    update_panel();
    update_eval_bar();
    maybe_start_engine();
}

static void start_puzzle(bool daily)
{
    if (on_lichess()) leave_lichess();
    else save_game();
    s_file[0] = '\0';
    stop_engine();
    s_mode = MODE_PUZZLE;
    lv_label_set_text(s_ui.saved, "");          /* the last game's file */
    cc_reset(s_ui.game);
    board_view_set_move_before(s_ui.board, -1, -1);
    memset(&s_pz, 0, sizeof(s_pz));
    s_pz_ready = s_pz_helped = s_pz_showing = false;
    s_pz_step = 0;
    s_pz_next_at = 0;
    pz_say("", false);
    s_pz_loading = lichess_puzzle_fetch(daily);
    if (!s_pz_loading) pz_say("Could not fetch a puzzle.", true);
    board_view_refresh(s_ui.board);
    update_panel();
}

static void start_tv(void)
{
    if (on_lichess()) leave_lichess();
    else save_game();
    s_file[0] = '\0';
    stop_engine();
    s_mode = MODE_TV;
    lv_label_set_text(s_ui.saved, "");
    cc_reset(s_ui.game);
    board_view_set_move_before(s_ui.board, -1, -1);
    memset(&s_tv, 0, sizeof(s_tv));
    s_tv_game[0] = '\0';
    s_tv_seen = 0;
    lichess_tv_start();
    s_tv_at = lv_tick_get();
    board_view_refresh(s_ui.board);
    sync_moves_from(true);
    update_panel();
}

/* Open a saved game for review, at its start. */
static void start_review(const char *name)
{
    char *pgn = malloc(REVIEW_PGN_MAX);
    if (!pgn || !game_store_read(name, pgn, REVIEW_PGN_MAX)) {
        free(pgn);
        lv_label_set_text_fmt(s_ui.saved, "Could not read %s", name);
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(ERROR_RED), 0);
        return;
    }
    if (on_lichess()) leave_lichess();
    else save_game();
    s_file[0] = '\0';
    stop_engine();
    s_mode = MODE_REVIEW;
    clear_hint();
    if (!s_rv_full) s_rv_full = cc_new();
    char err[96] = "";
    if (cc_import_pgn(s_rv_full, pgn, &s_rv_info, err, sizeof(err))) s_rv_err[0] = '\0';      /* err + "." fits */
    else snprintf(s_rv_err, sizeof(s_rv_err), "%s.", err);
    cc_import_pgn(s_ui.game, pgn, NULL, NULL, 0);
    free(pgn);
    while (cc_undo(s_ui.game)) {}                /* to the start */
    s_rv_ply = 0;
    snprintf(s_rv_name, sizeof(s_rv_name), "%s", name);
    /* The board from the side of the player on the Tab5. */
    const lichess_account_t *acc = lichess_account();
    bool black = strcmp(s_rv_info.black, "Player") == 0 || (acc && strcasecmp(s_rv_info.black, acc->username) == 0);
    board_view_set_flipped(s_ui.board, black);
    board_view_set_move_before(s_ui.board, -1, -1);
    lv_label_set_text_fmt(s_ui.saved, "%s%s%s", name, s_rv_info.date[0] && s_rv_info.date[0] != '?' ? ", " : "",
                          s_rv_info.date[0] && s_rv_info.date[0] != '?' ? s_rv_info.date : "");
    lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(PANEL_MUTED), 0);
    board_view_refresh(s_ui.board);
    sync_moves_from(true);
    update_panel();
    update_eval_bar();
}

/* ---- new-game dialog ---------------------------------------------------- */

static void style_choice(lv_obj_t *b, bool on)
{
    lv_obj_set_style_bg_color(b, lv_color_hex(on ? ACCENT : BUTTON_BG), 0);
}

static bool clock_allowed(game_mode_t mode, int i)
{
    int limit = k_clocks[i].limit_s, inc = k_clocks[i].increment_s;
    if (mode == MODE_ONLINE)       /* a challenge may be blitz; a seek rapid or slower */
        return s_pick_player[0] ? lichess_challenge_clock_ok(limit, inc) : lichess_seek_clock_ok(limit, inc);
    return mode == MODE_LICHESS;
}

static void sync_dialog(void)
{
    bool online = s_pick_mode == MODE_ONLINE;
    /* Online: lichess seeks rapid or slower only. */
    lv_label_set_text_fmt(lv_obj_get_child(s_ui.player, 0), LV_SYMBOL_EDIT " %s",
                          s_pick_player[0] ? s_pick_player : "Anyone");
    set_enabled(s_ui.player, online);
    if (online && !clock_allowed(MODE_ONLINE, s_pick_clock))
        for (int i = 0; i < CLOCK_PICKS; i++)
            if (clock_allowed(MODE_ONLINE, i)) { s_pick_clock = i; break; }
    for (int i = 0; i < OPPONENTS; i++) style_choice(s_ui.opponent[i], (int)s_pick_mode == i);
    set_enabled(s_ui.opponent[MODE_LICHESS], lichess_account() != NULL);
    set_enabled(s_ui.opponent[MODE_ONLINE], lichess_account() != NULL);
    for (int i = 0; i < 3; i++) {
        style_choice(s_ui.color[i], (int)s_pick_color == i);
        set_enabled(s_ui.color[i], s_pick_mode != MODE_FRIEND);
    }
    for (int i = 0; i < ENGINE_LEVEL_MAX; i++) {
        style_choice(s_ui.level[i], s_pick_level == i + 1);
        set_enabled(s_ui.level[i], s_pick_mode == MODE_COMPUTER || s_pick_mode == MODE_LICHESS);
    }
    for (int i = 0; i < CLOCK_PICKS; i++) {
        style_choice(s_ui.clock[i], s_pick_clock == i);
        set_enabled(s_ui.clock[i], clock_allowed(s_pick_mode, i));
    }
    for (int i = 0; i < 2; i++) {
        style_choice(s_ui.rated[i], s_pick_rated == (i == 1));
        set_enabled(s_ui.rated[i], online);
    }
}

static void choice_clicked(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target(e);
    for (int i = 0; i < OPPONENTS; i++) if (b == s_ui.opponent[i]) s_pick_mode = (game_mode_t)i;
    for (int i = 0; i < 2; i++) if (b == s_ui.rated[i]) s_pick_rated = i == 1;
    for (int i = 0; i < 3; i++) if (b == s_ui.color[i]) s_pick_color = (color_pick_t)i;
    for (int i = 0; i < ENGINE_LEVEL_MAX; i++) if (b == s_ui.level[i]) s_pick_level = i + 1;
    for (int i = 0; i < CLOCK_PICKS; i++) if (b == s_ui.clock[i]) s_pick_clock = i;
    sync_dialog();
}

static void close_dialog(void)
{
    lv_msgbox_close_async(s_ui.dialog);
    s_ui.dialog = s_ui.start = s_ui.cancel = NULL;
    memset(s_ui.opponent, 0, sizeof(s_ui.opponent));
    memset(s_ui.color, 0, sizeof(s_ui.color));
    memset(s_ui.level, 0, sizeof(s_ui.level));
    memset(s_ui.clock, 0, sizeof(s_ui.clock));
    memset(s_ui.rated, 0, sizeof(s_ui.rated));
    s_ui.player = NULL;
}

static void dialog_clicked(lv_event_t *e)
{
    bool start = (bool)(uintptr_t)lv_event_get_user_data(e);
    close_dialog();
    if (start) start_game(s_pick_mode, s_pick_color, s_pick_level, s_pick_clock, s_pick_rated);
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

/* A modal message box in the panel's style (blocks the board). */
static lv_obj_t *new_box(const char *title_text, int32_t width)
{
    lv_obj_t *mb = lv_msgbox_create(NULL);
    lv_obj_set_style_text_font(mb, FONT, 0);
    lv_obj_set_width(mb, width);
    lv_obj_set_style_bg_color(mb, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_style_text_color(mb, lv_color_hex(PANEL_TEXT), 0);
    lv_obj_set_style_border_width(mb, 0, 0);
    lv_obj_set_style_radius(mb, 12, 0);
    lv_obj_t *title = lv_msgbox_add_title(mb, title_text);
    lv_obj_set_style_text_color(title, lv_color_hex(PANEL_TEXT), 0);
    lv_obj_t *header = lv_msgbox_get_header(mb);
    lv_obj_set_style_bg_color(header, lv_color_hex(BUTTON_BG), 0);
    lv_obj_set_style_pad_hor(header, 16, 0);
    return mb;
}

/* After the footer buttons are added (lv_msgbox_get_footer is NULL before). */
static void finish_footer(lv_obj_t *mb, lv_obj_t *primary)
{
    lv_obj_t *footer = lv_msgbox_get_footer(mb);
    lv_obj_set_height(footer, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(footer, 12, 0);
    lv_obj_set_style_bg_color(footer, lv_color_hex(PANEL_BG), 0);
    if (primary) lv_obj_set_style_bg_color(primary, lv_color_hex(ACCENT), 0);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
}

/* ---- a challenge to us ---------------------------------------------------- */

/* Why the Tab5 cannot play it (NULL if it can), and lichess's decline key. */
static const char *challenge_unplayable(const lichess_event_t *c, const char **reason)
{
    *reason = NULL;
    if (c->variant[0] && strcmp(c->variant, "standard") != 0) {
        *reason = "standard";
        return "The Tab5 plays standard chess only.";
    }
    if (c->limit_s < 0) {
        *reason = "timeControl";
        return "The Tab5 plays games with a clock only.";
    }
    if (!lichess_challenge_clock_ok(c->limit_s, c->increment_s)) {
        *reason = "tooFast";
        return "Too fast: lichess lets the Tab5 play blitz or slower.";
    }
    return NULL;
}

static void close_challenge_box(void)
{
    if (!s_ui.challenge) return;
    lv_msgbox_close_async(s_ui.challenge);
    s_ui.challenge = s_ui.challenge_text = s_ui.challenge_accept = s_ui.challenge_decline = NULL;
    s_ui.challenge_later = NULL;
}

typedef enum { ANSWER_LATER, ANSWER_DECLINE, ANSWER_ACCEPT } answer_t;

static void challenge_answered(lv_event_t *e)
{
    answer_t a = (answer_t)(uintptr_t)lv_event_get_user_data(e);
    if (!s_incoming_n) return;
    lichess_event_t c = s_incoming[0];
    close_challenge_box();
    remove_incoming(c.id);                      /* "Later": it stays on lichess */
    if (a == ANSWER_LATER) dismiss(c.id);
    if (a == ANSWER_DECLINE) {
        const char *reason;
        challenge_unplayable(&c, &reason);
        lichess_challenge_answer(c.id, false, reason);
    } else if (a == ANSWER_ACCEPT) {
        /* Leave what was on the board; the game comes on the event stream. */
        if (on_lichess()) leave_lichess();
        else save_game();
        s_file[0] = '\0';
        stop_engine();
        s_mode = MODE_ONLINE;
        s_human = c.color == 'b' ? CC_BLACK : CC_WHITE;
        cc_reset(s_ui.game);
        board_view_set_move_before(s_ui.board, -1, -1);
        begin_lichess_game();
        memset(&s_lst, 0, sizeof(s_lst));
        s_challenged[0] = '\0';
        snprintf(s_accepted_id, sizeof(s_accepted_id), "%s", c.id);
        snprintf(s_accepted_name, sizeof(s_accepted_name), "%s", c.opponent);
        s_accepted_at = lv_tick_get();
        if (!lichess_challenge_answer(c.id, true, NULL)) {
            s_accepted_id[0] = '\0';
            snprintf(s_lerr, sizeof(s_lerr), "Could not accept the challenge");
        }
        board_view_set_flipped(s_ui.board, s_human == CC_BLACK);
        board_view_refresh(s_ui.board);
        update_panel();
    }
}

/* Show the oldest challenge to us, when nothing else is on screen. */
static void maybe_show_challenge(void)
{
    if (!s_incoming_n || s_ui.challenge || s_ui.resume || s_ui.dialog || s_ui.account || s_ui.confirm ||
        s_ui.name_box || s_ui.menu || s_ui.wifi || s_ui.games || s_ui.power || s_ui.update) return;
    if (lichess_live() || s_accepted_id[0]) return;     /* after this game */
    const lichess_event_t *c = &s_incoming[0];
    lv_obj_t *mb = new_box("Challenge", 760);
    s_ui.challenge = mb;
    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_all(content, 16, 0);

    char who[64], rating[16] = "", clock[24], text[320];
    snprintf(who, sizeof(who), "%s%s%s", c->opponent_title, c->opponent_title[0] ? " " : "",
             c->opponent[0] ? c->opponent : c->opponent_id);
    if (c->opponent_rating > 0) snprintf(rating, sizeof(rating), " (%d)", c->opponent_rating);
    if (c->limit_s >= 0) {
        if (c->limit_s % 60 == 0) snprintf(clock, sizeof(clock), "%d+%d", c->limit_s / 60, c->increment_s);
        else snprintf(clock, sizeof(clock), "%d s+%d", c->limit_s, c->increment_s);
    } else snprintf(clock, sizeof(clock), "%s", c->days ? "Correspondence" : "Unlimited");
    const char *colour = c->color == 'w' ? "you play white" : c->color == 'b' ? "you play black" : "random colours";
    const char *reason;
    const char *unplayable = challenge_unplayable(c, &reason);
    const char *note = unplayable ? unplayable
                     : s_seeking ? "The search for an opponent will stop."
                     : (board_game_unsaved())
                       ? "The current game will be saved." : "";
    snprintf(text, sizeof(text), "%s%s challenges you.\n%s %s %s, %s.%s%s", who, rating, clock,
             c->rated ? "rated" : "casual", c->speed, colour, note[0] ? "\n\n" : "", note);
    s_ui.challenge_text = lv_label_create(content);
    lv_label_set_text(s_ui.challenge_text, text);
    lv_obj_set_width(s_ui.challenge_text, lv_pct(100));

    s_ui.challenge_later = lv_msgbox_add_footer_button(mb, "Later");
    s_ui.challenge_decline = lv_msgbox_add_footer_button(mb, "Decline");
    s_ui.challenge_accept = lv_msgbox_add_footer_button(mb, "Accept");
    style_dialog_button(s_ui.challenge_later, 180, challenge_answered, (void *)(uintptr_t)ANSWER_LATER);
    style_dialog_button(s_ui.challenge_decline, 180, challenge_answered, (void *)(uintptr_t)ANSWER_DECLINE);
    style_dialog_button(s_ui.challenge_accept, 180, challenge_answered, (void *)(uintptr_t)ANSWER_ACCEPT);
    finish_footer(mb, s_ui.challenge_accept);
    set_enabled(s_ui.challenge_accept, unplayable == NULL);
}

/* ---- a lichess game in progress ------------------------------------------ */

static void close_resume_box(void)
{
    if (!s_ui.resume) return;
    lv_msgbox_close_async(s_ui.resume);
    s_ui.resume = s_ui.resume_text = s_ui.resume_yes = s_ui.resume_no = NULL;
}

static void resume_answered(lv_event_t *e)
{
    bool yes = (bool)(uintptr_t)lv_event_get_user_data(e);
    if (!s_resumable_n) return;
    lichess_event_t g = s_resumable[0];
    close_resume_box();
    remove_resumable(g.id);
    if (!yes) {
        dismiss(g.id);                          /* "Later": it goes on on lichess */
        return;
    }
    if (on_lichess()) leave_lichess();
    else save_game();
    s_file[0] = '\0';
    stop_engine();
    s_mode = g.opponent_ai ? MODE_LICHESS : MODE_ONLINE;
    if (g.opponent_ai) s_level = g.opponent_ai;
    s_human = g.color == 'b' ? CC_BLACK : CC_WHITE;    /* the first state confirms it */
    s_challenged[0] = '\0';
    cc_reset(s_ui.game);
    board_view_set_move_before(s_ui.board, -1, -1);
    memset(&s_lst, 0, sizeof(s_lst));
    board_view_set_flipped(s_ui.board, s_human == CC_BLACK);
    follow_game(g.id);
}

/* Offer the oldest game in progress, when nothing else is on screen. */
static void maybe_show_resume(void)
{
    if (!s_resumable_n || s_ui.resume || s_ui.challenge || s_ui.dialog || s_ui.account || s_ui.confirm ||
        s_ui.name_box || s_ui.menu || s_ui.wifi || s_ui.games || s_ui.power || s_ui.update) return;
    if (lichess_busy()) return;
    while (s_resumable_n && (strcmp(s_resumable[0].id, s_lst.game_id) == 0 || strcmp(s_resumable[0].id, s_lg.id) == 0))
        remove_resumable(s_resumable[0].id);           /* the game on the board */
    if (!s_resumable_n) return;
    const lichess_event_t *g = &s_resumable[0];
    lv_obj_t *mb = new_box("Game in progress", 760);
    s_ui.resume = mb;
    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_all(content, 16, 0);

    char who[64], text[320];
    if (g->opponent_ai) snprintf(who, sizeof(who), "lichess AI level %d", g->opponent_ai);
    else snprintf(who, sizeof(who), "%s", g->opponent[0] ? g->opponent : g->opponent_id);
    char clock[48] = "";
    if (g->seconds_left >= 0)
        snprintf(clock, sizeof(clock), " You have %d:%02d left.", g->seconds_left / 60, g->seconds_left % 60);
    bool saved = board_game_unsaved();
    snprintf(text, sizeof(text), "Your game against %s is still going on lichess%s%s%s",
             who, g->my_turn ? ", and it is your move." : ".", clock,
             saved ? "\n\nThe current game will be saved." : "");
    s_ui.resume_text = lv_label_create(content);
    lv_label_set_text(s_ui.resume_text, text);
    lv_label_set_long_mode(s_ui.resume_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_ui.resume_text, lv_pct(100));

    s_ui.resume_no = lv_msgbox_add_footer_button(mb, "Later");
    s_ui.resume_yes = lv_msgbox_add_footer_button(mb, "Resume");
    style_dialog_button(s_ui.resume_no, 180, resume_answered, (void *)(uintptr_t)false);
    style_dialog_button(s_ui.resume_yes, 200, resume_answered, (void *)(uintptr_t)true);
    finish_footer(mb, s_ui.resume_yes);
}

/* ---- the player's name (online: challenge them) ------------------------- */

static void close_name_box(void)
{
    lv_obj_delete_async(s_ui.name_box);
    s_ui.name_box = s_ui.name_ta = s_ui.name_ok = s_ui.name_anyone = s_ui.name_hint = NULL;
}

static void name_apply(const char *name)
{
    if (name[0] && !lichess_username_ok(name)) {
        lv_label_set_text(s_ui.name_hint, "A lichess name: 2 to 30 letters, digits, _ or -");
        lv_obj_set_style_text_color(s_ui.name_hint, lv_color_hex(ERROR_RED), 0);
        return;
    }
    snprintf(s_pick_player, sizeof(s_pick_player), "%s", name);
    if (name[0]) hal_storage_set_str("friend", name);   /* offered again next time */
    close_name_box();
    if (s_ui.dialog) sync_dialog();
}

static void name_ok_clicked(lv_event_t *e)
{
    (void)e;
    name_apply(lv_textarea_get_text(s_ui.name_ta));
}

static void name_anyone_clicked(lv_event_t *e)
{
    (void)e;
    name_apply("");
}

static void name_keyboard_event(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY) name_apply(lv_textarea_get_text(s_ui.name_ta));
    else if (lv_event_get_code(e) == LV_EVENT_CANCEL) close_name_box();
}

/* A full-screen text entry above everything: a title, the field with OK, a
 * hint line, and the on-screen keyboard (its OK key is `kb_cb`'s READY). */
typedef struct { lv_obj_t *box, *ta, *ok, *hint; } entry_t;

static entry_t entry_screen(const char *title_text, const char *hint, lv_event_cb_t ok_cb, lv_event_cb_t kb_cb)
{
    entry_t en;
    lv_obj_t *box = lv_obj_create(lv_layer_top());     /* above the dialogs */
    en.box = box;
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 1280, 720);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x161512), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_text_font(box, FONT, 0);
    lv_obj_set_style_text_color(box, lv_color_hex(PANEL_TEXT), 0);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);       /* nothing under it takes taps */
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(box);
    lv_label_set_text(title, title_text);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, 1200);
    lv_obj_set_pos(title, 40, 28);
    en.ta = lv_textarea_create(box);
    lv_textarea_set_one_line(en.ta, true);
    lv_obj_set_style_bg_color(en.ta, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_style_border_color(en.ta, lv_color_hex(ACCENT), 0);
    lv_obj_set_style_text_color(en.ta, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_color(en.ta, lv_color_hex(0xFFFFFF), LV_PART_CURSOR);
    lv_obj_set_style_text_color(en.ta, lv_color_hex(PANEL_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_size(en.ta, 600, 64);
    lv_obj_set_pos(en.ta, 40, 80);
    lv_obj_add_state(en.ta, LV_STATE_FOCUSED);         /* shows the cursor */
    en.ok = dialog_button(box, "OK", 200, ok_cb, NULL);
    lv_obj_set_style_bg_color(en.ok, lv_color_hex(ACCENT), 0);
    lv_obj_set_pos(en.ok, 1040, 80);
    en.hint = lv_label_create(box);
    lv_label_set_text(en.hint, hint);
    lv_obj_set_style_text_color(en.hint, lv_color_hex(PANEL_MUTED), 0);
    lv_obj_set_pos(en.hint, 40, 164);

    lv_obj_t *kb = lv_keyboard_create(box);
    lv_obj_set_size(kb, 1280, 470);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(kb, FONT, LV_PART_ITEMS);
    lv_keyboard_set_textarea(kb, en.ta);
    lv_obj_add_event_cb(kb, kb_cb, LV_EVENT_ALL, NULL);
    return en;
}

static void player_clicked(lv_event_t *e)
{
    (void)e;
    if (s_ui.name_box) return;
    entry_t en = entry_screen("Challenge a lichess player",
                              "They get the challenge on lichess. \"Anyone\" searches for an opponent.",
                              name_ok_clicked, name_keyboard_event);
    s_ui.name_box = en.box;
    s_ui.name_ta = en.ta;
    s_ui.name_ok = en.ok;
    s_ui.name_hint = en.hint;
    lv_textarea_set_max_length(s_ui.name_ta, LICHESS_USERNAME_MAX - 2);
    lv_textarea_set_accepted_chars(s_ui.name_ta,
                                   "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
    lv_textarea_set_placeholder_text(s_ui.name_ta, "lichess name");
    lv_textarea_set_text(s_ui.name_ta, s_pick_player);
    s_ui.name_anyone = dialog_button(en.box, "Anyone", 200, name_anyone_clicked, NULL);
    lv_obj_set_pos(s_ui.name_anyone, 820, 80);
}

static void new_game_clicked(lv_event_t *e)
{
    (void)e;
    if ((s_pick_mode == MODE_LICHESS || s_pick_mode == MODE_ONLINE) && !lichess_account()) s_pick_mode = MODE_COMPUTER;
    if (!s_pick_player_loaded) {                /* the last player challenged */
        s_pick_player_loaded = true;
        if (!hal_storage_get_str("friend", s_pick_player, sizeof(s_pick_player)) ||
            !lichess_username_ok(s_pick_player))
            s_pick_player[0] = '\0';
    }
    lv_obj_t *mb = new_box("New game", 960);
    s_ui.dialog = mb;

    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_hor(content, 16, 0);
    lv_obj_set_style_pad_ver(content, 16, 0);
    lv_obj_set_style_pad_row(content, 14, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);

    static const char *const opp[] = { "Friend", "Computer", "lichess AI", "Online" };
    static const char *const col[] = { "White", "Random", "Black" };
    lv_obj_t *row = dialog_row(content, "Opponent");
    for (int i = 0; i < OPPONENTS; i++) s_ui.opponent[i] = dialog_button(row, opp[i], 176, choice_clicked, NULL);
    row = dialog_row(content, "You play");
    for (int i = 0; i < 3; i++) s_ui.color[i] = dialog_button(row, col[i], 160, choice_clicked, NULL);
    row = dialog_row(content, "Level");
    for (int i = 0; i < ENGINE_LEVEL_MAX; i++) {
        char t[4];
        snprintf(t, sizeof(t), "%d", i + 1);
        s_ui.level[i] = dialog_button(row, t, 72, choice_clicked, NULL);
    }
    row = dialog_row(content, "Clock");
    for (int i = 0; i < CLOCK_PICKS; i++) s_ui.clock[i] = dialog_button(row, k_clocks[i].label, 140, choice_clicked, NULL);
    row = dialog_row(content, "Online");
    s_ui.rated[0] = dialog_button(row, "Casual", 160, choice_clicked, NULL);
    s_ui.rated[1] = dialog_button(row, "Rated", 160, choice_clicked, NULL);
    lv_obj_t *vs = lv_label_create(row);
    lv_label_set_text(vs, "  vs");
    s_ui.player = dialog_button(row, "", 330, player_clicked, NULL);   /* anyone, or a player by name */
    lv_label_set_long_mode(lv_obj_get_child(s_ui.player, 0), LV_LABEL_LONG_DOT);
    lv_obj_set_width(lv_obj_get_child(s_ui.player, 0), 300);

    const char *note = NULL;
    if (lichess_live()) note = lichess_game_ply_count(&s_lg) < 2 ? "Your lichess game will be aborted."
                                                                 : "Your lichess game will be resigned and saved.";
    else if (board_game_unsaved())
        note = "The current game will be saved.";
    else if (!lichess_account()) note = "lichess AI and Online need a lichess token: menu, lichess account.";
    else if (s_seeking) note = "The search for an opponent will stop.";
    if (note) {
        lv_obj_t *l = lv_label_create(content);
        lv_label_set_text(l, note);
        lv_obj_set_style_text_color(l, lv_color_hex(PANEL_MUTED), 0);
    }

    s_ui.cancel = lv_msgbox_add_footer_button(mb, "Cancel");    /* creates the footer */
    s_ui.start = lv_msgbox_add_footer_button(mb, "Start");
    style_dialog_button(s_ui.cancel, 200, dialog_clicked, (void *)(uintptr_t)false);
    style_dialog_button(s_ui.start, 200, dialog_clicked, (void *)(uintptr_t)true);
    finish_footer(mb, s_ui.start);
    sync_dialog();
}

/* ---- the menu (the button at the top right) ---------------------------- */

static void account_clicked(lv_event_t *e);
static void open_wifi_box(void);
static void open_games_box(void);

static void close_menu(void)
{
    if (!s_ui.menu) return;
    lv_msgbox_close_async(s_ui.menu);
    s_ui.menu = s_ui.menu_new = s_ui.menu_games = s_ui.menu_daily = s_ui.menu_puzzle = s_ui.menu_tv = NULL;
    s_ui.menu_wifi = s_ui.menu_account = s_ui.menu_eval = s_ui.menu_close = NULL;
    s_ui.menu_sound = s_ui.menu_bright = s_ui.menu_board = s_ui.menu_power = NULL;
}

static const char *sound_text(void)
{
    static char t[24];
    snprintf(t, sizeof(t), "Sound: %s", SOUND_NAMES[s_sound_level]);
    return t;
}

static const char *bright_text(void)
{
    static char t[24];
    snprintf(t, sizeof(t), "Brightness: %d%%", BRIGHT_LEVELS[s_bright_level]);
    return t;
}

static const char *board_text(void)
{
    static char t[24];
    snprintf(t, sizeof(t), "Board: %s", board_view_theme_name(s_board_theme));
    return t;
}

typedef enum { MENU_CLOSE, MENU_NEW, MENU_DAILY, MENU_PUZZLE, MENU_TV, MENU_WIFI, MENU_ACCOUNT, MENU_EVAL, MENU_GAMES,
               MENU_SOUND, MENU_BRIGHT, MENU_BOARD, MENU_UPDATE, MENU_POWER } menu_item_t;

static void menu_clicked(lv_event_t *e)
{
    menu_item_t item = (menu_item_t)(uintptr_t)lv_event_get_user_data(e);
    /* Sound, brightness and the board step through their choices with the menu open. */
    if (item == MENU_SOUND) {
        set_sound_level((s_sound_level + 1) % 3);
        set_button_text(s_ui.menu_sound, sound_text());
        hal_audio_play(HAL_SND_MOVE);                   /* how it sounds now */
        return;
    }
    if (item == MENU_BOARD) {
        set_board_theme((s_board_theme + 1) % board_view_theme_count());
        set_button_text(s_ui.menu_board, board_text());
        return;
    }
    if (item == MENU_BRIGHT) {
        set_bright_level((s_bright_level + 1) % 4);
        set_button_text(s_ui.menu_bright, bright_text());
        return;
    }
    close_menu();
    switch (item) {
    case MENU_NEW:     new_game_clicked(NULL); break;
    case MENU_DAILY:   start_puzzle(true); break;
    case MENU_PUZZLE:  start_puzzle(false); break;
    case MENU_TV:      start_tv(); break;
    case MENU_WIFI:    open_wifi_box(); break;
    case MENU_ACCOUNT: account_clicked(NULL); break;
    case MENU_EVAL:    set_evalbar(!s_evalbar_on); break;
    case MENU_GAMES:   open_games_box(); break;
    case MENU_UPDATE:  open_update_box(); break;
    case MENU_POWER:   open_power_box(); break;
    default: break;
    }
}

static lv_obj_t *menu_section(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(PANEL_MUTED), 0);
    return l;
}

static lv_obj_t *menu_row(lv_obj_t *parent)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

#define MENU_BUTTON_W 373          /* three columns fill the 1200 px box */

static lv_obj_t *menu_column(lv_obj_t *parent)
{
    lv_obj_t *col = lv_obj_create(parent);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, MENU_BUTTON_W, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    return col;
}

static void menu_button_clicked(lv_event_t *e)
{
    (void)e;
    if (s_ui.menu || s_ui.dialog || s_ui.account || s_ui.confirm || s_ui.challenge || s_ui.resume || s_ui.wifi ||
        s_ui.games || s_ui.power || s_ui.update)
        return;
    lv_obj_t *mb = new_box("Menu", 1200);
    s_ui.menu = mb;
    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_all(content, 16, 0);
    lv_obj_set_style_pad_row(content, 10, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    /* Three columns: games, puzzles and TV; the settings; the Tab5 itself. */
    lv_obj_t *cols = menu_row(content);
    lv_obj_set_style_pad_column(cols, 24, 0);
    lv_obj_t *play = menu_column(cols), *settings = menu_column(cols), *device = menu_column(cols);
    menu_section(play, "Play");
    s_ui.menu_new = dialog_button(play, LV_SYMBOL_PLUS "  New game", MENU_BUTTON_W, menu_clicked,
                                  (void *)(uintptr_t)MENU_NEW);
    s_ui.menu_games = dialog_button(play, "Saved games", MENU_BUTTON_W, menu_clicked, (void *)(uintptr_t)MENU_GAMES);
    s_ui.menu_daily = dialog_button(play, "Puzzle of the day", MENU_BUTTON_W, menu_clicked,
                                    (void *)(uintptr_t)MENU_DAILY);
    s_ui.menu_puzzle = dialog_button(play, "Random puzzle", MENU_BUTTON_W, menu_clicked,
                                     (void *)(uintptr_t)MENU_PUZZLE);
    s_ui.menu_tv = dialog_button(play, LV_SYMBOL_VIDEO "  lichess TV", MENU_BUTTON_W, menu_clicked,
                                 (void *)(uintptr_t)MENU_TV);
    if (lichess_live()) {
        lv_obj_t *note = menu_section(play, "A puzzle or lichess TV resigns your lichess game.");
        lv_obj_set_width(note, MENU_BUTTON_W);
        lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    }
    menu_section(settings, "Settings");
    s_ui.menu_eval = dialog_button(settings, s_evalbar_on ? "Eval bar: on" : "Eval bar: off", MENU_BUTTON_W,
                                   menu_clicked, (void *)(uintptr_t)MENU_EVAL);
    s_ui.menu_sound = dialog_button(settings, sound_text(), MENU_BUTTON_W, menu_clicked,
                                    (void *)(uintptr_t)MENU_SOUND);
    s_ui.menu_bright = dialog_button(settings, bright_text(), MENU_BUTTON_W, menu_clicked,
                                     (void *)(uintptr_t)MENU_BRIGHT);
    s_ui.menu_board = dialog_button(settings, board_text(), MENU_BUTTON_W, menu_clicked,
                                    (void *)(uintptr_t)MENU_BOARD);
    menu_section(device, "Device");
    s_ui.menu_wifi = dialog_button(device, "Wi-Fi", MENU_BUTTON_W, menu_clicked, (void *)(uintptr_t)MENU_WIFI);
    s_ui.menu_account = dialog_button(device, "lichess account", MENU_BUTTON_W, menu_clicked,
                                      (void *)(uintptr_t)MENU_ACCOUNT);
    s_ui.menu_update = dialog_button(device, LV_SYMBOL_DOWNLOAD "  Updates", MENU_BUTTON_W, menu_clicked,
                                     (void *)(uintptr_t)MENU_UPDATE);
    s_ui.menu_power = dialog_button(device, LV_SYMBOL_POWER "  Power off", MENU_BUTTON_W, menu_clicked,
                                    (void *)(uintptr_t)MENU_POWER);
    s_ui.menu_close = lv_msgbox_add_footer_button(mb, "Close");
    style_dialog_button(s_ui.menu_close, 200, menu_clicked, (void *)(uintptr_t)MENU_CLOSE);
    finish_footer(mb, NULL);
}

/* ---- saved games (from the menu) ---------------------------------------- */

static char s_games[APP_UI_GAMES_MAX][GAME_STORE_NAME_MAX];

static void close_games_box(void)
{
    if (!s_ui.games) return;
    lv_msgbox_close_async(s_ui.games);
    s_ui.games = s_ui.games_list = s_ui.games_close = NULL;
    memset(s_ui.games_item, 0, sizeof(s_ui.games_item));
}

static void game_item_clicked(lv_event_t *e)
{
    int i = (int)(uintptr_t)lv_event_get_user_data(e);
    char name[GAME_STORE_NAME_MAX];
    snprintf(name, sizeof(name), "%s", s_games[i]);
    close_games_box();
    start_review(name);
}

static void games_close_clicked(lv_event_t *e)
{
    (void)e;
    close_games_box();
}

static void open_games_box(void)
{
    if (s_ui.games) return;
    lv_obj_t *mb = new_box("Saved games", 760);
    s_ui.games = mb;
    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_all(content, 16, 0);
    s_ui.games_list = lv_obj_create(content);
    lv_obj_remove_style_all(s_ui.games_list);
    lv_obj_set_size(s_ui.games_list, lv_pct(100), 400);
    lv_obj_set_flex_flow(s_ui.games_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_ui.games_list, 8, 0);
    lv_obj_set_scroll_dir(s_ui.games_list, LV_DIR_VER);

    int n = game_store_list(s_games, APP_UI_GAMES_MAX);
    char *pgn = n ? malloc(REVIEW_PGN_MAX) : NULL;
    cc_game_t *scratch = n ? cc_new() : NULL;
    for (int i = 0; i < n && pgn && scratch; i++) {
        cc_pgn_info_t info;
        memset(&info, 0, sizeof(info));
        bool read = game_store_read(s_games[i], pgn, REVIEW_PGN_MAX);
        if (read) cc_import_pgn(scratch, pgn, &info, NULL, 0);
        lv_obj_t *b = lv_button_create(s_ui.games_list);
        style_dialog_button(b, lv_pct(100), game_item_clicked, (void *)(uintptr_t)i);
        lv_obj_set_height(b, 84);
        lv_obj_t *who = lv_label_create(b);
        if (read) lv_label_set_text_fmt(who, "%s vs %s", info.white[0] ? info.white : "?", info.black[0] ? info.black : "?");
        else lv_label_set_text(who, "(cannot be read)");
        lv_label_set_long_mode(who, LV_LABEL_LONG_DOT);
        lv_obj_set_width(who, 560);
        lv_obj_align(who, LV_ALIGN_TOP_LEFT, 8, 4);
        lv_obj_t *res = lv_label_create(b);
        lv_label_set_text(res, read && info.result[0] && strcmp(info.result, "*") != 0 ? info.result : "");
        lv_obj_align(res, LV_ALIGN_TOP_RIGHT, -8, 4);
        lv_obj_t *what = lv_label_create(b);
        int moves = read ? (cc_ply_count(scratch) + 1) / 2 : 0;
        bool dated = info.date[0] && info.date[0] != '?';
        lv_label_set_text_fmt(what, "%s, %d move%s%s%s", s_games[i], moves, moves == 1 ? "" : "s",
                              dated ? ", " : "", dated ? info.date : "");
        lv_obj_set_style_text_color(what, lv_color_hex(PANEL_MUTED), 0);
        lv_obj_align(what, LV_ALIGN_BOTTOM_LEFT, 8, -4);
        s_ui.games_item[i] = b;
    }
    free(pgn);
    if (scratch) cc_free(scratch);
    if (n == 0) {
        lv_obj_t *l = lv_label_create(s_ui.games_list);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_text(l, "No saved games yet. Games against a friend, the computer or on lichess are saved "
                             "as they are played.");
    }
    s_ui.games_close = lv_msgbox_add_footer_button(mb, "Close");
    style_dialog_button(s_ui.games_close, 200, games_close_clicked, NULL);
    finish_footer(mb, NULL);
}

/* ---- Wi-Fi (from the menu) ---------------------------------------------- */

static char s_join_ssid[33];                /* the network whose password is being typed */
static wifi_setup_state_t s_wifi_seen = WIFI_SETUP_IDLE;

static void close_wifi_box(void)
{
    if (!s_ui.wifi) return;
    lv_msgbox_close_async(s_ui.wifi);
    s_ui.wifi = s_ui.wifi_state = s_ui.wifi_list = s_ui.wifi_scan = s_ui.wifi_close = NULL;
    memset(s_ui.wifi_ap, 0, sizeof(s_ui.wifi_ap));
}

static void close_pass_box(void)
{
    if (!s_ui.pass_box) return;
    lv_obj_delete_async(s_ui.pass_box);
    s_ui.pass_box = s_ui.pass_ta = s_ui.pass_ok = s_ui.pass_show = s_ui.pass_hint = NULL;
}

static void join(const char *pass)
{
    wifi_setup_join(s_join_ssid, pass);
    s_wifi_seen = WIFI_SETUP_IDLE;              /* show the new state */
}

static void pass_ok_clicked(lv_event_t *e)
{
    (void)e;
    const char *pass = lv_textarea_get_text(s_ui.pass_ta);
    if (strlen(pass) < 8) {                     /* WPA needs 8 or more */
        lv_label_set_text(s_ui.pass_hint, "A Wi-Fi password has 8 to 64 characters.");
        lv_obj_set_style_text_color(s_ui.pass_hint, lv_color_hex(ERROR_RED), 0);
        return;
    }
    join(pass);
    close_pass_box();
}

static void pass_keyboard_event(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY) pass_ok_clicked(e);
    else if (lv_event_get_code(e) == LV_EVENT_CANCEL) close_pass_box();
}

static void pass_show_clicked(lv_event_t *e)
{
    (void)e;
    bool hide = !lv_textarea_get_password_mode(s_ui.pass_ta);
    lv_textarea_set_password_mode(s_ui.pass_ta, hide);
    lv_label_set_text(lv_obj_get_child(s_ui.pass_show, 0), hide ? "Show" : "Hide");
}

static void network_clicked(lv_event_t *e)
{
    int i = (int)(uintptr_t)lv_event_get_user_data(e);
    wifi_setup_status_t st;
    wifi_setup_status(&st);
    if (i >= st.n_aps || st.state == WIFI_SETUP_JOINING || st.state == WIFI_SETUP_SCANNING) return;
    snprintf(s_join_ssid, sizeof(s_join_ssid), "%s", st.aps[i].ssid);
    if (!st.aps[i].secure) {                    /* open: no password */
        join("");
        return;
    }
    char title[64];
    snprintf(title, sizeof(title), "Password for %s", s_join_ssid);
    entry_t en = entry_screen(title, "The Tab5 keeps it, to join this network from now on.",
                              pass_ok_clicked, pass_keyboard_event);
    s_ui.pass_box = en.box;
    s_ui.pass_ta = en.ta;
    s_ui.pass_ok = en.ok;
    s_ui.pass_hint = en.hint;
    lv_textarea_set_max_length(s_ui.pass_ta, 64);
    lv_textarea_set_password_mode(s_ui.pass_ta, true);
    lv_textarea_set_placeholder_text(s_ui.pass_ta, "password");
    s_ui.pass_show = dialog_button(en.box, "Show", 200, pass_show_clicked, NULL);
    lv_obj_set_pos(s_ui.pass_show, 820, 80);
}

static const char *signal_word(int rssi)
{
    return rssi >= -60 ? "strong" : rssi >= -72 ? "good" : "weak";
}

static void wifi_state_text(const wifi_setup_status_t *st)
{
    char ssid[33] = "", ip[24] = "", text[200];
    bool on = hal_wifi_connected(), named = hal_wifi_ssid(ssid, sizeof(ssid));
    if (!on) snprintf(text, sizeof(text), "Not connected.");
    else if (!named) snprintf(text, sizeof(text), "Connected.");       /* the sim: the computer's network */
    else if (hal_wifi_address(ip, sizeof(ip))) snprintf(text, sizeof(text), "Connected to %s (%s).", ssid, ip);
    else snprintf(text, sizeof(text), "Connected to %s.", ssid);
    if (st->message[0]) {
        size_t n = strlen(text);
        snprintf(text + n, sizeof(text) - n, "\n%s", st->message);
    }
    lv_label_set_text(s_ui.wifi_state, text);
    lv_obj_set_style_text_color(s_ui.wifi_state, lv_color_hex(st->state == WIFI_SETUP_FAILED ? ERROR_RED
                                                             : st->state == WIFI_SETUP_JOINED ? ACCENT : PANEL_TEXT), 0);
}

static void fill_networks(const wifi_setup_status_t *st)
{
    lv_obj_clean(s_ui.wifi_list);
    memset(s_ui.wifi_ap, 0, sizeof(s_ui.wifi_ap));
    for (int i = 0; i < st->n_aps && i < WIFI_SETUP_APS_MAX; i++) {
        lv_obj_t *b = lv_button_create(s_ui.wifi_list);
        style_dialog_button(b, lv_pct(100), network_clicked, (void *)(uintptr_t)i);
        lv_obj_set_height(b, 60);
        lv_obj_t *name = lv_label_create(b);
        lv_label_set_text(name, st->aps[i].ssid);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(name, 430);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_t *info = lv_label_create(b);
        lv_label_set_text_fmt(info, "%s%s", st->aps[i].secure ? "" : "open, ", signal_word(st->aps[i].rssi));
        lv_obj_set_style_text_color(info, lv_color_hex(PANEL_MUTED), 0);
        lv_obj_align(info, LV_ALIGN_RIGHT_MID, -8, 0);
        s_ui.wifi_ap[i] = b;
    }
    if (st->state == WIFI_SETUP_SCANNED && st->n_aps == 0) {
        lv_obj_t *l = lv_label_create(s_ui.wifi_list);
        lv_label_set_text(l, "No networks in reach.");
    }
}

static void poll_wifi(void)
{
    if (!s_ui.wifi) return;
    wifi_setup_status_t st;
    wifi_setup_status(&st);
    if (st.state == s_wifi_seen) return;
    s_wifi_seen = st.state;
    wifi_state_text(&st);
    if (st.state == WIFI_SETUP_SCANNED) fill_networks(&st);
    bool busy = st.state == WIFI_SETUP_SCANNING || st.state == WIFI_SETUP_JOINING;
    set_enabled(s_ui.wifi_scan, !busy);
    for (int i = 0; i < WIFI_SETUP_APS_MAX; i++)
        if (s_ui.wifi_ap[i]) set_enabled(s_ui.wifi_ap[i], !busy);
}

static void wifi_box_clicked(lv_event_t *e)
{
    if ((bool)(uintptr_t)lv_event_get_user_data(e)) {       /* Scan again */
        if (wifi_setup_scan()) s_wifi_seen = WIFI_SETUP_IDLE;
        poll_wifi();
    } else {
        close_wifi_box();
    }
}

static void open_wifi_box(void)
{
    if (s_ui.wifi) return;
    lv_obj_t *mb = new_box("Wi-Fi", 760);
    s_ui.wifi = mb;
    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_all(content, 16, 0);
    lv_obj_set_style_pad_row(content, 12, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    s_ui.wifi_state = lv_label_create(content);
    lv_label_set_long_mode(s_ui.wifi_state, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_ui.wifi_state, lv_pct(100));
    s_ui.wifi_list = lv_obj_create(content);
    lv_obj_remove_style_all(s_ui.wifi_list);
    lv_obj_set_size(s_ui.wifi_list, lv_pct(100), 290);
    lv_obj_set_flex_flow(s_ui.wifi_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_ui.wifi_list, 8, 0);
    lv_obj_set_scroll_dir(s_ui.wifi_list, LV_DIR_VER);

    s_ui.wifi_scan = lv_msgbox_add_footer_button(mb, "Scan again");
    s_ui.wifi_close = lv_msgbox_add_footer_button(mb, "Close");
    style_dialog_button(s_ui.wifi_scan, 220, wifi_box_clicked, (void *)(uintptr_t)true);
    style_dialog_button(s_ui.wifi_close, 200, wifi_box_clicked, (void *)(uintptr_t)false);
    finish_footer(mb, NULL);

    wifi_setup_scan();                          /* refused if one is running: shown as it goes */
    s_wifi_seen = (wifi_setup_state_t)-1;
    poll_wifi();
}

/* ---- the lichess account box -------------------------------------------- */

static void account_who_text(void)
{
    const lichess_account_t *acc = lichess_account();
    if (acc) lv_label_set_text_fmt(s_ui.account_who, "Signed in to lichess as %s.", acc->username);
    else lv_label_set_text(s_ui.account_who, lichess_has_token() ? "Not signed in: the token did not work."
                                                                  : "Not signed in: no lichess token.");
    lv_obj_update_flag(s_ui.account_sign_out, LV_OBJ_FLAG_HIDDEN, !lichess_has_token());
}

static void poll_account(void)
{
    if (!s_ui.account) return;
    lichess_account_t acc;
    if (token_setup_apply(&acc)) {
        char line[96];
        snprintf(line, sizeof(line), "lichess.org reachable\nSigned in as %s", acc.username);
        app_ui_set_status(line, true);
        account_who_text();
    }
    token_setup_status_t st;
    token_setup_status(&st);
    uint32_t color = PANEL_TEXT;
    const char *text = "";
    char buf[192];
    switch (st.state) {
    case TOKEN_SETUP_WAITING:  text = "Waiting for the browser..."; color = PANEL_MUTED; break;
    case TOKEN_SETUP_CHECKING: text = "Checking the token with lichess..."; break;
    case TOKEN_SETUP_DONE:
        snprintf(buf, sizeof(buf), "Saved: signed in as %s.", st.account.username);
        text = buf;
        color = ACCENT;
        break;
    case TOKEN_SETUP_FAILED:
        snprintf(buf, sizeof(buf), "Not saved: %s.", st.message);
        text = buf;
        color = ERROR_RED;
        break;
    case TOKEN_SETUP_LOCKED:   text = "Too many wrong codes: close this box and open it again."; color = ERROR_RED; break;
    default:                   text = st.message; color = ERROR_RED; break;
    }
    if (strcmp(lv_label_get_text(s_ui.account_state), text) != 0) lv_label_set_text(s_ui.account_state, text);
    lv_obj_set_style_text_color(s_ui.account_state, lv_color_hex(color), 0);
}

static void account_close_box(void)
{
    token_setup_close();
    poll_account();                                     /* a token accepted just now still counts */
    lv_msgbox_close_async(s_ui.account);
    s_ui.account = s_ui.account_who = s_ui.account_url = s_ui.account_code = s_ui.account_qr = NULL;
    s_ui.account_state = s_ui.account_close = s_ui.account_sign_out = NULL;
}

static void account_button(lv_event_t *e)
{
    bool sign_out = (bool)(uintptr_t)lv_event_get_user_data(e);
    if (sign_out) {
        token_setup_sign_out();
        app_ui_set_status("Not signed in to lichess", false);
        account_who_text();
        return;
    }
    account_close_box();
}

static void account_clicked(lv_event_t *e)
{
    (void)e;
    if (s_ui.account || s_ui.dialog || s_ui.confirm) return;
    if (lichess_live()) {
        lv_label_set_text(s_ui.saved, "Finish the lichess game first");
        lv_obj_set_style_text_color(s_ui.saved, lv_color_hex(ERROR_RED), 0);
        return;
    }
    lv_obj_t *mb = new_box("lichess account", 900);
    s_ui.account = mb;
    /* The text on the left, the QR code (the page with the code filled in) on the right. */
    lv_obj_t *content = lv_msgbox_get_content(mb);
    lv_obj_set_style_pad_hor(content, 16, 0);
    lv_obj_set_style_pad_ver(content, 16, 0);
    lv_obj_set_style_pad_column(content, 24, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_t *text = lv_obj_create(content);
    lv_obj_remove_style_all(text);
    lv_obj_set_height(text, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text, 12, 0);

    s_ui.account_who = lv_label_create(text);
    lv_obj_set_width(s_ui.account_who, lv_pct(100));
    lv_label_set_long_mode(s_ui.account_who, LV_LABEL_LONG_WRAP);
    s_ui.account_url = lv_label_create(text);
    lv_obj_set_width(s_ui.account_url, lv_pct(100));
    lv_label_set_long_mode(s_ui.account_url, LV_LABEL_LONG_WRAP);
    s_ui.account_code = lv_label_create(text);
    lv_obj_set_style_text_font(s_ui.account_code, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_letter_space(s_ui.account_code, 6, 0);
    s_ui.account_state = lv_label_create(text);
    lv_obj_set_width(s_ui.account_state, lv_pct(100));
    lv_label_set_long_mode(s_ui.account_state, LV_LABEL_LONG_WRAP);
    lv_label_set_text(s_ui.account_state, "");

    s_ui.account_qr = lv_qrcode_create(content);
    lv_qrcode_set_size(s_ui.account_qr, 230);
    lv_qrcode_set_dark_color(s_ui.account_qr, lv_color_black());
    lv_qrcode_set_light_color(s_ui.account_qr, lv_color_white());
    lv_obj_set_style_border_color(s_ui.account_qr, lv_color_white(), 0);   /* the quiet zone */
    lv_obj_set_style_border_width(s_ui.account_qr, 10, 0);

    s_ui.account_sign_out = lv_msgbox_add_footer_button(mb, "Sign out");
    s_ui.account_close = lv_msgbox_add_footer_button(mb, "Close");
    style_dialog_button(s_ui.account_sign_out, 200, account_button, (void *)(uintptr_t)true);
    style_dialog_button(s_ui.account_close, 200, account_button, (void *)(uintptr_t)false);
    finish_footer(mb, s_ui.account_close);

    if (token_setup_open()) {
        token_setup_status_t st;
        token_setup_status(&st);
        lv_label_set_text_fmt(s_ui.account_url, "To set a token, scan the QR code with your phone, or open "
                              "%s on the same network and enter:", st.url);
        lv_label_set_text(s_ui.account_code, st.code);
        lv_qrcode_update(s_ui.account_qr, st.qr_url, (uint32_t)strlen(st.qr_url));
    } else {
        lv_label_set_text(s_ui.account_url, "The token can be set from a browser once the Tab5 is on Wi-Fi.");
        lv_obj_add_flag(s_ui.account_code, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ui.account_qr, LV_OBJ_FLAG_HIDDEN);
    }
    account_who_text();
    poll_account();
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
    lv_obj_set_style_pad_hor(b, 2, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, FONT, 0);
    lv_obj_center(l);
    return b;
}

/* One clock: the player's name, then the time. */
static void clock_box(lv_obj_t *parent, int i)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(box, 1);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(box, lv_color_hex(PANEL_BG), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 8, 0);
    lv_obj_set_style_pad_hor(box, 12, 0);
    lv_obj_set_style_pad_ver(box, 6, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    s_ui.clock_name[i] = panel_label(box, FONT, PANEL_MUTED);
    lv_label_set_long_mode(s_ui.clock_name[i], LV_LABEL_LONG_DOT);
    lv_label_set_text(s_ui.clock_name[i], i ? "Black" : "White");
    /* The time, and the rating to its right. */
    lv_obj_t *line = lv_obj_create(box);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(line, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_SCROLLABLE);
    s_ui.clock_time[i] = lv_label_create(line);
    lv_obj_set_style_text_font(s_ui.clock_time[i], &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_ui.clock_time[i], lv_color_hex(PANEL_TEXT), 0);
    s_ui.clock_rating[i] = lv_label_create(line);
    lv_obj_set_style_text_font(s_ui.clock_rating[i], FONT, 0);
    lv_obj_set_style_text_color(s_ui.clock_rating[i], lv_color_hex(PANEL_MUTED), 0);
    lv_obj_set_style_pad_bottom(s_ui.clock_rating[i], 6, 0);
    lv_label_set_text(s_ui.clock_rating[i], "");
    lv_label_set_text(s_ui.clock_time[i], "");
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

    /* The title, and the menu button on the right. */
    lv_obj_t *header = lv_obj_create(panel);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *title = lv_label_create(header);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(PANEL_TEXT), 0);
    lv_label_set_text(title, "Lichess-Tab5");
    s_ui.title = title;
    lv_obj_t *spacer = plain_obj(header);              /* pushes the battery to the right */
    lv_obj_set_height(spacer, 1);
    lv_obj_set_flex_grow(spacer, 1);
    create_battery(header);
    lv_obj_t *gap = plain_obj(header);
    lv_obj_set_size(gap, 14, 1);
    s_ui.menu_button = panel_button(header, LV_SYMBOL_LIST, menu_button_clicked);
    lv_obj_set_flex_grow(s_ui.menu_button, 0);
    lv_obj_set_size(s_ui.menu_button, 72, 64);

    s_ui.status = panel_label(panel, FONT, PANEL_TEXT);

    s_ui.clocks = lv_obj_create(panel);
    lv_obj_remove_style_all(s_ui.clocks);
    lv_obj_set_size(s_ui.clocks, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_ui.clocks, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_ui.clocks, 12, 0);
    lv_obj_remove_flag(s_ui.clocks, LV_OBJ_FLAG_SCROLLABLE);
    clock_box(s_ui.clocks, 0);
    clock_box(s_ui.clocks, 1);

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

    s_ui.offer = lv_obj_create(panel);
    lv_obj_remove_style_all(s_ui.offer);
    lv_obj_set_size(s_ui.offer, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_ui.offer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_ui.offer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(s_ui.offer, lv_color_hex(CLOCK_ON_BG), 0);
    lv_obj_set_style_bg_opa(s_ui.offer, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_ui.offer, 8, 0);
    lv_obj_set_style_pad_all(s_ui.offer, 10, 0);
    lv_obj_set_style_pad_column(s_ui.offer, 10, 0);
    lv_obj_remove_flag(s_ui.offer, LV_OBJ_FLAG_SCROLLABLE);
    s_ui.offer_text = panel_label(s_ui.offer, FONT, 0xFFFFFF);
    lv_obj_set_width(s_ui.offer_text, 1);
    lv_obj_set_flex_grow(s_ui.offer_text, 1);
    lv_label_set_text(s_ui.offer_text, "");
    s_ui.offer_yes = panel_button(s_ui.offer, "Accept", offer_yes_clicked);
    s_ui.offer_no = panel_button(s_ui.offer, "Decline", offer_no_clicked);
    lv_obj_set_flex_grow(s_ui.offer_yes, 0);
    lv_obj_set_flex_grow(s_ui.offer_no, 0);
    lv_obj_set_style_pad_hor(s_ui.offer_yes, 14, 0);
    lv_obj_set_style_pad_hor(s_ui.offer_no, 14, 0);
    lv_obj_set_width(s_ui.offer_yes, LV_SIZE_CONTENT);
    lv_obj_set_width(s_ui.offer_no, LV_SIZE_CONTENT);
    lv_obj_add_flag(s_ui.offer, LV_OBJ_FLAG_HIDDEN);

    /* Review: first, back, next, last. */
    s_ui.nav = lv_obj_create(panel);
    lv_obj_remove_style_all(s_ui.nav);
    lv_obj_set_size(s_ui.nav, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_ui.nav, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_ui.nav, 8, 0);
    lv_obj_remove_flag(s_ui.nav, LV_OBJ_FLAG_SCROLLABLE);
    static const struct { const char *sym; int step; } k_nav[] = {
        { LV_SYMBOL_PREV, -2 }, { LV_SYMBOL_LEFT, -1 }, { LV_SYMBOL_RIGHT, 1 }, { LV_SYMBOL_NEXT, 2 },
    };
    lv_obj_t **nav[] = { &s_ui.nav_first, &s_ui.nav_back, &s_ui.nav_next, &s_ui.nav_last };
    for (int i = 0; i < 4; i++) {
        *nav[i] = panel_button(s_ui.nav, k_nav[i].sym, nav_clicked);
        lv_obj_remove_event_cb(*nav[i], nav_clicked);
        lv_obj_add_event_cb(*nav[i], nav_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)k_nav[i].step);
    }
    lv_obj_add_flag(s_ui.nav, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *buttons = lv_obj_create(panel);
    lv_obj_remove_style_all(buttons);
    lv_obj_set_size(buttons, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(buttons, 8, 0);
    s_ui.new_game = panel_button(buttons, "New", new_game_clicked);
    s_ui.undo = panel_button(buttons, "Undo", undo_clicked);
    s_ui.retry = panel_button(buttons, LV_SYMBOL_REFRESH " Retry", retry_clicked);
    s_ui.resign = panel_button(buttons, "Resign", resign_clicked);
    s_ui.draw = panel_button(buttons, "Draw", draw_clicked);
    s_ui.flip = panel_button(buttons, LV_SYMBOL_LOOP, flip_clicked);   /* room for five buttons */
    lv_obj_set_flex_grow(s_ui.flip, 0);
    lv_obj_set_width(s_ui.flip, 64);
    lv_obj_set_style_bg_color(s_ui.retry, lv_color_hex(ERROR_RED), 0);
    lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);

    s_ui.saved = panel_label(panel, FONT, PANEL_MUTED);
    lv_label_set_long_mode(s_ui.saved, LV_LABEL_LONG_DOT);
    lv_label_set_text(s_ui.saved, "");

    s_net_status = panel_label(panel, FONT, PANEL_MUTED);
    s_ui.net_status = s_net_status;
    lv_label_set_text_fmt(s_net_status, "%s\nNetwork: checking...", platform_name);

    /* The eval bar: white's share from white's side of the board. */
    s_ui.eval_bar = lv_obj_create(scr);
    lv_obj_remove_style_all(s_ui.eval_bar);
    lv_obj_set_pos(s_ui.eval_bar, EVAL_BAR_X, (720 - EVAL_BAR_H) / 2);
    lv_obj_set_size(s_ui.eval_bar, EVAL_BAR_W, EVAL_BAR_H);
    lv_obj_set_style_bg_color(s_ui.eval_bar, lv_color_hex(0x403D39), 0);
    lv_obj_set_style_bg_opa(s_ui.eval_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_ui.eval_bar, 4, 0);
    lv_obj_set_style_clip_corner(s_ui.eval_bar, true, 0);
    lv_obj_remove_flag(s_ui.eval_bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_ui.eval_white = lv_obj_create(s_ui.eval_bar);
    lv_obj_remove_style_all(s_ui.eval_white);
    lv_obj_set_size(s_ui.eval_white, lv_pct(100), EVAL_BAR_H / 2);
    lv_obj_set_style_bg_color(s_ui.eval_white, lv_color_hex(0xE8E6E3), 0);
    lv_obj_set_style_bg_opa(s_ui.eval_white, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_ui.eval_white, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_ui.eval_white, LV_ALIGN_BOTTOM_MID, 0, 0);
    s_ui.eval_label = lv_label_create(s_ui.eval_bar);
    lv_obj_set_style_text_font(s_ui.eval_label, &lv_font_montserrat_14, 0);
    lv_label_set_text(s_ui.eval_label, "");
    char on[4] = "";
    s_evalbar_on = hal_storage_get_str("evalbar", on, sizeof(on)) && on[0] == '1';
    if (hal_storage_get_str("sound", on, sizeof(on)) && on[0] >= '0' && on[0] <= '2') s_sound_level = on[0] - '0';
    hal_audio_set_volume(SOUND_VOLUMES[s_sound_level]);
    if (hal_storage_get_str("bright", on, sizeof(on)) && on[0] >= '0' && on[0] <= '3') s_bright_level = on[0] - '0';
    hal_display_set_brightness(BRIGHT_LEVELS[s_bright_level]);
    if (hal_storage_get_str("board", on, sizeof(on))) {
        int t = atoi(on);
        if (t >= 0 && t < board_view_theme_count()) s_board_theme = t;
    }
    board_view_set_theme(s_ui.board, s_board_theme);
    sound_check();                                      /* the board as it starts: silent */

    lv_timer_create(poll_timer, 100, NULL);
    update_panel();
    update_eval_bar();
    show_crash_box();
}

void app_ui_set_status(const char *text, bool ok)
{
    if (!s_net_status) return;
    lv_label_set_text(s_net_status, text);
    lv_obj_set_style_text_color(s_net_status, lv_color_hex(ok ? ACCENT : ERROR_RED), 0);
}
