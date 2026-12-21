// HAL: the running version and over-the-air updates.
// firmware -> esp_https_ota into the other app slot (hal_ota_esp.c);
// sim -> a pretend download (hal_platform_sim.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/** The running version, "0.6.0" (firmware/version.txt). */
const char *hal_app_version(void);

typedef void (*hal_ota_progress_cb)(int percent, void *user);

/** Download the firmware at `url` into the other app slot and make it the
 *  one to start next. Blocking: call it from a thread. The firmware refuses
 *  a file that is not this app, or whose signature it cannot verify.
 *  `progress` is called with 0..100 as it goes. False with a reason in
 *  `err` if it did not install. */
bool hal_ota_install(const char *url, hal_ota_progress_cb progress, void *user, char *err, size_t err_len);

/** Restart into the version just installed. */
void hal_ota_restart(void);

/** This version started and works: keep it. Until then, a reset after an
 *  update goes back to the version before (rollback). */
void hal_ota_mark_good(void);

#ifdef __cplusplus
}
#endif
