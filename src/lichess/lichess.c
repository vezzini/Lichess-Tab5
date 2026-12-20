#include "lichess/lichess.h"
#include "hal/http_client.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TIMEOUT_MS 15000
#define REPLY_MAX  4096

static char s_token[600];       /* lichess: "at least 512 characters" */
static lichess_account_t s_account;
static bool s_signed_in;

void lichess_set_token(const char *token)
{
    s_signed_in = false;
    snprintf(s_token, sizeof(s_token), "%s", token ? token : "");
    /* Tolerate a pasted token with surrounding blanks or a trailing newline. */
    char *start = s_token;
    while (*start == ' ' || *start == '\t') start++;
    memmove(s_token, start, strlen(start) + 1);
    size_t n = strlen(s_token);
    while (n > 0 && (s_token[n - 1] == ' ' || s_token[n - 1] == '\t' || s_token[n - 1] == '\r' ||
                     s_token[n - 1] == '\n'))
        s_token[--n] = '\0';
}

bool lichess_has_token(void) { return s_token[0] != '\0'; }
const char *lichess_token(void) { return s_token; }

const lichess_account_t *lichess_account(void) { return s_signed_in ? &s_account : NULL; }

static bool has_scope(const char *scopes, const char *want)
{
    size_t n = strlen(want);
    for (const char *p = scopes; (p = strstr(p, want)) != NULL; p += n) {
        bool start = p == scopes || p[-1] == ',' || p[-1] == ' ';
        bool end = p[n] == '\0' || p[n] == ',' || p[n] == ' ';
        if (start && end) return true;
    }
    return false;
}

bool lichess_check_token(const char *token, lichess_account_t *acc, char *err, size_t err_len)
{
    memset(acc, 0, sizeof(*acc));
    if (!token || !token[0]) {
        snprintf(err, err_len, "no lichess token set");
        return false;
    }
    char *reply = malloc(REPLY_MAX);
    if (!reply) {
        snprintf(err, err_len, "out of memory");
        return false;
    }
    bool ok = false;

    /* 1. The token's scopes and user: {"<token>": {"scopes": "...", "userId": "..."}},
     *    or {"<token>": null} if lichess does not know it. */
    int status = hal_http_request("POST", LICHESS_URL "/api/token/test", NULL, "text/plain", token,
                                  reply, REPLY_MAX, TIMEOUT_MS);
    cJSON *root = status == 200 ? cJSON_Parse(reply) : NULL;
    cJSON *info = root ? cJSON_GetObjectItemCaseSensitive(root, token) : NULL;
    if (status < 0) {
        snprintf(err, err_len, "lichess.org did not answer");
    } else if (status != 200 || !root) {
        snprintf(err, err_len, "lichess token check: HTTP %d", status);
    } else if (!cJSON_IsObject(info)) {
        snprintf(err, err_len, "lichess token not valid (expired or revoked?)");
    } else {
        const char *scopes = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(info, "scopes"));
        const char *user = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(info, "userId"));
        acc->board_play = scopes && has_scope(scopes, "board:play");
        acc->challenge_write = scopes && has_scope(scopes, "challenge:write");
        snprintf(acc->id, sizeof(acc->id), "%s", user ? user : "");
        snprintf(acc->username, sizeof(acc->username), "%s", user ? user : "?");
        ok = true;
    }
    cJSON_Delete(root);

    /* 2. The username as the player wrote it (userId is lower case). */
    if (ok) {
        status = hal_http_request("GET", LICHESS_URL "/api/account", token, NULL, NULL, reply, REPLY_MAX,
                                  TIMEOUT_MS);
        root = status == 200 ? cJSON_Parse(reply) : NULL;
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "username"));
        if (name) snprintf(acc->username, sizeof(acc->username), "%s", name);
        cJSON_Delete(root);
    }
    free(reply);
    if (!ok) return false;

    if (!acc->board_play || !acc->challenge_write) {
        snprintf(err, err_len, "lichess token lacks %s%s%s", acc->board_play ? "" : "board:play",
                 !acc->board_play && !acc->challenge_write ? " and " : "",
                 acc->challenge_write ? "" : "challenge:write");
        return false;
    }
    return true;
}

bool lichess_sign_in(lichess_account_t *acc, char *err, size_t err_len)
{
    s_signed_in = false;
    if (!lichess_check_token(s_token, acc, err, err_len)) return false;
    s_account = *acc;
    s_signed_in = true;
    return true;
}

void lichess_use_token(const char *token, const lichess_account_t *acc)
{
    lichess_set_token(token);
    if (acc && lichess_has_token()) {
        s_account = *acc;
        s_signed_in = true;
    }
}
