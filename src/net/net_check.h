// M0 connectivity check: join Wi-Fi, then one HTTPS GET to lichess.org.
// Platform-independent: uses only hal/platform.h and hal/http_client.h.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define NET_CHECK_URL "https://lichess.org/api/status"

/** Blocking. Writes a short human-readable result (for the UI and the log)
 *  into `summary`. Returns true if lichess.org answered with HTTP 200.
 *  `ssid` may be NULL or empty on platforms that are always online (sim). */
bool net_check_run(const char *ssid, const char *password, char *summary, size_t len);

/** Blocking. Sign in to lichess with the token (lichess/lichess.h) and append
 *  a line to `summary`: "Signed in as <name>", or why not. True if signed in. */
bool net_check_sign_in(char *summary, size_t len);

#ifdef __cplusplus
}
#endif
