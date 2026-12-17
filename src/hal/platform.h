// HAL: Wi-Fi, battery, time. firmware -> esp_wifi_remote via ESP32-C6, PMIC ; sim -> stubs
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

const char *hal_platform_name(void);
bool hal_wifi_connect(const char *ssid, const char *password, int timeout_ms);
bool hal_wifi_connected(void);
int  hal_battery_percent(void);       /* -1 if unknown / on USB only */
uint64_t hal_time_ms(void);           /* monotonic */

#ifdef __cplusplus
}
#endif
