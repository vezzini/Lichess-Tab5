// Simulator implementation of hal/platform.h: the host PC is already online.
#include "hal/platform.h"
#include <time.h>

const char *hal_platform_name(void) { return "PC simulator (SDL2)"; }

bool hal_wifi_connect(const char *ssid, const char *password, int timeout_ms)
{
    (void)ssid; (void)password; (void)timeout_ms;
    return true;
}

bool hal_wifi_connected(void) { return true; }
int hal_battery_percent(void) { return -1; }

uint64_t hal_time_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
