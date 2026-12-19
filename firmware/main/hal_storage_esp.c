// HAL storage on the Tab5: LittleFS on the "storage" partition (partitions.csv),
// mounted at /littlefs and formatted the first time.
#include "hal/storage.h"
#include "esp_littlefs.h"
#include "esp_log.h"

static const char *TAG = "storage";
#define ROOT "/littlefs"

bool hal_storage_init(void)
{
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
