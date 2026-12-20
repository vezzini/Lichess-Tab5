#include "lichess/lichess_game.h"
#include "hal/http_client.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TIMEOUT_MS 15000

/* ---- parsing ------------------------------------------------------------ */

static void copy_str(char *dst, size_t len, const cJSON *obj, const char *key)
{
    const char *v = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
    snprintf(dst, len, "%s", v ? v : "");
}

static int get_int(const cJSON *obj, const char *key, int dflt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) ? (int)v->valuedouble : dflt;
}

static bool get_bool(const cJSON *obj, const char *key)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(obj, key));
}

static void parse_player(lichess_player_t *p, const cJSON *obj)
{
    memset(p, 0, sizeof(*p));
    copy_str(p->id, sizeof(p->id), obj, "id");
    copy_str(p->name, sizeof(p->name), obj, "name");
    p->rating = get_int(obj, "rating", 0);
    p->ai_level = get_int(obj, "aiLevel", 0);
    copy_str(p->title, sizeof(p->title), obj, "title");
    if (p->ai_level > 0 && !p->name[0]) snprintf(p->name, sizeof(p->name), "lichess AI level %d", p->ai_level);
}

static void parse_state(lichess_game_t *g, const cJSON *st)
{
    copy_str(g->moves, sizeof(g->moves), st, "moves");
    g->wtime_ms = get_int(st, "wtime", 0);
    g->btime_ms = get_int(st, "btime", 0);
    g->winc_ms = get_int(st, "winc", 0);
    g->binc_ms = get_int(st, "binc", 0);
    copy_str(g->status, sizeof(g->status), st, "status");
    copy_str(g->winner, sizeof(g->winner), st, "winner");
    g->wdraw = get_bool(st, "wdraw");        /* omitted unless offering */
    g->bdraw = get_bool(st, "bdraw");
    g->wtakeback = get_bool(st, "wtakeback");
    g->btakeback = get_bool(st, "btakeback");
}

lichess_line_t lichess_game_apply_line(lichess_game_t *g, const char *line)
{
    while (*line == ' ' || *line == '\t' || *line == '\r') line++;
    if (!*line) return LICHESS_LINE_KEEPALIVE;
    cJSON *root = cJSON_Parse(line);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return LICHESS_LINE_ERROR;
    }
    const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "type"));
    lichess_line_t kind = LICHESS_LINE_OTHER;
    if (!type) {
        if (cJSON_GetObjectItemCaseSensitive(root, "error")) kind = LICHESS_LINE_ERROR;
    } else if (strcmp(type, "gameFull") == 0) {
        kind = LICHESS_LINE_GAME_FULL;
        g->full = true;
        copy_str(g->id, sizeof(g->id), root, "id");
        g->rated = get_bool(root, "rated");
        copy_str(g->speed, sizeof(g->speed), root, "speed");
        const cJSON *clock = cJSON_GetObjectItemCaseSensitive(root, "clock");
        g->clock_initial_ms = get_int(clock, "initial", 0);
        g->clock_increment_ms = get_int(clock, "increment", 0);
        copy_str(g->initial_fen, sizeof(g->initial_fen), root, "initialFen");
        if (!g->initial_fen[0]) snprintf(g->initial_fen, sizeof(g->initial_fen), "startpos");
        parse_player(&g->white, cJSON_GetObjectItemCaseSensitive(root, "white"));
        parse_player(&g->black, cJSON_GetObjectItemCaseSensitive(root, "black"));
        parse_state(g, cJSON_GetObjectItemCaseSensitive(root, "state"));
        g->opponent_gone = false;
        g->claim_win_in_s = -1;
    } else if (strcmp(type, "gameState") == 0) {
        kind = LICHESS_LINE_GAME_STATE;
        parse_state(g, root);
    } else if (strcmp(type, "chatLine") == 0) {
        kind = LICHESS_LINE_CHAT;
    } else if (strcmp(type, "opponentGone") == 0) {
        kind = LICHESS_LINE_OPPONENT_GONE;
        g->opponent_gone = get_bool(root, "gone");
        g->claim_win_in_s = get_int(root, "claimWinInSeconds", -1);
    }
    cJSON_Delete(root);
    return kind;
}

bool lichess_game_over(const lichess_game_t *g)
{
    return g->status[0] && strcmp(g->status, "created") != 0 && strcmp(g->status, "started") != 0;
}

int lichess_game_ply_count(const lichess_game_t *g)
{
    int n = 0;
    bool in_word = false;
    for (const char *p = g->moves; *p; p++) {
        if (*p == ' ') in_word = false;
        else if (!in_word) { in_word = true; n++; }
    }
    return n;
}

char lichess_game_my_color(const lichess_game_t *g, const char *my_id)
{
    if (!my_id || !my_id[0]) return 0;
    if (strcmp(g->white.id, my_id) == 0) return 'w';
    if (strcmp(g->black.id, my_id) == 0) return 'b';
    return 0;
}

/* Castling as king-takes-own-rook (e1h1, Chess960 style) -> king's target. */
static void normalise_castling(const cc_game_t *board, char uci[8])
{
    if (strlen(uci) != 4) return;
    int from = CC_SQ(uci[0] - 'a', uci[1] - '1'), to = CC_SQ(uci[2] - 'a', uci[3] - '1');
    if (from < 0 || from > 63 || to < 0 || to > 63) return;
    cc_piece_t k = cc_piece_at(board, from), r = cc_piece_at(board, to);
    bool white_castle = k == CC_WK && r == CC_WR, black_castle = k == CC_BK && r == CC_BR;
    if (!white_castle && !black_castle) return;
    uci[2] = CC_FILE(to) > CC_FILE(from) ? 'g' : 'c';
}

int lichess_game_replay(const lichess_game_t *g, cc_game_t *board)
{
    if (!g->initial_fen[0] || strcmp(g->initial_fen, "startpos") == 0) cc_reset(board);
    else if (!cc_set_fen(board, g->initial_fen)) return 0;
    int played = 0;
    const char *p = g->moves;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        char uci[8] = "";
        size_t n = strcspn(p, " ");
        if (n < sizeof(uci)) {
            memcpy(uci, p, n);
            normalise_castling(board, uci);
        }
        if (!uci[0] || !cc_move_uci(board, uci, NULL, 0)) break;
        played++;
        p += n;
    }
    return played;
}

/* ---- requests ----------------------------------------------------------- */

/* POST to a Board API path; lichess answers {"ok":true} or {"error": "..."}. */
static bool post(const char *path, const char *content_type, const char *body, char *reply, size_t reply_len,
                 int *status_out, char *err, size_t err_len)
{
    char url[256];
    snprintf(url, sizeof(url), LICHESS_URL "%s", path);
    int status = hal_http_request("POST", url, lichess_token(), content_type, body ? body : "", reply,
                                  reply_len, TIMEOUT_MS);
    if (status_out) *status_out = status;
    if (status >= 200 && status < 300) return true;
    if (status < 0) {
        snprintf(err, err_len, "lichess.org did not answer");
        return false;
    }
    cJSON *root = cJSON_Parse(reply);
    const char *e = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "error"));
    if (e) snprintf(err, err_len, "lichess: %s", e);
    else if (status == 429) snprintf(err, err_len, "lichess: too many requests, wait a minute");
    else snprintf(err, err_len, "lichess: HTTP %d", status);
    cJSON_Delete(root);
    return false;
}

bool lichess_challenge_ai(int level, int limit_s, int increment_s, lichess_color_t color,
                          char game_id[LICHESS_GAME_ID_MAX], char *err, size_t err_len)
{
    game_id[0] = '\0';
    if (level < 1) level = 1;
    if (level > 8) level = 8;
    static const char *const colors[] = { "random", "white", "black" };
    char body[128];
    snprintf(body, sizeof(body), "level=%d&clock.limit=%d&clock.increment=%d&color=%s", level, limit_s,
             increment_s, colors[color]);
    char reply[2048];
    if (!post("/api/challenge/ai", "application/x-www-form-urlencoded", body, reply, sizeof(reply), NULL, err,
              err_len))
        return false;
    cJSON *root = cJSON_Parse(reply);
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "id"));
    if (id && strlen(id) < LICHESS_GAME_ID_MAX) snprintf(game_id, LICHESS_GAME_ID_MAX, "%s", id);
    else snprintf(err, err_len, "lichess: no game id in the reply");
    cJSON_Delete(root);
    return game_id[0] != '\0';
}

bool lichess_challenge_accept(const char *challenge_id, char *err, size_t err_len)
{
    char path[96], reply[256];
    snprintf(path, sizeof(path), "/api/challenge/%s/accept", challenge_id);
    return post(path, NULL, NULL, reply, sizeof(reply), NULL, err, err_len);
}

bool lichess_challenge_decline(const char *challenge_id, const char *reason, char *err, size_t err_len)
{
    char path[96], body[48], reply[256];
    snprintf(path, sizeof(path), "/api/challenge/%s/decline", challenge_id);
    snprintf(body, sizeof(body), "reason=%s", reason ? reason : "generic");
    return post(path, "application/x-www-form-urlencoded", body, reply, sizeof(reply), NULL, err, err_len);
}

bool lichess_challenge_cancel(const char *challenge_id, char *err, size_t err_len)
{
    char path[96], reply[256];
    snprintf(path, sizeof(path), "/api/challenge/%s/cancel", challenge_id);
    return post(path, NULL, NULL, reply, sizeof(reply), NULL, err, err_len);
}

void lichess_error_text(const char *line, char *out, size_t len)
{
    cJSON *root = cJSON_Parse(line);
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(root, "error");
    if (cJSON_IsString(e)) {
        snprintf(out, len, "lichess: %s", e->valuestring);
    } else if (cJSON_IsObject(e) && e->child) {
        const cJSON *first = cJSON_IsArray(e->child) ? e->child->child : e->child;
        snprintf(out, len, "lichess: %s%s%s", e->child->string ? e->child->string : "",
                 e->child->string ? ": " : "", cJSON_IsString(first) ? first->valuestring : "not accepted");
    }
    cJSON_Delete(root);
}

static bool game_action(const char *game_id, const char *action, char *err, size_t err_len)
{
    char path[128], reply[512];
    snprintf(path, sizeof(path), "/api/board/game/%s/%s", game_id, action);
    return post(path, NULL, NULL, reply, sizeof(reply), NULL, err, err_len);
}

bool lichess_move(const char *game_id, const char *uci, char *err, size_t err_len)
{
    char action[24];
    snprintf(action, sizeof(action), "move/%s", uci);
    return game_action(game_id, action, err, err_len);
}

bool lichess_resign(const char *game_id, char *err, size_t err_len)
{
    return game_action(game_id, "resign", err, err_len);
}

bool lichess_abort(const char *game_id, char *err, size_t err_len)
{
    return game_action(game_id, "abort", err, err_len);
}

bool lichess_draw(const char *game_id, bool yes, char *err, size_t err_len)
{
    return game_action(game_id, yes ? "draw/yes" : "draw/no", err, err_len);
}

bool lichess_takeback(const char *game_id, bool yes, char *err, size_t err_len)
{
    return game_action(game_id, yes ? "takeback/yes" : "takeback/no", err, err_len);
}

bool lichess_claim_victory(const char *game_id, char *err, size_t err_len)
{
    return game_action(game_id, "claim-victory", err, err_len);
}
