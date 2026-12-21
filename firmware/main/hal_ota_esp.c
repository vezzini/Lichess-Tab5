// HAL OTA on the Tab5: esp_https_ota writes the new firmware into the other
// app slot (ota_0 / ota_1, partitions.csv), which then starts next. With
// rollback on (sdkconfig.defaults) a new version must call
// hal_ota_mark_good once it works; if it resets before that, the bootloader
// goes back to the version before.
#include "hal/ota.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_secure_boot.h"
#include "esp_system.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "ota";

const char *hal_app_version(void)
{
    return esp_app_get_description()->version;
}

static void fail(char *err, size_t err_len, const char *what, esp_err_t e)
{
    if (e == ESP_ERR_OTA_VALIDATE_FAILED || e == ESP_ERR_IMAGE_INVALID)
        snprintf(err, err_len, "the file is not valid firmware, or not signed with the right key");
    else
        snprintf(err, err_len, "%s (%s)", what, esp_err_to_name(e));
    ESP_LOGE(TAG, "%s: %s", what, esp_err_to_name(e));
}

bool hal_ota_install(const char *url, hal_ota_progress_cb progress, void *user, char *err, size_t err_len)
{
#if CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT
    /* An update is trusted only if a key that signed this firmware signed
     * it too: a local build, unsigned, cannot take one. */
    esp_image_sig_public_key_digests_t keys = { 0 };
    if (esp_secure_boot_get_signature_blocks_for_running_app(false, &keys) != ESP_OK) {
        snprintf(err, err_len, "this firmware is not a signed release; flash a release over USB first");
        ESP_LOGW(TAG, "the running app is not signed: no updates");
        return false;
    }
#endif
    esp_http_client_config_t http = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "Lichess-Tab5",
        .timeout_ms = 30000,
        .keep_alive_enable = true,
        .buffer_size = 4096,
        .buffer_size_tx = 4096,         /* GitHub's redirect goes to a long, signed URL */
        .max_redirection_count = 5,
    };
    esp_https_ota_config_t cfg = { .http_config = &http };
    esp_https_ota_handle_t h = NULL;
    ESP_LOGI(TAG, "downloading %s", url);
    esp_err_t e = esp_https_ota_begin(&cfg, &h);
    if (e != ESP_OK) {
        fail(err, err_len, "cannot download the update", e);
        return false;
    }
    esp_app_desc_t desc;
    e = esp_https_ota_get_img_desc(h, &desc);
    if (e != ESP_OK || strcmp(desc.project_name, esp_app_get_description()->project_name) != 0) {
        esp_https_ota_abort(h);
        snprintf(err, err_len, "the file is not Lichess-Tab5 firmware");
        ESP_LOGE(TAG, "not this app: %s", e == ESP_OK ? desc.project_name : esp_err_to_name(e));
        return false;
    }
    ESP_LOGI(TAG, "installing version %s", desc.version);
    int total = esp_https_ota_get_image_size(h), shown = -1;
    while ((e = esp_https_ota_perform(h)) == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
        int read = esp_https_ota_get_image_len_read(h);
        int pct = total > 0 ? (int)((long long)read * 100 / total) : 0;
        if (pct != shown && progress) progress(pct, user);
        if (pct / 10 != shown / 10) ESP_LOGI(TAG, "%d%%", pct);
        shown = pct;
    }
    if (e != ESP_OK || !esp_https_ota_is_complete_data_received(h)) {
        esp_https_ota_abort(h);
        fail(err, err_len, "the download broke off", e != ESP_OK ? e : ESP_ERR_INVALID_SIZE);
        return false;
    }
    e = esp_https_ota_finish(h);          /* checks the image (and its signature) */
    if (e != ESP_OK) {
        fail(err, err_len, "the update was refused", e);
        return false;
    }
    if (progress) progress(100, user);
    ESP_LOGI(TAG, "version %s installed: it starts after a restart", desc.version);
    return true;
}

void hal_ota_restart(void)
{
    ESP_LOGI(TAG, "restarting into the new version");
    esp_restart();
}

void hal_ota_mark_good(void)
{
    esp_ota_img_states_t st;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "version %s works: kept (no rollback)", hal_app_version());
    }
}
