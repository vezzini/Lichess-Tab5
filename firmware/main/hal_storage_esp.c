// HAL storage on the Tab5: LittleFS on the "storage" partition (partitions.csv),
// mounted at /littlefs and formatted the first time.
#include "hal/storage.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "storage";
#define ROOT "/littlefs"

#define NVS_NS "tab5"

bool hal_storage_init(void)
{
    /* NVS for settings (also initialised by Wi-Fi; a second init is a no-op). */
    esp_err_t nerr = nvs_flash_init();
    if (nerr == ESP_ERR_NVS_NO_FREE_PAGES || nerr == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nerr = nvs_flash_init();
    }
    if (nerr != ESP_OK) ESP_LOGE(TAG, "NVS: %s", esp_err_to_name(nerr));

    esp_vfs_littlefs_conf_t conf = {
        .base_path = ROOT,
        .partition_label = "storage",
        .format_if_mount_failed = true,
    };
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mounting LittleFS failed: %s", esp_err_to_name(err));
        return false;
    }
    size_t total = 0, used = 0;
    esp_littlefs_info(conf.partition_label, &total, &used);
    ESP_LOGI(TAG, "LittleFS at " ROOT ": %u of %u KB used", (unsigned)(used / 1024), (unsigned)(total / 1024));
    return true;
}

const char *hal_storage_files_root(void)
{
    return ROOT;
}

/* Settings in NVS (not encrypted until M6). Values are never logged. */
bool hal_storage_get_str(const char *key, char *out, size_t out_len)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = out_len;
    esp_err_t err = nvs_get_str(h, key, out, &len);
    nvs_close(h);
    if (err != ESP_OK && out_len) out[0] = '\0';
    return err == ESP_OK;
}

bool hal_storage_set_str(const char *key, const char *value)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_set_str(h, key, value);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGE(TAG, "saving setting %s: %s", key, esp_err_to_name(err));
    return err == ESP_OK;
}

bool hal_storage_erase(const char *key)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_erase_key(h, key);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
}
