#include "net/net_check.h"
#include "hal/http_client.h"
#include "hal/platform.h"
#include <stdio.h>
#include <string.h>

#define WIFI_TIMEOUT_MS 20000

bool net_check_run(const char *ssid, const char *password, char *summary, size_t len)
{
    if (ssid && ssid[0]) {
        if (!hal_wifi_connect(ssid, password ? password : "", WIFI_TIMEOUT_MS)) {
            snprintf(summary, len, "Wi-Fi: could not join \"%s\"", ssid);
            return false;
        }
    } else if (!hal_wifi_connected()) {
        snprintf(summary, len, "Wi-Fi: no SSID set (idf.py menuconfig > Lichess-Tab5)");
        return false;
    }

    char body[160];
    uint64_t t0 = hal_time_ms();
    int status = hal_http_request("GET", NET_CHECK_URL, NULL, NULL, NULL, body, sizeof(body));
    unsigned ms = (unsigned)(hal_time_ms() - t0);

    if (status < 0) {
        snprintf(summary, len, "Wi-Fi OK\nlichess.org: connection failed (%d)", status);
        return false;
    }
    snprintf(summary, len, "Wi-Fi OK\nlichess.org: HTTP %d in %u ms\n%s", status, ms, body);
    return status == 200;
}
