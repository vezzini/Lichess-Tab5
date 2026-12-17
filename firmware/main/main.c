#include "esp_log.h"
#include "hal/display_input.h"
#include "app_ui.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "Lichess-Tab5 starting");
    if (!hal_display_init()) {
        return;
    }
    hal_display_lock(0);
    app_ui_create("Tab5 (ESP32-P4)");
    hal_display_unlock();
}
