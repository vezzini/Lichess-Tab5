#include "setup/token_setup.h"
#include "hal/platform.h"
#include "hal/storage.h"
#include "hal/web_server.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY       "token"
#define TOKEN_MAX 600

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static token_setup_status_t s_st;
static int s_wrong;
static bool s_server;
static char s_pending[TOKEN_MAX];       /* accepted, not yet applied ("" none) */
static bool s_have_pending;

/* ---- start-up and sign-out ---------------------------------------------- */

bool token_setup_load(const char *fallback)
{
    char *saved = malloc(TOKEN_MAX);
    bool have = saved && hal_storage_get_str(KEY, saved, TOKEN_MAX);
    lichess_set_token(have ? saved : fallback);
    if (saved) {
        memset(saved, 0, TOKEN_MAX);
        free(saved);
    }
    return have;
}

void token_setup_sign_out(void)
{
    hal_storage_set_str(KEY, "");
    lichess_use_token("", NULL);
}

/* ---- the page ----------------------------------------------------------- */

static void url_decode(const char *in, size_t n, char *out, size_t len)
{
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < len; i++) {
        if (in[i] == '+') {
            out[o++] = ' ';
        } else if (in[i] == '%' && i + 2 < n && isxdigit((unsigned char)in[i + 1]) &&
                   isxdigit((unsigned char)in[i + 2])) {
            char hex[3] = { in[i + 1], in[i + 2], 0 };
            out[o++] = (char)strtol(hex, NULL, 16);
            i += 2;
        } else {
            out[o++] = in[i];
        }
    }
    out[o] = '\0';
}

/* The value of `name` in an application/x-www-form-urlencoded body. */
static bool form_field(const char *body, const char *name, char *out, size_t len)
{
    size_t nl = strlen(name);
    for (const char *p = body; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL) {
        if (strncmp(p, name, nl) == 0 && p[nl] == '=') {
            const char *v = p + nl + 1;
            url_decode(v, strcspn(v, "&"), out, len);
            return true;
        }
    }
    out[0] = '\0';
    return false;
}

static void trim(char *s)
{
    char *a = s;
    while (*a && isspace((unsigned char)*a)) a++;
    memmove(s, a, strlen(a) + 1);
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

/* lichess tokens: "lip_" and letters/digits; allow the URL-safe set. */
static bool token_looks_right(const char *t)
{
    size_t n = strlen(t);
    if (n < 8 || n > 512) return false;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)t[i]) && t[i] != '_' && t[i] != '-') return false;
    return true;
}

static bool same_code(const char *a, const char *b)
{
    size_t na = strlen(a), nb = strlen(b);
    unsigned diff = (unsigned)(na ^ nb);
    for (size_t i = 0; i < na && i < nb; i++) diff |= (unsigned)(a[i] ^ b[i]);
    return diff == 0 && na > 0;
}

static void html_escape(const char *in, char *out, size_t len)
{
    size_t o = 0;
    for (; *in && o + 7 < len; in++) {
        const char *e = *in == '<' ? "&lt;" : *in == '>' ? "&gt;" : *in == '&' ? "&amp;" :
                        *in == '"' ? "&quot;" : NULL;
        if (e) { strcpy(out + o, e); o += strlen(e); }
        else out[o++] = *in;
    }
    out[o] = '\0';
}

/* The token form with both scopes ticked. It needs a login: a logged-out
 * browser is sent to sign up, so the login link brings it back here after. */
#define CREATE_URL "https://lichess.org/account/oauth/token/create?scopes[]=board:play&amp;" \
                   "scopes[]=challenge:write&amp;description=Lichess-Tab5"
#define LOGIN_URL  "https://lichess.org/login?referrer=%2Faccount%2Foauth%2Ftoken%2Fcreate%3F" \
                   "scopes%5B%5D%3Dboard%3Aplay%26scopes%5B%5D%3Dchallenge%3Awrite%26description%3DLichess-Tab5"
/* The same address as text (no &amp;), to copy into the address bar. */
#define CREATE_TEXT "https://lichess.org/account/oauth/token/create?scopes[]=board:play&" \
                    "scopes[]=challenge:write&description=Lichess-Tab5"

/* `code`: the code from the QR link, put in the form for the user ("" none). */
static int page(char *out, size_t len, int status, const char *notice, bool error, bool form, const char *code)
{
    char esc[256], code_field[200];
    if (code && code[0])
        snprintf(code_field, sizeof(code_field), "<input type=\"hidden\" name=\"code\" value=\"%.6s\">"
                 "<p class=\"ok\">Code from the QR code: &#10003;</p>", code);
    else
        snprintf(code_field, sizeof(code_field), "<label>Code on the Tab5<input name=\"code\" inputmode=\"numeric\" "
                 "maxlength=\"6\" required></label>");
    html_escape(notice ? notice : "", esc, sizeof(esc));
    snprintf(out, len,
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
        "<title>Lichess-Tab5 setup</title><style>"
        "body{font-family:sans-serif;background:#161512;color:#bababa;max-width:34em;margin:2em auto;padding:0 1em}"
        "h1{font-weight:normal}a{color:#629924}label{display:block;margin-top:1em}"
        "input{width:100%%;box-sizing:border-box;padding:.6em;font-size:1em;background:#262421;color:#ddd;"
        "border:1px solid #444;border-radius:4px}"
        "button{margin-top:1.2em;padding:.7em 1.6em;font-size:1em;background:#629924;color:#fff;border:0;border-radius:4px}"
        ".note{padding:.8em;border-radius:4px;background:#262421}.err{color:#e66}.ok{color:#8c4}"
        "</style></head><body><h1>Lichess-Tab5: lichess token</h1>"
        "%s%s%s%s%s"
        "%s%s%s"
        "</body></html>",
        esc[0] ? "<p class=\"note " : "", esc[0] ? (error ? "err" : "ok") : "", esc[0] ? "\">" : "", esc,
        esc[0] ? "</p>" : "",
        form ?
        "<p>1. Create a personal token on lichess with the scopes <i>board:play</i> and <i>challenge:write</i> "
        "(the links tick them) and copy it:</p><ul>"
        "<li><a href=\"" LOGIN_URL "\" target=\"_blank\" rel=\"noopener\">Log in to lichess</a>; it then opens "
        "the token form,</li>"
        "<li>or, if this browser is logged in already, <a href=\"" CREATE_URL "\" target=\"_blank\" "
        "rel=\"noopener\">create the token</a>.</li></ul>"
        "<p class=\"note\"><small>On a phone with the lichess app, lichess.org links open in the app, which "
        "cannot create tokens. Either stop the app from opening links (Android: Settings &rarr; Apps &rarr; "
        "lichess &rarr; Open by default &rarr; off), or create the token on a computer and open this page there. "
        "The token form's address, to copy:</small>"
        "<input readonly value=\"" CREATE_TEXT "\" onclick=\"this.select()\"></p>"
        "<p>2. Come back to this page and paste it here.</p>"
        "<form method=\"post\" action=\"/token\" autocomplete=\"off\">" : "",
        form ? code_field : "",
        form ?
        "<label>lichess token<input name=\"token\" type=\"password\" required></label>"
        "<button type=\"submit\">Save</button></form>"
        "<p><small>The Tab5 checks the token with lichess before saving it. It is sent over your local "
        "network without encryption.</small></p>" : "");
    return status;
}

int token_setup_handle(const char *method, const char *path, const char *body,
                       char *out, size_t out_len, const char **content_type, void *user)
{
    (void)user;
    *content_type = "text/html; charset=utf-8";
    pthread_mutex_lock(&s_lock);
    token_setup_state_t state = s_st.state;
    char code[sizeof(s_st.code)];
    snprintf(code, sizeof(code), "%s", s_st.code);
    pthread_mutex_unlock(&s_lock);

    if (state == TOKEN_SETUP_OFF) return page(out, out_len, 503, "The setup is closed on the Tab5.", true, false, NULL);
    if (state == TOKEN_SETUP_LOCKED)
        return page(out, out_len, 429, "Too many wrong codes. Close the lichess account box on the Tab5 and open it again.",
                    true, false, NULL);
    bool post = strcmp(method, "POST") == 0;
    if (!post && strcmp(path, "/") == 0) return page(out, out_len, 200, NULL, false, true, NULL);
    if (!post && strncmp(path, "/s/", 3) == 0) {                /* the QR link: /s/<code> */
        if (same_code(path + 3, code)) return page(out, out_len, 200, NULL, false, true, code);
        pthread_mutex_lock(&s_lock);
        bool locked = ++s_wrong >= TOKEN_SETUP_MAX_TRIES;
        if (locked) s_st.state = TOKEN_SETUP_LOCKED;
        pthread_mutex_unlock(&s_lock);
        if (locked) return page(out, out_len, 429, "Too many wrong codes. Close the lichess account box on the Tab5 "
                                "and open it again.", true, false, NULL);
        return page(out, out_len, 403, "This link is from an older code: enter the 6 digits the Tab5 shows.",
                    true, true, NULL);
    }
    if (!post || strcmp(path, "/token") != 0) return page(out, out_len, 404, "Not found.", true, false, NULL);
    if (state == TOKEN_SETUP_CHECKING) return page(out, out_len, 409, "Already checking a token: wait a moment.", true, true, NULL);

    char given[16];
    form_field(body, "code", given, sizeof(given));
    trim(given);
    if (!same_code(given, code)) {
        pthread_mutex_lock(&s_lock);
        bool locked = ++s_wrong >= TOKEN_SETUP_MAX_TRIES;
        if (locked) s_st.state = TOKEN_SETUP_LOCKED;
        pthread_mutex_unlock(&s_lock);
        if (locked) return page(out, out_len, 429, "Too many wrong codes. Close the lichess account box on the Tab5 "
                                "and open it again.", true, false, NULL);
        return page(out, out_len, 403, "Wrong code: enter the 6 digits the Tab5 shows.", true, true, NULL);
    }

    char *token = malloc(TOKEN_MAX);
    if (!token) return page(out, out_len, 500, "Out of memory.", true, true, NULL);
    form_field(body, "token", token, TOKEN_MAX);
    trim(token);
    int status;
    if (!token_looks_right(token)) {
        status = page(out, out_len, 400, "That does not look like a lichess token (it starts with lip_).", true, true, NULL);
    } else {
        pthread_mutex_lock(&s_lock);
        s_st.state = TOKEN_SETUP_CHECKING;
        pthread_mutex_unlock(&s_lock);
        lichess_account_t acc;
        char err[128] = "";
        bool ok = lichess_check_token(token, &acc, err, sizeof(err));
        if (ok && !hal_storage_set_str(KEY, token)) {
            ok = false;
            snprintf(err, sizeof(err), "could not save the token on the Tab5");
        }
        pthread_mutex_lock(&s_lock);
        if (s_st.state == TOKEN_SETUP_CHECKING) {          /* not closed meanwhile */
            if (ok) {
                s_st.state = TOKEN_SETUP_DONE;
                s_st.account = acc;
                s_st.message[0] = '\0';
                snprintf(s_pending, sizeof(s_pending), "%s", token);
                s_have_pending = true;
            } else {
                s_st.state = TOKEN_SETUP_FAILED;
                snprintf(s_st.message, sizeof(s_st.message), "%s", err);
            }
        }
        pthread_mutex_unlock(&s_lock);
        char msg[160];
        if (ok) {
            snprintf(msg, sizeof(msg), "Signed in as %s. The token is saved on the Tab5; you can close this page.",
                     acc.username);
            status = page(out, out_len, 200, msg, false, false, NULL);
        } else {
            snprintf(msg, sizeof(msg), "Not saved: %s.", err);
            status = page(out, out_len, 400, msg, true, true, NULL);
        }
    }
    memset(token, 0, TOKEN_MAX);
    free(token);
    return status;
}

/* ---- opening and closing ------------------------------------------------ */

bool token_setup_open(void)
{
    token_setup_close();
    char addr[40];
    pthread_mutex_lock(&s_lock);
    memset(&s_st, 0, sizeof(s_st));
    s_wrong = 0;
    if (!hal_wifi_address(addr, sizeof(addr))) {
        snprintf(s_st.message, sizeof(s_st.message), "No network: the setup page needs Wi-Fi.");
        pthread_mutex_unlock(&s_lock);
        return false;
    }
    snprintf(s_st.code, sizeof(s_st.code), "%06u", (unsigned)(hal_random() % 1000000u));
    s_st.state = TOKEN_SETUP_WAITING;
    pthread_mutex_unlock(&s_lock);

    int port = hal_web_start(token_setup_handle, NULL);
    pthread_mutex_lock(&s_lock);
    if (port < 0) {
        s_st.state = TOKEN_SETUP_OFF;
        snprintf(s_st.message, sizeof(s_st.message), "Could not start the setup page.");
    } else {
        s_server = true;
        if (port == 80) snprintf(s_st.url, sizeof(s_st.url), "http://%s/", addr);
        else snprintf(s_st.url, sizeof(s_st.url), "http://%s:%d/", addr, port);
        snprintf(s_st.qr_url, sizeof(s_st.qr_url), "%ss/%s", s_st.url, s_st.code);
    }
    bool ok = port >= 0;
    pthread_mutex_unlock(&s_lock);
    return ok;
}

void token_setup_close(void)
{
    pthread_mutex_lock(&s_lock);
    bool server = s_server;
    s_server = false;
    s_st.state = TOKEN_SETUP_OFF;
    s_st.code[0] = '\0';
    pthread_mutex_unlock(&s_lock);
    if (server) hal_web_stop();
}

void token_setup_status(token_setup_status_t *st)
{
    pthread_mutex_lock(&s_lock);
    *st = s_st;
    pthread_mutex_unlock(&s_lock);
}

bool token_setup_apply(lichess_account_t *acc)
{
    pthread_mutex_lock(&s_lock);
    bool have = s_have_pending;
    if (have) {
        lichess_use_token(s_pending, &s_st.account);
        *acc = s_st.account;
        memset(s_pending, 0, sizeof(s_pending));
        s_have_pending = false;
    }
    pthread_mutex_unlock(&s_lock);
    return have;
}
