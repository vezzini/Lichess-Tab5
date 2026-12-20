// Setting the lichess token from a browser: while the "lichess account" box
// is open on the Tab5, a page on the local network (hal/web_server.h) takes
// the token. The box shows the page's address and a 6-digit code; the page
// wants both. A QR code on the box opens /s/<code>, which fills in the code. The token is checked with lichess before it is saved
// (hal/storage.h, key "token"); the page never shows it.
//
// The page is plain HTTP: the token crosses the local network unencrypted.
#pragma once
#include "lichess/lichess.h"
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define TOKEN_SETUP_MAX_TRIES 5      /* wrong codes before the page locks */

/** At start-up: use the saved token if there is one (a saved "" means signed
 *  out), else `fallback` (menuconfig, $LICHESS_TOKEN). True if a saved one. */
bool token_setup_load(const char *fallback);

typedef enum {
    TOKEN_SETUP_OFF,          /* no page */
    TOKEN_SETUP_WAITING,      /* page up, waiting for the browser */
    TOKEN_SETUP_CHECKING,     /* asking lichess about a token */
    TOKEN_SETUP_DONE,         /* a token was accepted and saved */
    TOKEN_SETUP_FAILED,       /* lichess refused the last token (see message) */
    TOKEN_SETUP_LOCKED,       /* too many wrong codes: close and reopen */
} token_setup_state_t;

typedef struct {
    token_setup_state_t state;
    char url[64];             /* "http://192.168.1.23/" */
    char qr_url[80];          /* the same with the code: "http://192.168.1.23/s/048213" */
    char code[8];             /* "048213" */
    char message[128];        /* why FAILED, or the error that kept the page from starting */
    lichess_account_t account;   /* DONE: who the token belongs to */
} token_setup_status_t;

/** Start the page with a new code. False (see message) without a network. */
bool token_setup_open(void);
void token_setup_close(void);
void token_setup_status(token_setup_status_t *st);

/** On the UI task: switch to a token the page accepted (once). True then,
 *  with the account in *acc. */
bool token_setup_apply(lichess_account_t *acc);

/** Forget the token (saves "" so a build-time token is not used either). */
void token_setup_sign_out(void);

/** The page itself (a hal_web_handler); for tests. */
int token_setup_handle(const char *method, const char *path, const char *body,
                       char *out, size_t out_len, const char **content_type, void *user);

#ifdef __cplusplus
}
#endif
