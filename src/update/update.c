#include "update/update.h"
#include "hal/http_client.h"
#include "hal/ota.h"
#include "cJSON.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#define THREAD_STACK (16 * 1024)        /* TLS handshakes need a big stack (mbedTLS) */
#else
#define THREAD_STACK (256 * 1024)       /* OpenSSL under libcurl needs more */
#endif
#define REPLY_MAX  32768                /* a release with its notes: a few KB */
#define TIMEOUT_MS 15000

static void copy(char *out, size_t len, const char *s)
{
    snprintf(out, len, "%s", s ? s : "");
}

bool update_parse_release(const char *json, update_release_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const char *tag = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "tag_name"));
    bool ok = tag && *tag && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "draft")) &&
              !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "prerelease"));
    if (ok) {
        copy(out->version, sizeof(out->version), tag[0] == 'v' || tag[0] == 'V' ? tag + 1 : tag);
        copy(out->notes, sizeof(out->notes),
             cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "body")));
        ok = false;
        const cJSON *a;
        cJSON_ArrayForEach(a, cJSON_GetObjectItemCaseSensitive(root, "assets")) {
            const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(a, "name"));
            const char *url = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(a, "browser_download_url"));
            const cJSON *size = cJSON_GetObjectItemCaseSensitive(a, "size");
            if (name && url && strcmp(name, UPDATE_ASSET) == 0 && strncmp(url, "https://", 8) == 0 &&
                strlen(url) < sizeof(out->url)) {
                copy(out->url, sizeof(out->url), url);
                out->size = cJSON_IsNumber(size) ? size->valueint : 0;
                ok = true;
                break;
            }
        }
    }
    cJSON_Delete(root);
    return ok;
}

/* "1.2.3" or "v1.2.3" into three numbers; false if it is not that. */
static bool parse_version(const char *s, long v[3])
{
    if (!s) return false;
    if (*s == 'v' || *s == 'V') s++;
    for (int i = 0; i < 3; i++) {
        if (!isdigit((unsigned char)*s)) return false;
        char *end;
        v[i] = strtol(s, &end, 10);
        s = end;
        if (i < 2 && *s++ != '.') return false;
    }
    return *s == '\0';
}

int update_compare(const char *a, const char *b)
{
    long va[3], vb[3];
    bool oka = parse_version(a, va), okb = parse_version(b, vb);
    if (!oka || !okb) return (int)oka - (int)okb;
    for (int i = 0; i < 3; i++)
        if (va[i] != vb[i]) return va[i] < vb[i] ? -1 : 1;
    return 0;
}

/* The state, shared with the thread. */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static update_status_t s_st;
static bool s_busy;                     /* a thread is running */

static void set_state(update_state_t st, const char *err)
{
    pthread_mutex_lock(&s_lock);
    s_st.state = st;
    copy(s_st.err, sizeof(s_st.err), err);
    if (st != UPDATE_INSTALLING) s_busy = false;
    pthread_mutex_unlock(&s_lock);
}

static void *check_thread(void *arg)
{
    (void)arg;
    char *reply = malloc(REPLY_MAX);
    update_release_t *rel = malloc(sizeof(*rel));
    if (!reply || !rel) {
        set_state(UPDATE_FAILED, "out of memory");
    } else {
        int status = hal_http_request("GET", UPDATE_RELEASE_URL, NULL, NULL, NULL, reply, REPLY_MAX, TIMEOUT_MS);
        if (status == 200 && update_parse_release(reply, rel)) {
            pthread_mutex_lock(&s_lock);
            s_st.release = *rel;
            pthread_mutex_unlock(&s_lock);
            set_state(update_compare(rel->version, hal_app_version()) > 0 ? UPDATE_AVAILABLE : UPDATE_UP_TO_DATE,
                      NULL);
        } else if (status == 404) {
            set_state(UPDATE_FAILED, "there is no release yet");
        } else if (status == 200) {
            set_state(UPDATE_FAILED, "the latest release has no firmware for the Tab5");
        } else if (status == 403 || status == 429) {
            set_state(UPDATE_FAILED, "GitHub: too many requests, try again in an hour");
        } else if (status < 0) {
            set_state(UPDATE_FAILED, "GitHub did not answer");
        } else {
            char err[64];
            snprintf(err, sizeof(err), "GitHub answered HTTP %d", status);
            set_state(UPDATE_FAILED, err);
        }
    }
    free(reply);
    free(rel);
    return NULL;
}

static void on_progress(int percent, void *user)
{
    (void)user;
    pthread_mutex_lock(&s_lock);
    s_st.percent = percent;
    pthread_mutex_unlock(&s_lock);
}

static void *install_thread(void *arg)
{
    char *url = arg;
    char err[128] = "";
    bool ok = hal_ota_install(url, on_progress, NULL, err, sizeof(err));
    set_state(ok ? UPDATE_INSTALLED : UPDATE_FAILED, ok ? NULL : err[0] ? err : "the update failed");
    free(url);
    return NULL;
}

static bool start(void *(*fn)(void *), void *arg, update_state_t st)
{
    pthread_mutex_lock(&s_lock);
    if (s_busy) {
        pthread_mutex_unlock(&s_lock);
        return false;
    }
    s_busy = true;
    s_st.state = st;
    s_st.percent = 0;
    s_st.err[0] = '\0';
    pthread_mutex_unlock(&s_lock);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, fn, arg) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) set_state(UPDATE_FAILED, "cannot start the update thread");
    return ok;
}

bool update_check(void)
{
    return start(check_thread, NULL, UPDATE_CHECKING);
}

bool update_install(void)
{
    pthread_mutex_lock(&s_lock);
    bool ready = s_st.state == UPDATE_AVAILABLE && !s_busy;
    char *url = ready ? strdup(s_st.release.url) : NULL;
    pthread_mutex_unlock(&s_lock);
    if (!url) return false;
    if (!start(install_thread, url, UPDATE_INSTALLING)) {
        free(url);
        return false;
    }
    return true;
}

void update_status(update_status_t *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s_st;
    pthread_mutex_unlock(&s_lock);
}

void update_reset(void)
{
    pthread_mutex_lock(&s_lock);
    if (!s_busy) {
        s_st.state = UPDATE_IDLE;
        s_st.err[0] = '\0';
    }
    pthread_mutex_unlock(&s_lock);
}
