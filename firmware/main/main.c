#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hal/audio.h"
#include "hal/display_input.h"
#include "hal/ota.h"
#include "hal/platform.h"
#include "hal/storage.h"
#include "net/net_check.h"
#include "lichess/lichess.h"
#include "setup/token_setup.h"
#include "setup/wifi_setup.h"
#include "app_ui.h"
#include "crash_log.h"
#include "sdkconfig.h"

static bool joining(void)
{
    static wifi_setup_status_t st;          /* big: keep it off the stack */
    wifi_setup_status(&st);
    return st.state == WIFI_SETUP_JOINING;
}

static const char *TAG = "main";

void app_main(void)
{
    crash_log_init();
    ESP_LOGI(TAG, "Lichess-Tab5 %s starting", hal_app_version());
    if (!hal_display_init()) {
        return;
    }
    bool files = hal_storage_init();
    if (!files) ESP_LOGE(TAG, "no file system: games will not be saved");
    crash_log_save(files ? hal_storage_files_root() : NULL);
    hal_audio_init();
    hal_power_init();
    /* The token set from the setup page if there is one, else the build-time one. */
    if (token_setup_load(CONFIG_TAB5_LICHESS_TOKEN)) ESP_LOGI(TAG, "using the lichess token saved on the Tab5");
    hal_display_lock(0);
    app_ui_create(hal_platform_name());
    hal_display_unlock();

    /* Join Wi-Fi through the C6, check lichess.org, then sign in with the token. */
    char summary[256];
    /* The network chosen on the screen if there is one, else the build-time one. */
    char ssid[33], pass[65];
    wifi_setup_credentials(CONFIG_TAB5_WIFI_SSID, CONFIG_TAB5_WIFI_PASSWORD, ssid, sizeof(ssid), pass, sizeof(pass));
    bool ok = net_check_run(ssid, pass, summary, sizeof(summary));
    memset(pass, 0, sizeof(pass));
    if (ok) ok = net_check_sign_in(summary, sizeof(summary));
    if (ok) ESP_LOGI(TAG, "net check OK: %s", summary);
    else    ESP_LOGE(TAG, "net check FAILED: %s", summary);

    hal_display_lock(0);
    app_ui_set_status(summary, ok);
    hal_display_unlock();

    /* Watch the connection. The HAL keeps rejoining Wi-Fi after a drop; when
     * it is back, check lichess.org again (and sign in if that never
     * happened). An unreachable lichess.org is tried again every minute. */
    bool was_up = hal_wifi_connected(), reached = ok;
    int idle_s = 0, quiet_fails = 0, uptime_s = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
#if CONFIG_TAB5_CRASH_TEST
        static int crash_in_s = 30;                     /* testing crash logging: see Kconfig */
        char crashed[8];
        if (--crash_in_s == 0 && !hal_crash_last(crashed, sizeof(crashed))) {
            ESP_LOGW(TAG, "TAB5_CRASH_TEST: crashing on purpose");
            abort();
        }
#endif
        if (++uptime_s == 20) hal_ota_mark_good();         /* it started and runs: no rollback */
        bool up = hal_wifi_connected();
        idle_s++;
        if (!up && joining()) {
            /* Leaving on purpose for a join from the Wi-Fi screen, which
             * reports it itself. Check lichess.org at once when a network
             * is back; say "Wi-Fi lost" only if none is after the join. */
            was_up = true;
            reached = false;
            quiet_fails = 0;
            idle_s = 60;
            continue;
        }
        if (up == was_up && (!up || reached || idle_s < 60)) continue;
        was_up = up;
        idle_s = 0;
        if (!up) {
            ESP_LOGW(TAG, "Wi-Fi lost: reconnecting");
            snprintf(summary, sizeof(summary), "Wi-Fi lost: reconnecting...");
            ok = false;
            quiet_fails = 0;
        } else {
            ok = reached = net_check_run(NULL, NULL, summary, sizeof(summary));   /* already joined */
            const lichess_account_t *acc = lichess_account();
            if (ok && acc) {
                size_t used = strlen(summary);
                snprintf(summary + used, sizeof(summary) - used, "\nSigned in as %s", acc->username);
            } else if (ok) {
                ok = net_check_sign_in(summary, sizeof(summary));
            }
            if (!ok && quiet_fails < 2) {
                /* Just back on a network, the first lookups can fail: try
                 * again in 5 s before showing an error. */
                quiet_fails++;
                ESP_LOGW(TAG, "net check failed (%s): again in 5 s", summary);
                idle_s = 55;
                continue;
            }
            quiet_fails = ok ? 0 : quiet_fails;
            if (ok) ESP_LOGI(TAG, "net check OK: %s", summary);
            else    ESP_LOGE(TAG, "net check FAILED: %s", summary);
        }
        hal_display_lock(0);
        app_ui_set_status(summary, ok);
        hal_display_unlock();
    }
}
