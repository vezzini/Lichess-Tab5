// Firmware implementation of hal/platform.h. Wi-Fi runs on the ESP32-C6 and is
// reached over SDIO through esp_hosted; esp_wifi_remote makes the usual
// esp_wifi_* calls work on the P4.
#include "hal/platform.h"
#include "bsp/esp-bsp.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "hal_wifi";

#define BIT_CONNECTED BIT0
#define BIT_FAILED    BIT1
#define BIT_LEFT      BIT2        /* disconnected (hal_wifi_connect waits for it to switch) */
#define JOIN_AUTH_FAILS 1         /* a join refused this often: wrong password, give up */
#define MAX_RETRIES   5           /* quick retries; then slower ones, for ever */
#define RETRY_MIN_MS  5000
#define RETRY_MAX_MS  60000

static EventGroupHandle_t s_events;
static int s_retries;
static bool s_started;   /* netif + driver initialised */
static bool s_running;   /* esp_wifi_start() done */
static char s_ip[16];    /* "192.168.1.23" while connected */
static char s_ssid[33];  /* the network asked for last */
static esp_timer_handle_t s_retry_timer;   /* the slow retries after a drop */
static int s_retry_ms;
static volatile bool s_associated;        /* on a network (an IP or not) */
static volatile bool s_switching;          /* leaving a network on purpose: no reconnect */
static bool s_joining;                     /* hal_wifi_connect waiting for its network */
static int s_auth_fails;

/* The reasons a network gives for refusing the password. */
static bool auth_refused(int reason)
{
    return reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason == WIFI_REASON_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_802_1X_AUTH_FAILED;
}

static void retry_now(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "trying to join again");
    esp_wifi_connect();
}

const char *hal_platform_name(void) { return "Tab5 (ESP32-P4)"; }

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        s_associated = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        s_associated = false;
        xEventGroupClearBits(s_events, BIT_CONNECTED);
        xEventGroupSetBits(s_events, BIT_LEFT);
        s_ip[0] = '\0';
        if (s_switching) {
            ESP_LOGI(TAG, "left the network (reason %d) to join another", d->reason);
            return;
        }
        if (s_joining && auth_refused(d->reason) && ++s_auth_fails >= JOIN_AUTH_FAILS) {
            ESP_LOGW(TAG, "the network refused the password (reason %d)", d->reason);
            s_joining = false;
            s_retries = MAX_RETRIES;                /* hal_wifi_connect gives up now */
        }
        if (s_retries++ < MAX_RETRIES) {
            ESP_LOGW(TAG, "disconnected (reason %d), retry %d", d->reason, s_retries);
            esp_wifi_connect();
        } else {
            /* hal_wifi_connect gives up; the Tab5 keeps trying, more and more slowly. */
            xEventGroupSetBits(s_events, BIT_FAILED);
            s_retry_ms = s_retry_ms ? s_retry_ms * 2 : RETRY_MIN_MS;
            if (s_retry_ms > RETRY_MAX_MS) s_retry_ms = RETRY_MAX_MS;
            ESP_LOGW(TAG, "not connected (reason %d): next try in %d s", d->reason, s_retry_ms / 1000);
            esp_timer_stop(s_retry_timer);
            esp_timer_start_once(s_retry_timer, (uint64_t)s_retry_ms * 1000);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ip = data;
        ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&ip->ip_info.ip));
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ip->ip_info.ip));
        s_joining = false;
        s_retries = 0;
        s_retry_ms = 0;
        esp_timer_stop(s_retry_timer);
        xEventGroupSetBits(s_events, BIT_CONNECTED);
    }
}

static bool wifi_start_once(void)
{
    if (s_started) return true;

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* Power the C6 (IO expander pin). esp_hosted then resets it over GPIO 15. */
    if (bsp_feature_enable(BSP_FEATURE_WIFI, true) != ESP_OK) {
        ESP_LOGE(TAG, "could not power the ESP32-C6");
        return false;
    }

    s_events = xEventGroupCreate();
    const esp_timer_create_args_t retry = { .callback = retry_now, .name = "wifi_retry" };
    ESP_ERROR_CHECK(esp_timer_create(&retry, &s_retry_timer));
    ESP_ERROR_CHECK(esp_netif_init());
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) ESP_ERROR_CHECK(err);
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init: %s (is the C6 answering over SDIO?)", esp_err_to_name(err));
        return false;
    }
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    s_started = true;
    return true;
}

bool hal_wifi_connect(const char *ssid, const char *password, int timeout_ms)
{
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid);
    if (!wifi_start_once()) return false;

    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, password, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;

    esp_timer_stop(s_retry_timer);
    if (s_running) {
        /* The driver ignores a connect while it is on a network: leave it
         * first (without the usual reconnect), then join the new one. Off
         * any network this only stops an attempt still running, and no
         * event comes for it: no long wait then. */
        s_switching = true;
        xEventGroupClearBits(s_events, BIT_LEFT);
        bool was_on = s_associated;
        if (esp_wifi_disconnect() == ESP_OK)
            xEventGroupWaitBits(s_events, BIT_LEFT, pdFALSE, pdFALSE, pdMS_TO_TICKS(was_on ? 3000 : 300));
        s_switching = false;
        esp_timer_stop(s_retry_timer);
    }
    s_retries = 0;
    s_retry_ms = 0;
    s_auth_fails = 0;
    s_joining = true;
    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_FAILED);
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_LOGI(TAG, "joining \"%s\"", ssid);
    if (!s_running) {
        ESP_ERROR_CHECK(esp_wifi_start());     /* the STA_START event calls esp_wifi_connect */
        s_running = true;
    } else {
        esp_wifi_connect();                    /* new credentials on an already started driver */
    }

    EventBits_t bits = xEventGroupWaitBits(s_events, BIT_CONNECTED | BIT_FAILED,
                                           pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    return (bits & BIT_CONNECTED) != 0;
}

bool hal_wifi_connected(void)
{
    return s_events && (xEventGroupGetBits(s_events) & BIT_CONNECTED);
}

bool hal_wifi_ssid(char *out, size_t len)
{
    if (!s_ssid[0]) return false;
    snprintf(out, len, "%s", s_ssid);
    return true;
}

static int by_signal(const void *a, const void *b)
{
    return ((const hal_wifi_ap_t *)b)->rssi - ((const hal_wifi_ap_t *)a)->rssi;
}

int hal_wifi_scan(hal_wifi_ap_t *out, int max)
{
    if (!wifi_start_once()) return -1;
    if (!s_running) {
        ESP_ERROR_CHECK(esp_wifi_start());
        s_running = true;
    }
    wifi_scan_config_t cfg = { 0 };
    esp_err_t err = esp_wifi_scan_start(&cfg, true);      /* blocks for the scan */
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan: %s", esp_err_to_name(err));
        return -1;
    }
    uint16_t n = 32;
    wifi_ap_record_t *recs = calloc(n, sizeof(*recs));
    if (!recs) return -1;
    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) n = 0;
    int count = 0;
    for (int i = 0; i < n; i++) {
        const char *name = (const char *)recs[i].ssid;
        if (!name[0]) continue;                             /* hidden */
        int k = 0;
        while (k < count && strcmp(out[k].ssid, name) != 0) k++;
        if (k < count) {                                    /* one entry per name: the strongest */
            if (recs[i].rssi > out[k].rssi) out[k].rssi = recs[i].rssi;
            continue;
        }
        if (count == max) continue;
        snprintf(out[count].ssid, sizeof(out[count].ssid), "%s", name);
        out[count].rssi = recs[i].rssi;
        out[count].secure = recs[i].authmode != WIFI_AUTH_OPEN;
        count++;
    }
    free(recs);
    qsort(out, (size_t)count, sizeof(out[0]), by_signal);
    ESP_LOGI(TAG, "scan: %d networks", count);
    return count;
}

bool hal_wifi_address(char *out, size_t len)
{
    if (!hal_wifi_connected() || !s_ip[0]) return false;
    snprintf(out, len, "%s", s_ip);
    return true;
}

uint32_t hal_random(void) { return esp_random(); }   /* hardware RNG (Wi-Fi is on) */

int hal_battery_percent(void) { return -1; }   /* PMIC readout comes in M6 */

uint64_t hal_time_ms(void) { return (uint64_t)(esp_timer_get_time() / 1000); }
