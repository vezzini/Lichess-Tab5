// lichess.org API client, on top of hal/http_client.h. Shared by the firmware
// and the simulator (no ESP-IDF headers): the token and the sign-in check.
// Games are in lichess_game.h and lichess_session.h.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LICHESS_URL "https://lichess.org"
#define LICHESS_USERNAME_MAX 32

/** The personal API token (lichess.org/account/oauth/token), or NULL/"" for
 *  none. Copied; never logged. */
void lichess_set_token(const char *token);
bool lichess_has_token(void);

typedef struct {
    char id[LICHESS_USERNAME_MAX];         /* lower case, as in game data, e.g. "drnykterstein" */
    char username[LICHESS_USERNAME_MAX];   /* as lichess writes it, e.g. "DrNykterstein" */
    bool board_play;                        /* scope board:play: play with the Board API */
    bool challenge_write;                   /* scope challenge:write: challenge the AI */
} lichess_account_t;

/** Blocking. Check the token with lichess (POST /api/token/test, then
 *  GET /api/account). True if it is valid and has both scopes; otherwise
 *  false with a short reason for the screen in err (also when the token is
 *  valid but a scope is missing: *acc is still filled then). */
bool lichess_sign_in(lichess_account_t *acc, char *err, size_t err_len);

/** Blocking. The same check for another token, without changing the one in
 *  use (lichess_set_token) or the signed-in account. */
bool lichess_check_token(const char *token, lichess_account_t *acc, char *err, size_t err_len);

/** Switch to a token that lichess_check_token accepted, signed in as *acc
 *  (NULL: not signed in). "" signs out. */
void lichess_use_token(const char *token, const lichess_account_t *acc);

/** The signed-in account after a successful lichess_sign_in, else NULL. */
const lichess_account_t *lichess_account(void);

/** The token, for the other lichess modules (never log it). "" if none. */
const char *lichess_token(void);

#ifdef __cplusplus
}
#endif
