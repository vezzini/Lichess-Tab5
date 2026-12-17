#include "hal/display_input.h"
#include "app_ui.h"
#include "lvgl.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (!hal_display_init()) {
        fprintf(stderr, "display init failed (is WAYLAND_DISPLAY/DISPLAY set?)\n");
        return 1;
    }
    app_ui_create("PC simulator (SDL2)");

    /* SIM_EXIT_AFTER_MS lets CI run the binary headless as a smoke test. */
    const char *exit_after = getenv("SIM_EXIT_AFTER_MS");
    uint32_t deadline = exit_after ? SDL_GetTicks() + (uint32_t)atoi(exit_after) : 0;

    for (;;) {
        uint32_t idle = lv_timer_handler();
        if (deadline && SDL_GetTicks() >= deadline) break;
        SDL_Delay(idle < 1 ? 1 : (idle > 16 ? 16 : idle));
    }
    return 0;
}
