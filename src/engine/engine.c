#include "engine/engine.h"
#include "chess_core/chess_core.h"
#include "hal/http_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- levels ------------------------------------------------------------- */

/* chess-api.com puts depth 12 at about 2350 FIDE Elo and depth 18 at about
 * 2750; even depth 1 is too strong for a beginner, so the low levels also
 * play some random moves. */
static const engine_level_t LEVELS[ENGINE_LEVEL_MAX] = {
    { 1, 50 }, { 2, 35 }, { 4, 25 }, { 6, 15 },
    { 8, 8 },  { 10, 3 }, { 12, 0 }, { 18, 0 },
};

engine_level_t engine_level(int level)
{
    if (level < ENGINE_LEVEL_MIN) level = ENGINE_LEVEL_MIN;
    if (level > ENGINE_LEVEL_MAX) level = ENGINE_LEVEL_MAX;
    return LEVELS[level - 1];
}

/* ---- random mover ------------------------------------------------------- */

static unsigned next_rand(unsigned *seed)
{
    *seed = *seed * 1103515245u + 12345u;     /* LCG; quality is not a concern here */
    return (*seed >> 8) & 0xFFFFFF;
}

bool engine_random_move(const char *fen, unsigned *seed, char uci[6])
{
    cc_game_t *g = cc_new();
    if (!g) return false;
    bool ok = cc_set_fen(g, fen);
    int count = 0;
    if (ok) {
        bool white = cc_side_to_move(g) == CC_WHITE;
        int from_sq[256], to_sq[256];
        for (int sq = 0; sq < 64; sq++) {
            cc_piece_t p = cc_piece_at(g, sq);
            if (p == CC_EMPTY || (p <= CC_WK) != white) continue;
            uint64_t t = cc_legal_targets(g, sq);
            for (int to = 0; to < 64 && count < 256; to++) {
                if (t & (1ULL << to)) { from_sq[count] = sq; to_sq[count] = to; count++; }
            }
        }
        if (count > 0) {
            int i = (int)(next_rand(seed) % (unsigned)count);
            int f = from_sq[i], t = to_sq[i];
            snprintf(uci, 6, "%c%c%c%c%s", 'a' + CC_FILE(f), '1' + CC_RANK(f), 'a' + CC_FILE(t),
                     '1' + CC_RANK(t), cc_needs_promotion(g, f, t) ? "q" : "");
        }
    }
    cc_free(g);
    return ok && count > 0;
}

static bool random_best_move(const engine_provider_t *self, const char *fen, int depth,
                             engine_move_t *out, char *err, size_t err_len)
{
    (void)depth;
    unsigned *seed = self->ctx;
    memset(out, 0, sizeof(*out));
    if (engine_random_move(fen, seed, out->uci)) return true;
    snprintf(err, err_len, "no legal move");
    return false;
}

static unsigned s_random_seed = 12345;
const engine_provider_t engine_random = { "random mover", random_best_move, &s_random_seed };

/* ---- chess-api.com ------------------------------------------------------ */

#define CHESSAPI_URL "https://chess-api.com/v1"
#define CHESSAPI_TIMEOUT_MS 8000          /* it searches 100 ms at most; fall back sooner */

/* Value of "key" in a flat JSON object: pointer to its first character. */
static const char *json_value(const char *json, const char *key)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    for (const char *p = strstr(json, pat); p; p = strstr(p + 1, pat)) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != ':') continue;
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        return q;
    }
    return NULL;
}

static bool json_string(const char *json, const char *key, char *out, size_t len)
{
    const char *v = json_value(json, key);
    if (!v || *v != '"' || len == 0) return false;
    size_t n = 0;
    for (v++; *v && *v != '"'; v++) {
        if (*v == '\\' && v[1]) v++;          /* keep escaped char as is */
        if (n + 1 < len) out[n++] = *v;
    }
    out[n] = '\0';
    return *v == '"';
}

static bool json_number(const char *json, const char *key, double *out)
{
    const char *v = json_value(json, key);
    if (!v) return false;
    char *end;
    if (*v == '"') v++;                       /* stockfish.online quotes some numbers */
    double d = strtod(v, &end);
    if (end == v) return false;               /* null, text, ... */
    *out = d;
    return true;
}

bool engine_chessapi_parse(int status, const char *body, engine_move_t *out,
                           char *err, size_t err_len)
{
    memset(out, 0, sizeof(*out));
    if (status < 0) {
        snprintf(err, err_len, "chess-api.com did not answer");
        return false;
    }
    char type[16] = "", text[96] = "";
    json_string(body, "type", type, sizeof(type));
    json_string(body, "text", text, sizeof(text));
    if (status != 200) {
        snprintf(err, err_len, "chess-api.com: HTTP %d", status);
        return false;
    }
    if (strcmp(type, "error") == 0 || strcmp(type, "info") == 0) {
        snprintf(err, err_len, "chess-api.com: %s", text[0] ? text : type);
        return false;
    }
    char move[8] = "";
    if (!json_string(body, "move", move, sizeof(move)) || strlen(move) < 4 || strlen(move) > 5) {
        snprintf(err, err_len, "chess-api.com: no move in the reply");
        return false;
    }
    memcpy(out->uci, move, strlen(move) + 1);
    double d;
    if (json_number(body, "depth", &d)) out->depth = (int)d;
    if (json_number(body, "mate", &d)) { out->has_mate = true; out->mate = (int)d; }
    if (json_number(body, "eval", &d)) {
        out->has_eval = true;
        out->eval_cp = (int)(d * 100.0 + (d < 0 ? -0.5 : 0.5));
    }
    return true;
}

static bool chessapi_best_move(const engine_provider_t *self, const char *fen, int depth,
                               engine_move_t *out, char *err, size_t err_len)
{
    (void)self;
    if (depth < 1) depth = 1;
    if (depth > 18) depth = 18;               /* the service's maximum */
    char body[160];
    snprintf(body, sizeof(body), "{\"fen\":\"%s\",\"depth\":%d,\"maxThinkingTime\":100}", fen, depth);
    size_t cap = 4096;
    char *reply = malloc(cap);
    if (!reply) {
        snprintf(err, err_len, "out of memory");
        return false;
    }
    int status = hal_http_request("POST", CHESSAPI_URL, NULL, "application/json", body, reply, cap,
                                  CHESSAPI_TIMEOUT_MS);
    bool ok = engine_chessapi_parse(status, reply, out, err, err_len);
    free(reply);
    return ok;
}

const engine_provider_t engine_chessapi = { "chess-api.com", chessapi_best_move, NULL };

/* ---- stockfish.online --------------------------------------------------- */

#define SFO_URL "https://stockfish.online/api/s/v2.php"
#define SFO_TIMEOUT_MS 15000
#define SFO_DEPTH_MIN 6                   /* the service rejects other depths */
#define SFO_DEPTH_MAX 15

bool engine_stockfish_online_parse(int status, const char *body, engine_move_t *out,
                                   char *err, size_t err_len)
{
    memset(out, 0, sizeof(*out));
    if (status < 0) {
        snprintf(err, err_len, "stockfish.online did not answer");
        return false;
    }
    if (status != 200) {
        snprintf(err, err_len, "stockfish.online: HTTP %d", status);
        return false;
    }
    const char *ok = json_value(body, "success");
    if (!ok || strncmp(ok, "true", 4) != 0) {
        char e[80] = "";
        json_string(body, "error", e, sizeof(e));
        snprintf(err, err_len, "stockfish.online: %s", e[0] ? e : "no move in the reply");
        return false;
    }
    /* "bestmove e7e5 ponder g1f3"; "bestmove (none)" when there is no move. */
    char best[48] = "", move[8] = "";
    json_string(body, "bestmove", best, sizeof(best));
    if (sscanf(best, "bestmove %7s", move) != 1 || strlen(move) < 4 || strlen(move) > 5 ||
        move[0] < 'a' || move[0] > 'h') {
        snprintf(err, err_len, "stockfish.online: no move in the reply");
        return false;
    }
    memcpy(out->uci, move, strlen(move) + 1);
    double d;
    if (json_number(body, "mate", &d)) { out->has_mate = true; out->mate = (int)d; }
    if (json_number(body, "evaluation", &d)) {
        out->has_eval = true;
        out->eval_cp = (int)(d * 100.0 + (d < 0 ? -0.5 : 0.5));
    }
    return true;
}

static bool sfo_best_move(const engine_provider_t *self, const char *fen, int depth,
                          engine_move_t *out, char *err, size_t err_len)
{
    (void)self;
    if (depth < SFO_DEPTH_MIN) depth = SFO_DEPTH_MIN;
    if (depth > SFO_DEPTH_MAX) depth = SFO_DEPTH_MAX;
    char url[256];
    size_t n = (size_t)snprintf(url, sizeof(url), SFO_URL "?fen=");
    for (const char *c = fen; *c && n + 4 < sizeof(url); c++) {   /* FEN: only spaces need escaping */
        if (*c == ' ') { memcpy(url + n, "%20", 3); n += 3; }
        else url[n++] = *c;
    }
    snprintf(url + n, sizeof(url) - n, "&depth=%d", depth);
    char *reply = malloc(2048);
    if (!reply) {
        snprintf(err, err_len, "out of memory");
        return false;
    }
    int status = hal_http_request("GET", url, NULL, NULL, NULL, reply, 2048, SFO_TIMEOUT_MS);
    bool ok = engine_stockfish_online_parse(status, reply, out, err, err_len);
    if (ok) out->depth = depth;
    free(reply);
    return ok;
}

const engine_provider_t engine_stockfish_online = { "stockfish.online", sfo_best_move, NULL };

/* ---- fallback ----------------------------------------------------------- */

bool engine_fallback_best_move(const engine_provider_t *self, const char *fen, int depth,
                               engine_move_t *out, char *err, size_t err_len)
{
    engine_fallback_t *fb = self->ctx;
    char first_err[96] = "";
    time_t now = time(NULL);
    if (now >= fb->primary_down_until) {
        if (fb->primary->best_move(fb->primary, fen, depth, out, first_err, sizeof(first_err))) {
            out->source = fb->primary->name;
            return true;
        }
        fb->primary_down_until = now + fb->skip_s;      /* don't wait on it every move */
    }
    char second_err[96] = "";
    if (fb->secondary->best_move(fb->secondary, fen, depth, out, second_err, sizeof(second_err))) {
        out->source = fb->secondary->name;
        return true;
    }
    if (first_err[0]) snprintf(err, err_len, "%s; %s", first_err, second_err);
    else snprintf(err, err_len, "%s", second_err);
    return false;
}

static engine_fallback_t s_stockfish = { &engine_chessapi, &engine_stockfish_online, 300, 0 };
const engine_provider_t engine_stockfish = { "Stockfish", engine_fallback_best_move, &s_stockfish };
