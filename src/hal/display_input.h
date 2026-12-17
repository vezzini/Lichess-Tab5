// HAL: display + touch. firmware -> Tab5 BSP (MIPI-DSI + touch) ; sim -> LVGL SDL window, mouse = touch
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/** Initialise display, input and LVGL. Afterwards the LVGL screen is 1280x720 landscape. */
bool hal_display_init(void);

/** Serialise LVGL access from non-UI tasks. */
bool hal_display_lock(int timeout_ms);
void hal_display_unlock(void);

void hal_display_set_brightness(int percent);

#ifdef __cplusplus
}
#endif
