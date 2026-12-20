#include "setup/wifi_setup.h"
#include "hal/storage.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY_SSID "wifi_ssid"
#define KEY_PASS "wifi_pass"
#define JOIN_TIMEOUT_MS 20000
#define THREAD_STACK (16 * 1024)

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static wifi_setup_status_t s_st;
static bool s_busy;                     /* a scan or a join is running */
static char s_prev_ssid[33], s_prev_pass[65];   /* to go back to */

void wifi_setup_credentials(const char *fallback_ssid, const char *fallback_pass,
                            char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    char s[33] = "", p[65] = "";
    if (!hal_storage_get_str(KEY_SSID, s, sizeof(s)) || !s[0] || !hal_storage_get_str(KEY_PASS, p, sizeof(p))) {
        snprintf(s, sizeof(s), "%s", fallback_ssid ? fallback_ssid : "");
        snprintf(p, sizeof(p), "%s", fallback_pass ? fallback_pass : "");
    }
    snprintf(ssid, ssid_len, "%s", s);
    snprintf(pass, pass_len, "%s", p);
    pthread_mutex_lock(&s_lock);
    snprintf(s_prev_ssid, sizeof(s_prev_ssid), "%s", s);
    snprintf(s_prev_pass, sizeof(s_prev_pass), "%s", p);
    pthread_mutex_unlock(&s_lock);
}

static void set(wifi_setup_state_t state, const char *msg)
{
    pthread_mutex_lock(&s_lock);
    s_st.state = state;
    snprintf(s_st.message, sizeof(s_st.message), "%s", msg ? msg : "");
    pthread_mutex_unlock(&s_lock);
}

static bool spawn(void *(*fn)(void *), void *arg)
{
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    bool ok = pthread_create(&t, &attr, fn, arg) == 0;
    pthread_attr_destroy(&attr);
    return ok;
}

/* Only one scan or join at a time. */
static bool claim(wifi_setup_state_t state, const char *msg)
{
    pthread_mutex_lock(&s_lock);
    bool ok = !s_busy;
    if (ok) {
        s_busy = true;
        s_st.state = state;
        snprintf(s_st.message, sizeof(s_st.message), "%s", msg);
    }
    pthread_mutex_unlock(&s_lock);
    return ok;
}

static void release(void)
{
    pthread_mutex_lock(&s_lock);
    s_busy = false;
    pthread_mutex_unlock(&s_lock);
}

static void *scan_thread(void *arg)
{
    (void)arg;
    hal_wifi_ap_t *aps = calloc(WIFI_SETUP_APS_MAX, sizeof(*aps));
    int n = aps ? hal_wifi_scan(aps, WIFI_SETUP_APS_MAX) : -1;
    pthread_mutex_lock(&s_lock);
    if (n < 0) {
        s_st.state = WIFI_SETUP_FAILED;
        snprintf(s_st.message, sizeof(s_st.message), "Could not scan for networks: try again.");
        s_st.n_aps = 0;
    } else {
        s_st.state = WIFI_SETUP_SCANNED;
        s_st.message[0] = '\0';
        s_st.n_aps = n;
        memcpy(s_st.aps, aps, (size_t)n * sizeof(*aps));
    }
    s_busy = false;
    pthread_mutex_unlock(&s_lock);
    free(aps);
    return NULL;
}

bool wifi_setup_scan(void)
{
    if (!claim(WIFI_SETUP_SCANNING, "Looking for networks...")) return false;
    if (!spawn(scan_thread, NULL)) {
        release();
        set(WIFI_SETUP_FAILED, "Could not scan for networks.");
        return false;
    }
    return true;
}

typedef struct { char ssid[33]; char pass[65]; } join_t;

static void *join_thread(void *arg)
{
    join_t *j = arg;
    char msg[128];
    if (hal_wifi_connect(j->ssid, j->pass, JOIN_TIMEOUT_MS)) {
        hal_storage_set_str(KEY_SSID, j->ssid);
        hal_storage_set_str(KEY_PASS, j->pass);
        pthread_mutex_lock(&s_lock);
        snprintf(s_prev_ssid, sizeof(s_prev_ssid), "%s", j->ssid);
        snprintf(s_prev_pass, sizeof(s_prev_pass), "%s", j->pass);
        pthread_mutex_unlock(&s_lock);
        snprintf(msg, sizeof(msg), "Joined %s. The Tab5 will use it from now on.", j->ssid);
        set(WIFI_SETUP_JOINED, msg);
    } else {
        char ps[33], pp[65];
        pthread_mutex_lock(&s_lock);
        snprintf(ps, sizeof(ps), "%s", s_prev_ssid);
        snprintf(pp, sizeof(pp), "%s", s_prev_pass);
        pthread_mutex_unlock(&s_lock);
        bool back = ps[0] && strcmp(ps, j->ssid) != 0 && hal_wifi_connect(ps, pp, JOIN_TIMEOUT_MS);
        if (back) snprintf(msg, sizeof(msg), "Could not join %s (wrong password?). Back on %s.", j->ssid, ps);
        else snprintf(msg, sizeof(msg), "Could not join %s (wrong password?).", j->ssid);
        set(WIFI_SETUP_FAILED, msg);
    }
    memset(j, 0, sizeof(*j));                   /* the password */
    free(j);
    release();
    return NULL;
}

bool wifi_setup_join(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0] || strlen(ssid) > 32 || (pass && strlen(pass) > 64)) return false;
    join_t *j = calloc(1, sizeof(*j));
    if (!j) return false;
    snprintf(j->ssid, sizeof(j->ssid), "%s", ssid);
    snprintf(j->pass, sizeof(j->pass), "%s", pass ? pass : "");
    char msg[128];
    snprintf(msg, sizeof(msg), "Joining %s...", ssid);
    if (!claim(WIFI_SETUP_JOINING, msg)) {
        free(j);
        return false;
    }
    if (!spawn(join_thread, j)) {
        free(j);
        release();
        set(WIFI_SETUP_FAILED, "Could not start joining.");
        return false;
    }
    return true;
}

void wifi_setup_status(wifi_setup_status_t *st)
{
    pthread_mutex_lock(&s_lock);
    *st = s_st;
    pthread_mutex_unlock(&s_lock);
}
