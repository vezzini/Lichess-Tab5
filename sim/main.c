#include "hal/display_input.h"
#include "hal/platform.h"
#include "net/net_check.h"
#include "app_ui.h"
#include "lvgl.h"
#include <SDL2/SDL.h>
#include <curl/curl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

/* The network check runs on its own thread so the window stays responsive.
 * LVGL is only touched from the main loop, which picks up the result. */
static char s_net_summary[256];
static bool s_net_ok;
static atomic_bool s_net_done;

static void *net_thread(void *arg)
{
    (void)arg;
    s_net_ok = net_check_run(NULL, NULL, s_net_summary, sizeof(s_net_summary));
    printf("net check: %s\n%s\n", s_net_ok ? "OK" : "FAILED", s_net_summary);
    fflush(stdout);
    atomic_store(&s_net_done, true);
    return NULL;
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    curl_global_init(CURL_GLOBAL_DEFAULT);
    if (!hal_display_init()) {
        fprintf(stderr, "display init failed (is WAYLAND_DISPLAY/DISPLAY set?)\n");
        return 1;
    }
    app_ui_create(hal_platform_name());

    pthread_t net;
    pthread_create(&net, NULL, net_thread, NULL);
    bool net_shown = false;

    /* SIM_EXIT_AFTER_MS lets CI run the binary headless as a smoke test. */
    const char *exit_after = getenv("SIM_EXIT_AFTER_MS");
    uint32_t deadline = exit_after ? SDL_GetTicks() + (uint32_t)atoi(exit_after) : 0;

    for (;;) {
        if (!net_shown && atomic_load(&s_net_done)) {
            app_ui_set_status(s_net_summary, s_net_ok);
            net_shown = true;
        }
        uint32_t idle = lv_timer_handler();
        if (deadline && SDL_GetTicks() >= deadline) break;
        SDL_Delay(idle < 1 ? 1 : (idle > 16 ? 16 : idle));
    }
    return 0;
}
