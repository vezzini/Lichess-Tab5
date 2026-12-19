#include "esp_log.h"
#include "hal/display_input.h"
#include "hal/platform.h"
#include "hal/storage.h"
#include "net/net_check.h"
#include "lichess/lichess.h"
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

    /* Join Wi-Fi through the C6, check lichess.org, then sign in with the token. */
    char summary[256];
    lichess_set_token(CONFIG_TAB5_LICHESS_TOKEN);
    bool ok = net_check_run(CONFIG_TAB5_WIFI_SSID, CONFIG_TAB5_WIFI_PASSWORD,
                            summary, sizeof(summary));
    if (ok) ok = net_check_sign_in(summary, sizeof(summary));
    if (ok) ESP_LOGI(TAG, "net check OK: %s", summary);
    else    ESP_LOGE(TAG, "net check FAILED: %s", summary);

    hal_display_lock(0);
    app_ui_set_status(summary, ok);
    hal_display_unlock();
}
