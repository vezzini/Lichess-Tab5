// Simulator implementation of hal/platform.h: the host PC is already online.
#include "hal/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

const char *hal_platform_name(void) { return "PC simulator (SDL2)"; }

/* The simulator uses the computer's network. With SIM_WIFI_FAKE set (the
 * tests) it pretends to see three networks; a password starting with "wrong" is wrong. */
static char s_ssid[33];

static bool fake_wifi(void) { return getenv("SIM_WIFI_FAKE") != NULL; }

bool hal_wifi_connect(const char *ssid, const char *password, int timeout_ms)
{
    (void)timeout_ms;
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid ? ssid : "");
    if (fake_wifi()) {
        usleep(200 * 1000);
        return !password || strncmp(password, "wrong", 5) != 0;
    }
    return true;
}

bool hal_wifi_ssid(char *out, size_t len)
{
    if (!s_ssid[0]) return false;
    snprintf(out, len, "%s", s_ssid);
    return true;
}

int hal_wifi_scan(hal_wifi_ap_t *out, int max)
{
    if (!fake_wifi()) return -1;
    static const hal_wifi_ap_t nets[] = {
        { "HomeNet", -48, true }, { "CafeOpen", -67, false }, { "Neighbour", -81, true },
    };
    usleep(300 * 1000);
    int n = 0;
    for (; n < 3 && n < max; n++) out[n] = nets[n];
    return n;
}

bool hal_wifi_connected(void) { return true; }

/* The setup page listens on localhost only (sim/hal_web_sim.c). */
bool hal_wifi_address(char *out, size_t len)
{
    snprintf(out, len, "localhost");
    return true;
}

uint32_t hal_random(void)
{
    uint32_t r = 0;
    if (getrandom(&r, sizeof(r), 0) != (ssize_t)sizeof(r)) r = (uint32_t)time(NULL) * 2654435761u;
    return r;
}
/* No battery in the sim; tests set SIM_BATTERY (percent) and SIM_ON_USB. */
void hal_power_init(void) {}

int hal_battery_percent(void)
{
    const char *v = getenv("SIM_BATTERY");
    return v && *v ? atoi(v) : -1;
}

bool hal_power_external(void)
{
    const char *v = getenv("SIM_ON_USB");
    return v && *v == '1';
}

static int s_power_offs;
bool hal_power_off(void) { s_power_offs++; return false; }   /* the sim cannot switch off */
int hal_power_sim_offs(void) { return s_power_offs; }

/* SIM_CRASH=<text> pretends the last start ended in a crash. */
bool hal_crash_last(char *out, size_t len)
{
    const char *c = getenv("SIM_CRASH");
    if (!c || !*c || !len) return false;
    snprintf(out, len, "%s", c);
    return true;
}

uint64_t hal_time_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
