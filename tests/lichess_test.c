// Tests for src/lichess against a scripted HTTP layer (tests/fake_http.c):
// the requests the client makes, and how it reads lichess's replies. The
// token below is made up.
#include "fake_http.h"
#include "lichess/lichess.h"
#include <stdio.h>
#include <string.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

#define TOKEN "lip_FakeToken0123456789"

static void test_no_token(void)
{
    lichess_account_t acc;
    char err[96];
    fake_http_reset();
    lichess_set_token("");
    CHECK(!lichess_has_token());
    CHECK(!lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(err, "no lichess token set") == 0);
    CHECK(fake_http_count() == 0);                      /* no request without a token */
}

static void test_sign_in(void)
{
    lichess_account_t acc;
    char err[96];
    fake_http_reset();
    lichess_set_token("  " TOKEN "\n");                 /* pasted with blanks and a newline */
    CHECK(lichess_has_token());
    fake_http_reply(200, "{\"" TOKEN "\":{\"scopes\":\"board:play,challenge:write,puzzle:read\","
                         "\"userId\":\"tab5tester\",\"expires\":null}}");
    fake_http_reply(200, "{\"id\":\"tab5tester\",\"username\":\"Tab5Tester\",\"perfs\":{}}");
    CHECK(lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(acc.username, "Tab5Tester") == 0 && strcmp(acc.id, "tab5tester") == 0);
    CHECK(acc.board_play && acc.challenge_write);
    CHECK(lichess_account() != NULL && strcmp(lichess_account()->username, "Tab5Tester") == 0);

    CHECK(fake_http_count() == 2);
    const fake_http_request_t *r = fake_http_request(0);
    CHECK(strcmp(r->method, "POST") == 0 && strcmp(r->url, "https://lichess.org/api/token/test") == 0);
    CHECK(strcmp(r->body, TOKEN) == 0 && strcmp(r->content_type, "text/plain") == 0);
    CHECK(r->bearer[0] == '\0');
    r = fake_http_request(1);
    CHECK(strcmp(r->method, "GET") == 0 && strcmp(r->url, "https://lichess.org/api/account") == 0);
    CHECK(strcmp(r->bearer, TOKEN) == 0);               /* trimmed */

    /* /api/account failing is not fatal: the userId from the token check is used. */
    fake_http_reset();
    fake_http_reply(200, "{\"" TOKEN "\":{\"scopes\":\"challenge:write,board:play\",\"userId\":\"tab5tester\"}}");
    fake_http_reply(500, "oops");
    CHECK(lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(acc.username, "tab5tester") == 0);
}

static void test_long_token(void)
{
    static char tok[520];                               /* lichess may make tokens this long */
    memset(tok, 'x', 512);
    tok[512] = '\0';
    lichess_set_token(tok);
    CHECK(strlen(lichess_token()) == 512);
}

static void test_bad_tokens(void)
{
    lichess_account_t acc;
    char err[96];
    lichess_set_token(TOKEN);

    fake_http_reset();                                  /* unknown token */
    fake_http_reply(200, "{\"" TOKEN "\":null}");
    CHECK(!lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(err, "lichess token not valid (expired or revoked?)") == 0);
    CHECK(lichess_account() == NULL);

    fake_http_reset();                                  /* one scope missing */
    fake_http_reply(200, "{\"" TOKEN "\":{\"scopes\":\"board:play,preference:read\",\"userId\":\"tab5tester\"}}");
    fake_http_reply(200, "{\"username\":\"Tab5Tester\"}");
    CHECK(!lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(err, "lichess token lacks challenge:write") == 0);
    CHECK(strcmp(acc.username, "Tab5Tester") == 0 && acc.board_play && !acc.challenge_write);
    CHECK(lichess_account() == NULL);

    fake_http_reset();                                  /* both missing; no false match on a prefix */
    fake_http_reply(200, "{\"" TOKEN "\":{\"scopes\":\"board:playx,email:read\",\"userId\":\"tab5tester\"}}");
    fake_http_reply(200, "{\"username\":\"Tab5Tester\"}");
    CHECK(!lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(err, "lichess token lacks board:play and challenge:write") == 0);

    fake_http_reset();                                  /* rate limited */
    fake_http_reply(429, "");
    CHECK(!lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(err, "lichess token check: HTTP 429") == 0);

    fake_http_reset();                                  /* offline */
    CHECK(!lichess_sign_in(&acc, err, sizeof(err)));
    CHECK(strcmp(err, "lichess.org did not answer") == 0);
}

int main(void)
{
    test_no_token();
    test_sign_in();
    test_bad_tokens();
    test_long_token();
    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all lichess tests passed\n");
    return 0;
}
