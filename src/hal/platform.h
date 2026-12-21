// HAL: Wi-Fi, battery and power, time. firmware -> esp_wifi_remote via ESP32-C6, charger + INA226 ; sim -> stubs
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
/** The power side (firmware: battery charging on, the battery monitor). */
void hal_power_init(void);
int  hal_battery_percent(void);       /* charge left 0..100; -1 if unknown (no battery, the sim) */
/** On USB power (the battery charges). */
bool hal_power_external(void);
/** Switch the device off. Returns only if it cannot (on USB power, the sim). */
bool hal_power_off(void);
uint64_t hal_time_ms(void);           /* monotonic */
/** After a start that followed a crash (a panic, a watchdog, a brown-out): a
 *  one-line summary, and true. The details are in crash.log in the files. */
bool hal_crash_last(char *out, size_t len);

#ifdef __cplusplus
}
#endif
