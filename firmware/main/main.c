#include "esp_log.h"
#include "hal/display_input.h"
#include "hal/platform.h"
#include "hal/storage.h"
#include "net/net_check.h"
#include "app_ui.h"
#include "sdkconfig.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "Lichess-Tab5 starting");
    if (!hal_display_init()) {
        return;
    }
    if (!hal_storage_init()) ESP_LOGE(TAG, "no file system: games will not be saved");
    hal_display_lock(0);
    app_ui_create(hal_platform_name());
    hal_display_unlock();

    /* M0: join Wi-Fi through the C6 and make one HTTPS request to lichess.org. */
    char summary[256];
    bool ok = net_check_run(CONFIG_TAB5_WIFI_SSID, CONFIG_TAB5_WIFI_PASSWORD,
                            summary, sizeof(summary));
    if (ok) ESP_LOGI(TAG, "net check OK: %s", summary);
    else    ESP_LOGE(TAG, "net check FAILED: %s", summary);

    hal_display_lock(0);
    app_ui_set_status(summary, ok);
    hal_display_unlock();
}
