// Shared UI entry point. Must not include any ESP-IDF header (see plan 3a).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/** Build the bring-up screen on the active LVGL display (1280x720). */
void app_ui_create(const char *platform_name);

#ifdef __cplusplus
}
#endif
