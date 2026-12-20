// Wi-Fi from the screen: the network saved on the device (it wins over the
// build-time one), and a scan and a join that run off the UI thread.
//
// A join that fails goes back to the network the device was on, so a typo
// in a password does not leave it offline. The password is kept in the
// device's storage (NVS), not encrypted until M6.
#pragma once
#include "hal/platform.h"
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_SETUP_APS_MAX 16

/** The network to join at boot: the saved one, else `fallback_*` (from the
 *  build). Remembered as the one to go back to after a failed join. */
void wifi_setup_credentials(const char *fallback_ssid, const char *fallback_pass,
                            char *ssid, size_t ssid_len, char *pass, size_t pass_len);

typedef enum {
    WIFI_SETUP_IDLE,
    WIFI_SETUP_SCANNING,
    WIFI_SETUP_SCANNED,         /* aps[] filled (maybe none) */
    WIFI_SETUP_JOINING,
    WIFI_SETUP_JOINED,          /* and saved */
    WIFI_SETUP_FAILED,          /* see message */
} wifi_setup_state_t;

typedef struct {
    wifi_setup_state_t state;
    char message[128];
    hal_wifi_ap_t aps[WIFI_SETUP_APS_MAX];
    int n_aps;
} wifi_setup_status_t;

bool wifi_setup_scan(void);

/** Join `ssid` (password "" for an open network); saved once it works. */
bool wifi_setup_join(const char *ssid, const char *pass);

void wifi_setup_status(wifi_setup_status_t *st);

#ifdef __cplusplus
}
#endif
