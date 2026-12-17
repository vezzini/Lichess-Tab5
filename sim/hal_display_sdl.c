// Simulator implementation of hal/display_input.h: LVGL SDL window, mouse acts as touch.
#include "hal/display_input.h"
#include "lvgl.h"
#include <SDL2/SDL.h>

static uint32_t tick_cb(void) { return SDL_GetTicks(); }

bool hal_display_init(void)
{
    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *disp = lv_sdl_window_create(1280, 720);
    if (!disp) return false;
    lv_sdl_window_set_title(disp, "Lichess-Tab5 simulator");
    lv_sdl_mouse_create();
    lv_sdl_mousewheel_create();
    lv_sdl_keyboard_create();
    return true;
}

/* Single-threaded simulator: LVGL is only touched from the main loop. */
bool hal_display_lock(int timeout_ms) { (void)timeout_ms; return true; }
void hal_display_unlock(void) {}
void hal_display_set_brightness(int percent) { (void)percent; }
