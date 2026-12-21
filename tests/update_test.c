// Firmware updates: reading a GitHub release, comparing versions, and the
// check and install over the fake HTTP and the sim's pretend OTA.
#include "fake_http.h"
#include "hal/ota.h"
#include "update/update.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

/* A release as GitHub's API gives it, cut down. */
#define RELEASE(tag, extra, assets) \
    "{\"url\":\"https://api.github.com/repos/vezzini/Lichess-Tab5/releases/1\",\"tag_name\":\"" tag "\"," \
    "\"name\":\"Lichess-Tab5 " tag "\"," extra "," \
    "\"body\":\"Faster hints.\\nA new board.\",\"assets\":[" assets "]}"
#define NORMAL "\"draft\":false,\"prerelease\":false"
#define ASSET(name) \
    "{\"name\":\"" name "\",\"size\":2380864,\"content_type\":\"application/octet-stream\"," \
    "\"browser_download_url\":\"https://github.com/vezzini/Lichess-Tab5/releases/download/v0.7.0/" name "\"}"

static void test_parse(void)
{
    update_release_t r;
    CHECK(update_parse_release(RELEASE("v0.7.0", NORMAL, ASSET("notes.txt") "," ASSET("lichess_tab5.bin")), &r));
    CHECK(strcmp(r.version, "0.7.0") == 0);
    CHECK(strcmp(r.url, "https://github.com/vezzini/Lichess-Tab5/releases/download/v0.7.0/lichess_tab5.bin") == 0);
    CHECK(r.size == 2380864);
    CHECK(strcmp(r.notes, "Faster hints.\nA new board.") == 0);

    CHECK(!update_parse_release(RELEASE("v0.7.0", NORMAL, ASSET("other.bin")), &r));      /* no firmware */
    CHECK(!update_parse_release(RELEASE("v0.7.0", "\"draft\":true,\"prerelease\":false", ASSET("lichess_tab5.bin")), &r));
    CHECK(!update_parse_release(RELEASE("v0.7.0", "\"draft\":false,\"prerelease\":true", ASSET("lichess_tab5.bin")), &r));
    CHECK(!update_parse_release("{\"message\":\"Not Found\"}", &r));
    CHECK(!update_parse_release("not json", &r));
}

static void test_compare(void)
{
    CHECK(update_compare("0.7.0", "0.6.0") > 0);
    CHECK(update_compare("v0.6.0", "0.6.0") == 0);
    CHECK(update_compare("0.6.10", "0.6.9") > 0);              /* numbers, not text */
    CHECK(update_compare("1.0.0", "0.99.99") > 0);
    CHECK(update_compare("0.6.0", "0.6.1") < 0);
    CHECK(update_compare("0.6.0", "b731396-dirty") > 0);       /* a local build is older */
    CHECK(update_compare("b731396", "0.6.0") < 0);
    CHECK(update_compare("0.6", "0.6.0") < 0);
    CHECK(update_compare("0.6.0-rc1", "0.6.0") < 0);
}

static update_state_t wait_done(void)
{
    update_status_t st;
    for (int i = 0; i < 300; i++) {
        update_status(&st);
        if (st.state != UPDATE_CHECKING && st.state != UPDATE_INSTALLING) return st.state;
        usleep(10 * 1000);
    }
    return st.state;
}

static void test_check_and_install(void)
{
    update_status_t st;
    setenv("SIM_VERSION", "0.6.0", 1);

    fake_http_reset();
    fake_http_reply_for("/releases/latest", 200, RELEASE("v0.7.0", NORMAL, ASSET("lichess_tab5.bin")));
    CHECK(update_check());
    CHECK(wait_done() == UPDATE_AVAILABLE);
    CHECK(fake_http_find("api.github.com/repos/vezzini/Lichess-Tab5/releases/latest") != NULL);
    update_status(&st);
    CHECK(strcmp(st.release.version, "0.7.0") == 0);

    CHECK(update_install());
    CHECK(wait_done() == UPDATE_INSTALLED);
    update_status(&st);
    CHECK(st.percent == 100);
    CHECK(!update_install());                                  /* only once */

    update_reset();
    fake_http_reset();
    fake_http_reply_for("/releases/latest", 200, RELEASE("v0.6.0", NORMAL, ASSET("lichess_tab5.bin")));
    CHECK(update_check());
    CHECK(wait_done() == UPDATE_UP_TO_DATE);

    fake_http_reset();
    fake_http_reply_for("/releases/latest", 404, "{\"message\":\"Not Found\"}");
    CHECK(update_check());
    CHECK(wait_done() == UPDATE_FAILED);
    update_status(&st);
    CHECK(strcmp(st.err, "there is no release yet") == 0);

    fake_http_reset();                                         /* a broken download */
    fake_http_reply_for("/releases/latest", 200, RELEASE("v0.7.0", NORMAL, ASSET("lichess_tab5.bin")));
    CHECK(update_check());
    CHECK(wait_done() == UPDATE_AVAILABLE);
    setenv("SIM_OTA_FAIL", "the download broke off", 1);
    CHECK(update_install());
    CHECK(wait_done() == UPDATE_FAILED);
    update_status(&st);
    CHECK(strcmp(st.err, "the download broke off") == 0);
    unsetenv("SIM_OTA_FAIL");
    unsetenv("SIM_VERSION");
}

int main(void)
{
    test_parse();
    test_compare();
    test_check_and_install();
    CHECK(strcmp(hal_app_version(), APP_VERSION) == 0);         /* firmware/version.txt */
    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all update tests passed\n");
    return 0;
}
