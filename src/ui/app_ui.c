#include "app_ui.h"
#include "lvgl.h"
#include "board_view/pieces.h"
#include "chess_core/chess_core.h"

#define BOARD_PX 720
#define SQ_PX (BOARD_PX / 8)

/* M0 bring-up screen: a 720x720 board placeholder on the left and the
 * 560 px side panel on the right, matching the target layout. Tapping a
 * square highlights it, which checks touch / mouse input and orientation. */

static lv_obj_t *s_selected;
static lv_obj_t *s_status;
static cc_game_t *s_game;

static void square_clicked(lv_event_t *e)
{
    lv_obj_t *sq = lv_event_get_target(e);
    if (s_selected) lv_obj_remove_state(s_selected, LV_STATE_CHECKED);
    s_selected = sq;
    lv_obj_add_state(sq, LV_STATE_CHECKED);
}

void app_ui_create(const char *platform_name)
{
    lv_obj_t *scr = lv_screen_active();
    if (!s_game) s_game = cc_new();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x161512), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *board = lv_obj_create(scr);
    lv_obj_remove_style_all(board);
    lv_obj_set_size(board, BOARD_PX, BOARD_PX);
    lv_obj_align(board, LV_ALIGN_LEFT_MID, 0, 0);

    for (int r = 0; r < 8; r++) {
        for (int f = 0; f < 8; f++) {
            lv_obj_t *sq = lv_obj_create(board);
            lv_obj_remove_style_all(sq);
            lv_obj_set_size(sq, SQ_PX, SQ_PX);
            lv_obj_set_pos(sq, f * SQ_PX, r * SQ_PX);
            bool light = ((r + f) % 2) == 0;
            /* lichess "brown" board colours */
            lv_obj_set_style_bg_color(sq, lv_color_hex(light ? 0xF0D9B5 : 0xB58863), 0);
            lv_obj_set_style_bg_color(sq, lv_color_hex(0x829769), LV_STATE_CHECKED);
            lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
            lv_obj_add_flag(sq, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(sq, square_clicked, LV_EVENT_CLICKED, NULL);

            /* Start position (row 0 is rank 8). Full board_view comes next in M1. */
            cc_piece_t pc = cc_piece_at(s_game, CC_SQ(f, 7 - r));
            if (pc != CC_EMPTY) {
                lv_obj_t *img = lv_image_create(sq);
                lv_image_set_src(img, board_pieces_cburnett[pc]);
                lv_obj_center(img);
                lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
            }
        }
    }

    lv_obj_t *panel = lv_obj_create(scr);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 1280 - BOARD_PX, BOARD_PX);
    lv_obj_align(panel, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_pad_all(panel, 32, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 16, 0);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Lichess-Tab5");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xBABABA), 0);

    lv_obj_t *sub = lv_label_create(panel);
    lv_label_set_text_fmt(sub, "M0 bring-up\nPlatform: %s\nTap a square to test input.", platform_name);
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x999999), 0);

    s_status = lv_label_create(panel);
    lv_obj_set_width(s_status, lv_pct(100));
    lv_label_set_long_mode(s_status, LV_LABEL_LONG_WRAP);
    lv_label_set_text(s_status, "Network: checking...");
    lv_obj_set_style_text_font(s_status, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_status, lv_color_hex(0x999999), 0);
}

void app_ui_set_status(const char *text, bool ok)
{
    if (!s_status) return;
    lv_label_set_text(s_status, text);
    lv_obj_set_style_text_color(s_status, lv_color_hex(ok ? 0x629924 : 0xCC3333), 0);
}
