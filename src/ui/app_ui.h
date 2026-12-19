// Shared UI entry point. Must not include any ESP-IDF header (see plan 3a).
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/** Build the bring-up screen on the active LVGL display (1280x720). */
void app_ui_create(const char *platform_name);

struct engine_provider;
/** Engine for games against the computer (default: engine_stockfish, i.e.
 *  chess-api.com with stockfish.online as fallback). */
void app_ui_set_engine(const struct engine_provider *engine);

/** Replace the status text in the side panel. Hold the LVGL lock when calling
 *  from another task (hal_display_lock). `ok` colours it green, else red. */
void app_ui_set_status(const char *text, bool ok);

#ifdef __cplusplus
}
#endif
