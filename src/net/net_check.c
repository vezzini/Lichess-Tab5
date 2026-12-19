#include "net/net_check.h"
#include "hal/http_client.h"
#include "hal/platform.h"
#include "lichess/lichess.h"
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
    int status = hal_http_request("GET", NET_CHECK_URL, NULL, NULL, NULL, body, sizeof(body), 15000);
    unsigned ms = (unsigned)(hal_time_ms() - t0);

    if (status < 0) {
        snprintf(summary, len, "lichess.org: connection failed (%d)", status);
        return false;
    }
    /* Raw reply goes to the console only: /api/status is lichess's legacy mobile-app
     * endpoint and always says "mustUpgrade": true, which is irrelevant here. */
    printf("net_check: GET %s -> HTTP %d in %u ms: %s\n", NET_CHECK_URL, status, ms, body);
    if (status == 200) {
        snprintf(summary, len, "lichess.org reachable (%u ms)", ms);
        return true;
    }
    snprintf(summary, len, "lichess.org: unexpected HTTP %d", status);
    return false;
}

bool net_check_sign_in(char *summary, size_t len)
{
    lichess_account_t acc;
    char line[96];
    bool ok = lichess_sign_in(&acc, line, sizeof(line));
    if (ok) snprintf(line, sizeof(line), "Signed in as %s", acc.username);
    if (line[0] >= 'a' && line[0] <= 'z') line[0] = (char)(line[0] - 'a' + 'A');   /* starts a line */
    printf("net_check: lichess sign-in: %s\n", line);
    size_t used = strlen(summary);
    if (used < len) snprintf(summary + used, len - used, "\n%s", line);
    return ok;
}
