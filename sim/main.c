#include "hal/display_input.h"
#include "hal/platform.h"
#include "hal/storage.h"
#include "net/net_check.h"
#include "app_ui.h"
#include "engine/engine.h"
#include "lichess/lichess.h"
#include "lvgl.h"
#include <SDL2/SDL.h>
#include <curl/curl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The network check runs on its own thread so the window stays responsive.
 * LVGL is only touched from the main loop, which picks up the result. */
static char s_net_summary[256];
static bool s_net_ok;
static atomic_bool s_net_done;

static void *net_thread(void *arg)
{
    (void)arg;
    s_net_ok = net_check_run(NULL, NULL, s_net_summary, sizeof(s_net_summary));
    if (s_net_ok) s_net_ok = net_check_sign_in(s_net_summary, sizeof(s_net_summary));
    printf("net check: %s\n%s\n", s_net_ok ? "OK" : "FAILED", s_net_summary);
    fflush(stdout);
    atomic_store(&s_net_done, true);
    return NULL;
}

/* SIM_SCREENSHOT=<file.ppm>: save the screen (binary PPM) before a SIM_EXIT_AFTER_MS exit. */
static void save_screenshot(const char *path)
{
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!buf) { fprintf(stderr, "screenshot: snapshot failed\n"); return; }
    FILE *f = fopen(path, "wb");
    if (f) {
        uint32_t w = buf->header.w, h = buf->header.h;
        fprintf(f, "P6\n%u %u\n255\n", (unsigned)w, (unsigned)h);
        for (uint32_t y = 0; y < h; y++) {
            const uint8_t *row = buf->data + y * buf->header.stride;
            for (uint32_t x = 0; x < w; x++) {            /* LVGL RGB888 is stored B, G, R */
                const uint8_t px[3] = { row[x * 3 + 2], row[x * 3 + 1], row[x * 3] };
                fwrite(px, 1, 3, f);
            }
        }
        fclose(f);
        printf("screenshot: %s (%ux%u)\n", path, (unsigned)w, (unsigned)h);
    }
    lv_draw_buf_destroy(buf);
}

/* The lichess token: $LICHESS_TOKEN, else the first line of <files root>/token
 * (~/.tab5chess/token). Never printed. */
static void load_lichess_token(void)
{
    const char *env = getenv("LICHESS_TOKEN");
    if (env && *env) { lichess_set_token(env); return; }
    char path[600], line[200] = "";
    snprintf(path, sizeof(path), "%s/token", hal_storage_files_root());
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(line, sizeof(line), f)) lichess_set_token(line);
    fclose(f);
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    curl_global_init(CURL_GLOBAL_DEFAULT);
    if (!hal_display_init()) {
        fprintf(stderr, "display init failed (is WAYLAND_DISPLAY/DISPLAY set?)\n");
        return 1;
    }
    if (hal_storage_init()) printf("saved games: %s/games\n", hal_storage_files_root());
    load_lichess_token();
    app_ui_create(hal_platform_name());
    /* SIM_ENGINE=random: play the computer offline (random legal moves). */
    const char *engine = getenv("SIM_ENGINE");
    if (engine && strcmp(engine, "random") == 0) app_ui_set_engine(&engine_random);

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
        if (deadline && SDL_GetTicks() >= deadline) {
            const char *shot = getenv("SIM_SCREENSHOT");
            if (shot) save_screenshot(shot);
            break;
        }
        SDL_Delay(idle < 1 ? 1 : (idle > 16 ? 16 : idle));
    }
    return 0;
}
