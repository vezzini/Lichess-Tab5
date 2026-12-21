// chess_core: chess rules for the app, as a small C API over chess-library.
// Platform-independent (sim + firmware). Squares are 0..63, a1 = 0, b1 = 1, ..., h8 = 63.
// Castling is a king move (e1g1), as on the board and in lichess's UCI moves.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CC_EMPTY = 0,
    CC_WP, CC_WN, CC_WB, CC_WR, CC_WQ, CC_WK,
    CC_BP, CC_BN, CC_BB, CC_BR, CC_BQ, CC_BK,
} cc_piece_t;

typedef enum { CC_WHITE = 0, CC_BLACK = 1 } cc_color_t;

/* Promotion piece; CC_PROMO_NONE for every other move. */
typedef enum { CC_PROMO_NONE = 0, CC_PROMO_N, CC_PROMO_B, CC_PROMO_R, CC_PROMO_Q } cc_promo_t;

typedef enum {
    CC_ONGOING = 0,
    CC_CHECKMATE,        /* side to move is mated */
    CC_STALEMATE,
    CC_INSUFFICIENT,     /* insufficient material */
    CC_FIFTY_MOVES,
    CC_THREEFOLD,
} cc_status_t;

#define CC_SQ(file, rank) ((rank) * 8 + (file))   /* file, rank 0..7 */
#define CC_FILE(sq) ((sq) & 7)
#define CC_RANK(sq) ((sq) >> 3)
#define CC_SAN_MAX 12   /* longest SAN is "Qa1xb2+" style, 7 chars; with NUL and margin */

typedef struct cc_game cc_game_t;

cc_game_t *cc_new(void);                       /* standard start position */
void cc_free(cc_game_t *g);
void cc_reset(cc_game_t *g);                   /* back to the start position, history cleared */
bool cc_set_fen(cc_game_t *g, const char *fen);/* false (game unchanged) if the FEN is invalid */
void cc_get_fen(const cc_game_t *g, char *out, size_t len);

cc_piece_t cc_piece_at(const cc_game_t *g, int sq);
cc_color_t cc_side_to_move(const cc_game_t *g);
bool cc_in_check(const cc_game_t *g);
int  cc_king_square(const cc_game_t *g, cc_color_t c);

/* Bitmask of squares the piece on `from` can legally move to (bit n = square n). */
uint64_t cc_legal_targets(const cc_game_t *g, int from);
/* True if from->to is a legal pawn move that needs a promotion piece. */
bool cc_needs_promotion(const cc_game_t *g, int from, int to);

/* Play a move. Returns false (game unchanged) if illegal. On success, writes the
 * SAN (e.g. "Nf3", "O-O", "exd8=Q#") to san_out if it is not NULL. */
bool cc_move(cc_game_t *g, int from, int to, cc_promo_t promo, char *san_out, size_t san_len);
/* Same, from UCI text ("e2e4", "e7e8q", "e1g1"), as lichess sends moves. */
bool cc_move_uci(cc_game_t *g, const char *uci, char *san_out, size_t san_len);
/* A move in SAN ("Nf3", "exd5", "O-O", "e8=Q+"; "!" and "?" are ignored). */
bool cc_move_san(cc_game_t *g, const char *san, char *san_out, size_t san_len);
bool cc_undo(cc_game_t *g);                    /* false if there is no move to take back */

int  cc_ply_count(const cc_game_t *g);         /* half-moves played since the start/FEN */
const char *cc_san_at(const cc_game_t *g, int ply);   /* NULL if out of range */
bool cc_uci_at(const cc_game_t *g, int ply, char *out, size_t len);
bool cc_last_move(const cc_game_t *g, int *from, int *to);   /* false before the first move */
/* Full-move number of ply `ply` (1 for 1. e4 ... e5), allowing for a FEN start. */
int  cc_move_number_of(const cc_game_t *g, int ply);

cc_status_t cc_status(const cc_game_t *g);
const char *cc_status_text(cc_status_t s);     /* "Checkmate", "Stalemate", ... */
/* "1-0", "0-1", "1/2-1/2", or "*" while the game is on. */
const char *cc_result(const cc_game_t *g);

typedef struct {
    const char *event, *site, *date, *round, *white, *black;   /* NULL -> "?" ("????.??.??" for date) */
    const char *result;   /* NULL -> from the position (cc_result); set it for a resignation, a timeout... */
} cc_pgn_tags_t;

/* Write the game as PGN (tags, then movetext wrapped at 80 columns, then the
 * result). Returns the length needed excluding the NUL; output is truncated
 * (but NUL-terminated) if `len` is too small. tags may be NULL. */
size_t cc_export_pgn(const cc_game_t *g, const cc_pgn_tags_t *tags, char *out, size_t len);

/* The tags read back from a PGN ("" for those it does not have). */
typedef struct {
    char event[64], site[64], date[16], white[48], black[48], result[8];
} cc_pgn_info_t;

/* Read the first game of a PGN into g: its tags into *info (may be NULL),
 * then its moves from the standard position or the FEN tag. Comments, NAGs
 * and variations are skipped. False with a reason in err (g then holds the
 * moves up to the bad one) if the FEN or a move is not valid. */
bool cc_import_pgn(cc_game_t *g, const char *pgn, cc_pgn_info_t *info, char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
