// Tests for src/setup/token_setup.c: the page's answers, the code and its
// lock, checking and saving the token (lichess answers through
// tests/fake_http.c), loading it at start-up, and one request through the
// simulator's real web server. The token below is made up.
#include "fake_http.h"
#include "hal/storage.h"
#include "setup/token_setup.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

#define TOKEN "lip_FakeToken0123456789"
#define PORT  18471

static char g_out[8192];
static const char *g_type;

static int get(const char *path) { return token_setup_handle("GET", path, "", g_out, sizeof(g_out), &g_type, NULL); }
static int post(const char *body) { return token_setup_handle("POST", "/token", body, g_out, sizeof(g_out), &g_type, NULL); }
static bool page_has(const char *s) { return strstr(g_out, s) != NULL; }

static const char *code(void)
{
    static token_setup_status_t st;
    token_setup_status(&st);
    return st.code;
}
static token_setup_state_t state(void)
{
    token_setup_status_t st;
    token_setup_status(&st);
    return st.state;
}
static void lichess_says_ok(void)
{
    fake_http_reply(200, "{\"" TOKEN "\":{\"scopes\":\"board:play,challenge:write\",\"userId\":\"tab5tester\"}}");
    fake_http_reply(200, "{\"id\":\"tab5tester\",\"username\":\"Tab5Tester\"}");
}

static void test_load(void)
{
    hal_storage_erase("token");
    CHECK(!token_setup_load("lip_BuildTimeToken"));     /* nothing saved: the fallback */
    CHECK(strcmp(lichess_token(), "lip_BuildTimeToken") == 0);
    CHECK(hal_storage_set_str("token", "lip_SavedToken"));
    CHECK(token_setup_load("lip_BuildTimeToken"));
    CHECK(strcmp(lichess_token(), "lip_SavedToken") == 0);
    token_setup_sign_out();                             /* saves "": stays signed out */
    CHECK(token_setup_load("lip_BuildTimeToken"));
    CHECK(!lichess_has_token() && lichess_account() == NULL);
}

static void test_closed(void)
{
    CHECK(get("/") == 503 && !page_has("<form"));
    CHECK(post("code=000000&token=" TOKEN) == 503);
}

static void test_page(void)
{
    CHECK(token_setup_open());
    token_setup_status_t st;
    token_setup_status(&st);
    CHECK(st.state == TOKEN_SETUP_WAITING);
    char url[64];
    snprintf(url, sizeof(url), "http://localhost:%d/", PORT);
    CHECK(strcmp(st.url, url) == 0);
    CHECK(strlen(st.code) == 6 && strspn(st.code, "0123456789") == 6);

    CHECK(get("/") == 200);
    CHECK(strncmp(g_type, "text/html", 9) == 0);
    CHECK(page_has("<form method=\"post\" action=\"/token\""));
    CHECK(page_has("scopes[]=board:play&amp;scopes[]=challenge:write"));
    CHECK(page_has("https://lichess.org/login?referrer=%2Faccount%2Foauth%2Ftoken%2Fcreate%3Fscopes%5B%5D%3D"
                   "board%3Aplay%26scopes%5B%5D%3Dchallenge%3Awrite%26description%3DLichess-Tab5\""));
    char qr[80];
    snprintf(qr, sizeof(qr), "http://localhost:%d/s/%s", PORT, st.code);
    CHECK(strcmp(st.qr_url, qr) == 0);
    char path[16];
    snprintf(path, sizeof(path), "/s/%s", st.code);
    CHECK(get(path) == 200);                            /* the QR link: the code is filled in */
    char field[64];
    snprintf(field, sizeof(field), "name=\"code\" value=\"%s\"", st.code);
    CHECK(page_has(field) && page_has("type=\"hidden\"") && page_has("Code from the QR code"));
    CHECK(get("/") == 200 && !page_has("type=\"hidden\""));   /* without the link: typed in */

    CHECK(get("/favicon.ico") == 404);
    CHECK(get("/token") == 404);                        /* the form posts */
}

static void test_wrong_codes(void)
{
    char body[96];
    snprintf(body, sizeof(body), "code=%s&token=" TOKEN, strcmp(code(), "000000") ? "000000" : "111111");
    fake_http_reset();
    for (int i = 2; i < TOKEN_SETUP_MAX_TRIES; i++) {
        CHECK(post(body) == 403);
        CHECK(page_has("Wrong code") && page_has("<form"));
    }
    CHECK(get("/s/999999") == 403 || strcmp(code(), "999999") == 0);   /* a stale QR link counts too */
    CHECK(page_has("older code") && !page_has("value=\"999999\""));
    CHECK(post(body) == 429 && page_has("Too many wrong codes") && !page_has("<form"));
    CHECK(state() == TOKEN_SETUP_LOCKED);
    char right[96];
    snprintf(right, sizeof(right), "code=%s&token=" TOKEN, code());
    CHECK(post(right) == 429);                          /* even the right code now */
    CHECK(get("/") == 429);
    CHECK(fake_http_count() == 0);                      /* lichess was never asked */

    CHECK(token_setup_open());                          /* reopening: a new code, tries reset */
    CHECK(state() == TOKEN_SETUP_WAITING);
}

static void test_bad_token(void)
{
    char body[96];
    fake_http_reset();
    snprintf(body, sizeof(body), "code=%s&token=not+a+token", code());
    CHECK(post(body) == 400 && page_has("does not look like a lichess token"));
    snprintf(body, sizeof(body), "code=%s&token=", code());
    CHECK(post(body) == 400);
    CHECK(fake_http_count() == 0);

    /* lichess does not know it. */
    snprintf(body, sizeof(body), "code=%s&token=" TOKEN, code());
    fake_http_reply(200, "{\"" TOKEN "\":null}");
    CHECK(post(body) == 400);
    CHECK(page_has("Not saved: lichess token not valid (expired or revoked?)."));
    CHECK(page_has("<form") && !page_has(TOKEN));
    CHECK(state() == TOKEN_SETUP_FAILED);
    char saved[64];
    CHECK(hal_storage_get_str("token", saved, sizeof(saved)) && saved[0] == '\0');   /* still signed out */
    lichess_account_t acc;
    CHECK(!token_setup_apply(&acc));
}

static void test_good_token(void)
{
    char body[128];
    fake_http_reset();
    lichess_says_ok();
    /* As a browser sends it: URL-encoded, blanks around the pasted token. */
    snprintf(body, sizeof(body), "code=%%20%s&token=+lip%%5FFakeToken0123456789%%0A", code());
    CHECK(post(body) == 200);
    CHECK(page_has("Signed in as Tab5Tester") && !page_has(TOKEN) && !page_has("<form"));
    CHECK(strcmp(fake_http_request(0)->body, TOKEN) == 0);   /* checked with lichess */

    token_setup_status_t st;
    token_setup_status(&st);
    CHECK(st.state == TOKEN_SETUP_DONE && strcmp(st.account.username, "Tab5Tester") == 0);
    char saved[64];
    CHECK(hal_storage_get_str("token", saved, sizeof(saved)) && strcmp(saved, TOKEN) == 0);

    CHECK(!lichess_has_token());                        /* not in use until the UI applies it */
    lichess_account_t acc;
    CHECK(token_setup_apply(&acc) && strcmp(acc.username, "Tab5Tester") == 0);
    CHECK(strcmp(lichess_token(), TOKEN) == 0);
    CHECK(lichess_account() && strcmp(lichess_account()->id, "tab5tester") == 0);
    CHECK(!token_setup_apply(&acc));                    /* once */

    CHECK(token_setup_load("lip_BuildTimeToken") && strcmp(lichess_token(), TOKEN) == 0);   /* next start */
}

/* One request through the simulator's server. */
static void test_server(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(PORT) };
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0);
    const char *req = "GET /?x=1 HTTP/1.1\r\nHost: localhost\r\n\r\n";
    CHECK(send(fd, req, strlen(req), 0) == (ssize_t)strlen(req));
    static char reply[16384];
    size_t len = 0;
    ssize_t n;
    while ((n = recv(fd, reply + len, sizeof(reply) - 1 - len, 0)) > 0) len += (size_t)n;
    reply[len] = '\0';
    close(fd);
    CHECK(strncmp(reply, "HTTP/1.1 200 OK\r\n", 17) == 0);
    CHECK(strstr(reply, "Cache-Control: no-store") != NULL);
    CHECK(strstr(reply, "<form") != NULL);

    token_setup_close();
    CHECK(get("/") == 503);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0);   /* the server is gone */
    close(fd);
}

int main(void)
{
    char dir[] = "/tmp/token_setup_test.XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("TAB5_DATA_DIR", dir, 1);
    char port[8];
    snprintf(port, sizeof(port), "%d", PORT);
    setenv("SIM_WEB_PORT", port, 1);
    CHECK(hal_storage_init());

    test_load();
    test_closed();
    test_page();
    test_wrong_codes();
    test_bad_token();
    test_good_token();
    test_server();

    char cmd[600];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0) printf("could not remove %s\n", dir);
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("token_setup: all tests passed\n");
    return 0;
}
