// Firmware updates from this repository's GitHub releases.
//
// update_check asks GitHub for the latest release
// (GET /repos/<UPDATE_REPO>/releases/latest, no token) and compares
// its tag, "v0.7.0", with the running version; update_install downloads its
// lichess_tab5.bin through the OTA HAL. Both run on a background thread;
// update_status says how it is going.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* The repository whose releases are offered: menuconfig's TAB5_UPDATE_REPO
 * on the Tab5 (a fork sets its own, with its own release key). */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#define UPDATE_REPO CONFIG_TAB5_UPDATE_REPO
#else
#define UPDATE_REPO "vezzini/Lichess-Tab5"
#endif
#define UPDATE_RELEASE_URL "https://api.github.com/repos/" UPDATE_REPO "/releases/latest"
#define UPDATE_ASSET "lichess_tab5.bin"

typedef struct {
    char version[24];           /* "0.7.0", without the tag's "v" */
    char url[320];              /* the asset's browser_download_url */
    int size;                   /* bytes */
    char notes[480];            /* the release's text, cut */
} update_release_t;

/** Read a GitHub release. False if it is not one, is a draft or a
 *  pre-release, or has no UPDATE_ASSET. */
bool update_parse_release(const char *json, update_release_t *out);

/** Compare versions "1.2.3" (a leading "v" is allowed): <0, 0 or >0 like
 *  strcmp. A version that is not three numbers counts as older than any
 *  that is (a local build, say). */
int update_compare(const char *a, const char *b);

typedef enum {
    UPDATE_IDLE,
    UPDATE_CHECKING,
    UPDATE_UP_TO_DATE,          /* the latest release is not newer */
    UPDATE_AVAILABLE,           /* release: a newer one */
    UPDATE_INSTALLING,          /* percent */
    UPDATE_INSTALLED,           /* restart to use it */
    UPDATE_FAILED,              /* err */
} update_state_t;

typedef struct {
    update_state_t state;
    int percent;
    update_release_t release;
    char err[128];
} update_status_t;

/** Ask GitHub for the latest release. */
bool update_check(void);

/** Install the release that update_check found (state UPDATE_AVAILABLE). */
bool update_install(void);

void update_status(update_status_t *out);

/** Back to UPDATE_IDLE (the box was closed). An install going on is not
 *  stopped. */
void update_reset(void);

#ifdef __cplusplus
}
#endif
