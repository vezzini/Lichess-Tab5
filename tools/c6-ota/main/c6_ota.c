// One-shot tool: upgrade the Tab5's ESP32-C6 (ESP-Hosted slave) to the firmware
// embedded from fw/c6_app.bin, through the existing SDIO link. Follows
// esp_hosted's examples/host_performs_slave_ota.
//
// Flow: power the C6 -> connect -> read its version -> if older than 2.12,
// validate the embedded image -> OTA begin/write/end (+activate on >= 2.6)
// -> restart the P4, which resets the C6 into the new firmware -> this tool
// runs again and reports the new version. An NVS flag stops it from repeating
// the upgrade if the C6 still reports an old version afterwards.
#include <inttypes.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_event.h"
#include "esp_hosted.h"
#include "esp_hosted_api_types.h"
#include "esp_hosted_ota.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "c6_ota";

#define TARGET_PROJECT "network_adapter"
#define TARGET_VERSION "2.12.12"
#define TARGET_MAJOR   2
#define TARGET_MINOR   12
#define CHUNK_SIZE     1500
#define NVS_NS         "c6_ota"
#define NVS_KEY        "attempted"

extern const uint8_t fw_start[] asm("_binary_c6_app_bin_start");
extern const uint8_t fw_end[]   asm("_binary_c6_app_bin_end");

static void halt(const char *why)
{
    ESP_LOGW(TAG, "%s", why);
    ESP_LOGW(TAG, "Done. Flash the main firmware again: idf.py -C firmware -p <port> flash");
    for (;;) vTaskDelay(portMAX_DELAY);
}

static bool read_c6_version(esp_hosted_coprocessor_fwver_t *v)
{
    memset(v, 0, sizeof(*v));
    esp_err_t err = esp_hosted_get_coprocessor_fwversion(v);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "C6 did not report a version (%s): treating it as very old", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(TAG, "C6 firmware version: %" PRIu32 ".%" PRIu32 ".%" PRIu32, v->major1, v->minor1, v->patch1);
    return true;
}

static bool is_current(const esp_hosted_coprocessor_fwver_t *v)
{
    return v->major1 > TARGET_MAJOR || (v->major1 == TARGET_MAJOR && v->minor1 >= TARGET_MINOR);
}

/* Check the embedded image before sending a single byte to the C6. */
static bool validate_image(size_t len)
{
    const esp_image_header_t *hdr = (const esp_image_header_t *)fw_start;
    if (len < sizeof(*hdr) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t)) {
        ESP_LOGE(TAG, "embedded image too small (%u bytes)", (unsigned)len);
        return false;
    }
    if (hdr->magic != ESP_IMAGE_HEADER_MAGIC || hdr->chip_id != ESP_CHIP_ID_ESP32C6) {
        ESP_LOGE(TAG, "embedded image is not an ESP32-C6 app (magic 0x%02x, chip %d)",
                 hdr->magic, (int)hdr->chip_id);
        return false;
    }
    const esp_app_desc_t *desc = (const esp_app_desc_t *)
        (fw_start + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t));
    if (desc->magic_word != ESP_APP_DESC_MAGIC_WORD ||
        strncmp(desc->project_name, TARGET_PROJECT, sizeof(desc->project_name)) != 0 ||
        strncmp(desc->version, TARGET_VERSION, sizeof(desc->version)) != 0) {
        ESP_LOGE(TAG, "embedded image is not %s %s", TARGET_PROJECT, TARGET_VERSION);
        return false;
    }
    ESP_LOGI(TAG, "embedded image: %s %s, %u bytes, built with ESP-IDF %s",
             desc->project_name, desc->version, (unsigned)len, desc->idf_ver);
    return true;
}

static esp_err_t push_image(size_t len)
{
    esp_err_t err = esp_hosted_slave_ota_begin();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA begin failed: %s (C6 unchanged)", esp_err_to_name(err));
        return err;
    }
    static uint8_t chunk[CHUNK_SIZE];   /* the API takes a non-const pointer */
    int last_pct = -1;
    for (size_t off = 0; off < len; off += CHUNK_SIZE) {
        size_t n = len - off < CHUNK_SIZE ? len - off : CHUNK_SIZE;
        memcpy(chunk, fw_start + off, n);
        err = esp_hosted_slave_ota_write(chunk, (uint32_t)n);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "OTA write failed at %u/%u: %s (C6 keeps its old firmware)",
                     (unsigned)off, (unsigned)len, esp_err_to_name(err));
            return err;
        }
        int pct = (int)((off + n) * 100 / len);
        if (pct / 10 != last_pct / 10) {
            ESP_LOGI(TAG, "sent %3d%% (%u / %u bytes)", pct, (unsigned)(off + n), (unsigned)len);
            last_pct = pct;
        }
    }
    err = esp_hosted_slave_ota_end();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA end failed: %s (C6 rejected the image, keeps its old firmware)",
                 esp_err_to_name(err));
    }
    return err;
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    nvs_handle_t nvs;
    ESP_ERROR_CHECK(nvs_open(NVS_NS, NVS_READWRITE, &nvs));
    uint8_t attempted = 0;
    nvs_get_u8(nvs, NVS_KEY, &attempted);

    ESP_LOGI(TAG, "powering the ESP32-C6 and connecting over SDIO");
    ESP_ERROR_CHECK(bsp_feature_enable(BSP_FEATURE_WIFI, true));
    ESP_ERROR_CHECK(esp_hosted_init());
    ESP_ERROR_CHECK(esp_hosted_connect_to_slave());

    esp_hosted_coprocessor_fwver_t v;
    bool known = read_c6_version(&v);

    if (known && is_current(&v)) {
        nvs_erase_key(nvs, NVS_KEY);
        nvs_commit(nvs);
        halt(attempted ? "UPGRADE OK: the C6 now runs the new firmware."
                       : "Nothing to do: the C6 firmware is already 2.12 or newer.");
    }
    if (attempted) {
        nvs_erase_key(nvs, NVS_KEY);
        nvs_commit(nvs);
        halt("UPGRADE NOT CONFIRMED: an upgrade was sent but the C6 still reports an old "
             "version. Not retrying automatically; reset the Tab5 to try once more.");
    }

    size_t len = (size_t)(fw_end - fw_start);
    if (!validate_image(len)) {
        halt("Aborted before touching the C6.");
    }

    ESP_LOGW(TAG, "upgrading the C6 to %s: do not unplug or power off", TARGET_VERSION);
    nvs_set_u8(nvs, NVS_KEY, 1);
    nvs_commit(nvs);

    if (push_image(len) != ESP_OK) {
        nvs_erase_key(nvs, NVS_KEY);
        nvs_commit(nvs);
        halt("UPGRADE FAILED: see the error above. The C6 still runs its old firmware.");
    }

    /* "Activate" only exists from slave firmware 2.6; older ones switch on OTA end. */
    if (known && (v.major1 > 2 || (v.major1 == 2 && v.minor1 > 5))) {
        err = esp_hosted_slave_ota_activate();
        ESP_LOGI(TAG, "OTA activate: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "old C6 firmware: no activate step needed");
    }

    ESP_LOGW(TAG, "image sent; restarting so the C6 boots the new firmware");
    vTaskDelay(pdMS_TO_TICKS(2000));
    esp_restart();
}
