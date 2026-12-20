#include "lichess/lichess_eval.h"
#include "lichess/lichess.h"
#include "hal/http_client.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REPLY_MAX  4096
#define TIMEOUT_MS 10000

bool lichess_cloud_eval_parse(int status, const char *body, engine_move_t *out, char *err, size_t err_len)
{
    memset(out, 0, sizeof(*out));
    if (status == 404) {
        snprintf(err, err_len, "not in lichess's cloud");
        return false;
    }
    if (status == 429) {
        snprintf(err, err_len, "lichess: too many requests");
        return false;
    }
    if (status < 0) {
        snprintf(err, err_len, "lichess.org did not answer");
        return false;
    }
    if (status != 200) {
        snprintf(err, err_len, "lichess cloud eval: HTTP %d", status);
        return false;
    }
    cJSON *root = cJSON_Parse(body);
    const cJSON *pv = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, "pvs"), 0);
    const char *moves = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(pv, "moves"));
    const cJSON *cp = cJSON_GetObjectItemCaseSensitive(pv, "cp");
    const cJSON *mate = cJSON_GetObjectItemCaseSensitive(pv, "mate");
    const cJSON *depth = cJSON_GetObjectItemCaseSensitive(root, "depth");
    bool ok = moves && moves[0] && (cJSON_IsNumber(cp) || cJSON_IsNumber(mate));
    if (ok) {
        size_t n = strcspn(moves, " ");
        if (n < 4 || n >= sizeof(out->uci)) {
            ok = false;
        } else {
            memcpy(out->uci, moves, n);
            out->uci[n] = '\0';
            out->depth = cJSON_IsNumber(depth) ? (int)depth->valuedouble : 0;
            if (cJSON_IsNumber(mate)) {
                out->has_mate = true;
                out->mate = (int)mate->valuedouble;
            } else {
                out->has_eval = true;
                out->eval_cp = (int)cp->valuedouble;
            }
        }
    }
    cJSON_Delete(root);
    if (!ok) snprintf(err, err_len, "lichess cloud eval: unexpected reply");
    return ok;
}

static bool cloud_best_move(const engine_provider_t *self, const char *fen, int depth,
                            engine_move_t *out, char *err, size_t err_len)
{
    (void)self; (void)depth;
    char url[256];
    size_t n = (size_t)snprintf(url, sizeof(url), LICHESS_URL "/api/cloud-eval?multiPv=1&fen=");
    for (const char *c = fen; *c && n + 4 < sizeof(url); c++) {   /* FEN: only spaces need escaping */
        if (*c == ' ') { memcpy(url + n, "%20", 3); n += 3; }
        else url[n++] = *c;
    }
    url[n] = '\0';
    char *reply = malloc(REPLY_MAX);
    if (!reply) {
        snprintf(err, err_len, "out of memory");
        return false;
    }
    int status = hal_http_request("GET", url, NULL, NULL, NULL, reply, REPLY_MAX, TIMEOUT_MS);
    bool ok = lichess_cloud_eval_parse(status, reply, out, err, err_len);
    free(reply);
    return ok;
}

const engine_provider_t lichess_cloud_eval = { "lichess cloud", cloud_best_move, NULL };
