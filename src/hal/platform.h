// HAL: Wi-Fi, battery, time. firmware -> esp_wifi_remote via ESP32-C6, PMIC ; sim -> stubs
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

const char *hal_platform_name(void);
/** Join `ssid`; false if not joined within `timeout_ms`. Either way the
 *  device keeps (re)joining in the background after a failure or a drop:
 *  hal_wifi_connected tells when it is back. */
bool hal_wifi_connect(const char *ssid, const char *password, int timeout_ms);
bool hal_wifi_connected(void);

typedef struct {
    char ssid[33];
    int  rssi;          /* dBm: -50 strong, -80 weak */
    bool secure;        /* needs a password */
} hal_wifi_ap_t;

/** Blocking (a few seconds): the networks in reach, strongest first, each
 *  name once. -1 if this platform cannot scan (the sim). */
int hal_wifi_scan(hal_wifi_ap_t *out, int max);

/** The network joined (or being joined) last; false if none. */
bool hal_wifi_ssid(char *out, size_t len);
/** The address others on the network reach this device at ("192.168.1.23";
 *  "localhost" in the sim). False if not connected. */
bool hal_wifi_address(char *out, size_t len);
/** A random number from the platform's secure source (esp_random, getrandom). */
uint32_t hal_random(void);
int  hal_battery_percent(void);       /* -1 if unknown / on USB only */
uint64_t hal_time_ms(void);           /* monotonic */

#ifdef __cplusplus
}
#endif
