// lichess's cloud evaluation (GET /api/cloud-eval): positions someone has
// analysed on lichess, deep and instant, but only those (404 otherwise).
// Shared by the firmware and the simulator.
//
// It is an engine_provider_t, so the analysis can fall back to Stockfish
// (engine_fallback_t) for the positions lichess does not have. Anonymous:
// no token is sent.
#pragma once
#include "engine/engine.h"
#ifdef __cplusplus
extern "C" {
#endif

/** lichess's cloud eval; the depth asked for is ignored (lichess has what it
 *  has). Fails with "not in lichess's cloud" for a position it does not know. */
extern const engine_provider_t lichess_cloud_eval;

/** Read a reply: HTTP `status` (negative: no connection) and its body. True
 *  with the best move, the depth and the score (from white's side) in *out. */
bool lichess_cloud_eval_parse(int status, const char *body, engine_move_t *out, char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
