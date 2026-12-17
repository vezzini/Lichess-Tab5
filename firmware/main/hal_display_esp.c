// Firmware implementation of hal/display_input.h on top of the Tab5 BSP.
#include "hal/display_input.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "esp_log.h"

static const char *TAG = "hal_display";

bool hal_display_init(void)
{
    bsp_display_cfg_t cfg = {
        .lvgl_port_cfg = ESP_LVGL_PORT_INIT_CONFIG(),
        .buffer_size = BSP_LCD_H_RES * 80,
        .double_buffer = true,
        .flags = {
            .buff_dma = false,
            .buff_spiram = true,
            .sw_rotate = true,
        },
    };
    lv_display_t *disp = bsp_display_start_with_config(&cfg);
    if (!disp) {
        ESP_LOGE(TAG, "display init failed");
        return false;
    }
    /* The native panel is 720x1280 portrait; the app is landscape. */
    bsp_display_lock(0);
    lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_90);
    bsp_display_unlock();
    bsp_display_backlight_on();
    ESP_LOGI(TAG, "display %dx%d", (int)lv_display_get_horizontal_resolution(disp),
             (int)lv_display_get_vertical_resolution(disp));
    return true;
}

bool hal_display_lock(int timeout_ms) { return bsp_display_lock(timeout_ms < 0 ? 0 : timeout_ms); }
void hal_display_unlock(void) { bsp_display_unlock(); }
void hal_display_set_brightness(int percent) { bsp_display_brightness_set(percent); }
