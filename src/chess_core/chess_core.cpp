// chess_core: C API over chess-library (third_party/chess-library/chess.hpp).
#include "chess_core.h"

#include <cstdio>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#if defined(ESP_PLATFORM)
/* RookAttacks + BishopAttacks are ~840 KB of zero-initialised tables: far more
 * than the P4's internal RAM. Put them in PSRAM (needs
 * CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y). */
#include "esp_attr.h"
#define CHESS_LIB_LARGE_TABLE EXT_RAM_BSS_ATTR
#endif
#include "third_party/chess-library/chess.hpp"

using namespace chess;

struct cc_game {
    Board board;
    std::string start_fen;              /* empty = standard start position */
    int start_fullmove = 1;
    bool start_black = false;           /* black to move at the start (FEN) */
    std::vector<Move> moves;
    std::vector<std::string> sans;
};

/* ---- conversions -------------------------------------------------------- */

static cc_piece_t to_cc(Piece p)
{
    if (p == Piece::NONE) return CC_EMPTY;
    /* chess-library and cc_piece_t both order P, N, B, R, Q, K; white first. */
    int base = p.color() == Color::WHITE ? CC_WP : CC_BP;
    return (cc_piece_t)(base + static_cast<int>(p.type().internal()));
}

static PieceType promo_type(cc_promo_t p)
{
    switch (p) {
    case CC_PROMO_N: return PieceType::KNIGHT;
    case CC_PROMO_B: return PieceType::BISHOP;
    case CC_PROMO_R: return PieceType::ROOK;
    case CC_PROMO_Q: return PieceType::QUEEN;
    default:         return PieceType::NONE;
    }
}

/* The square a move lands on as the user sees it: chess-library encodes
 * castling as "king takes own rook"; the UI and UCI use the king's target. */
static int ui_to(const Board &b, Move m)
{
    if (m.typeOf() == Move::CASTLING) {
        bool king_side = m.to() > m.from();
        return Square::castling_king_square(king_side, b.sideToMove()).index();
    }
    return m.to().index();
}

static Move find_move(const Board &b, int from, int to, cc_promo_t promo)
{
    Movelist list;
    movegen::legalmoves(list, b);
    for (const Move &m : list) {
        if (m.from().index() != from || ui_to(b, m) != to) continue;
        if (m.typeOf() == Move::PROMOTION) {
            if (promo == CC_PROMO_NONE || m.promotionType() != promo_type(promo)) continue;
        } else if (promo != CC_PROMO_NONE) {
            continue;
        }
        return m;
    }
    return Move(Move::NO_MOVE);
}

static void copy_out(const std::string &s, char *out, size_t len)
{
    if (!out || len == 0) return;
    size_t n = s.size() < len - 1 ? s.size() : len - 1;
    memcpy(out, s.data(), n);
    out[n] = '\0';
}

static void clear_history(cc_game *g)
{
    g->moves.clear();
    g->sans.clear();
    g->start_fullmove = (int)g->board.fullMoveNumber();
    g->start_black = g->board.sideToMove() == Color::BLACK;
}

static bool valid_sq(int sq) { return sq >= 0 && sq < 64; }

/* ---- lifecycle ---------------------------------------------------------- */

extern "C" cc_game_t *cc_new(void)
{
    cc_game *g = new (std::nothrow) cc_game();
    if (g) clear_history(g);
    return g;
}

extern "C" void cc_free(cc_game_t *g) { delete g; }

extern "C" void cc_reset(cc_game_t *g)
{
    g->board = Board();
    g->start_fen.clear();
    clear_history(g);
}

extern "C" bool cc_set_fen(cc_game_t *g, const char *fen)
{
    if (!fen) return false;
    Board b;
    try {
        if (!b.setFen(fen)) return false;
    } catch (...) {
        return false;
    }
    g->board = b;
    std::string norm = b.getFen();
    g->start_fen = norm == constants::STARTPOS ? std::string() : norm;
    clear_history(g);
    return true;
}

extern "C" void cc_get_fen(const cc_game_t *g, char *out, size_t len) { copy_out(g->board.getFen(), out, len); }

/* ---- position ----------------------------------------------------------- */

extern "C" cc_piece_t cc_piece_at(const cc_game_t *g, int sq)
{
    return valid_sq(sq) ? to_cc(g->board.at(Square(sq))) : CC_EMPTY;
}

extern "C" cc_color_t cc_side_to_move(const cc_game_t *g)
{
    return g->board.sideToMove() == Color::WHITE ? CC_WHITE : CC_BLACK;
}

extern "C" bool cc_in_check(const cc_game_t *g) { return g->board.inCheck(); }

extern "C" int cc_king_square(const cc_game_t *g, cc_color_t c)
{
    return g->board.kingSq(c == CC_WHITE ? Color::WHITE : Color::BLACK).index();
}

extern "C" uint64_t cc_legal_targets(const cc_game_t *g, int from)
{
    if (!valid_sq(from)) return 0;
    Movelist list;
    movegen::legalmoves(list, g->board);
    uint64_t mask = 0;
    for (const Move &m : list) {
        if (m.from().index() == from) mask |= 1ULL << ui_to(g->board, m);
    }
    return mask;
}

extern "C" bool cc_needs_promotion(const cc_game_t *g, int from, int to)
{
    if (!valid_sq(from) || !valid_sq(to)) return false;
    return find_move(g->board, from, to, CC_PROMO_Q).typeOf() == Move::PROMOTION;
}

/* ---- moves -------------------------------------------------------------- */

extern "C" bool cc_move(cc_game_t *g, int from, int to, cc_promo_t promo, char *san_out, size_t san_len)
{
    if (!valid_sq(from) || !valid_sq(to)) return false;
    Move m = find_move(g->board, from, to, promo);
    if (m == Move::NO_MOVE) return false;
    std::string san = uci::moveToSan(g->board, m);   /* SAN must be computed before the move */
    g->board.makeMove(m);
    g->moves.push_back(m);
    g->sans.push_back(san);
    copy_out(san, san_out, san_len);
    return true;
}

static int parse_sq(const char *s)
{
    if (s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8') return -1;
    return CC_SQ(s[0] - 'a', s[1] - '1');
}

extern "C" bool cc_move_uci(cc_game_t *g, const char *uci, char *san_out, size_t san_len)
{
    if (!uci) return false;
    size_t n = strlen(uci);
    if (n != 4 && n != 5) return false;
    int from = parse_sq(uci), to = parse_sq(uci + 2);
    if (from < 0 || to < 0) return false;
    cc_promo_t promo = CC_PROMO_NONE;
    if (n == 5) {
        switch (uci[4]) {
        case 'n': promo = CC_PROMO_N; break;
        case 'b': promo = CC_PROMO_B; break;
        case 'r': promo = CC_PROMO_R; break;
        case 'q': promo = CC_PROMO_Q; break;
        default: return false;
        }
    }
    return cc_move(g, from, to, promo, san_out, san_len);
}

extern "C" bool cc_move_san(cc_game_t *g, const char *san, char *san_out, size_t san_len)
{
    if (!san) return false;
    std::string s(san);
    while (!s.empty() && (s.back() == '!' || s.back() == '?')) s.pop_back();
    Move m;
    try {
        m = uci::parseSan(g->board, s);
    } catch (...) {
        return false;
    }
    if (m == Move::NO_MOVE) return false;
    Movelist legal;
    movegen::legalmoves(legal, g->board);
    if (std::find(legal.begin(), legal.end(), m) == legal.end()) return false;
    std::string out = uci::moveToSan(g->board, m);
    g->board.makeMove(m);
    g->moves.push_back(m);
    g->sans.push_back(out);
    copy_out(out, san_out, san_len);
    return true;
}

extern "C" bool cc_undo(cc_game_t *g)
{
    if (g->moves.empty()) return false;
    g->board.unmakeMove(g->moves.back());
    g->moves.pop_back();
    g->sans.pop_back();
    return true;
}

/* ---- history ------------------------------------------------------------ */

extern "C" int cc_ply_count(const cc_game_t *g) { return (int)g->moves.size(); }

extern "C" const char *cc_san_at(const cc_game_t *g, int ply)
{
    return ply >= 0 && ply < (int)g->sans.size() ? g->sans[ply].c_str() : nullptr;
}

extern "C" bool cc_uci_at(const cc_game_t *g, int ply, char *out, size_t len)
{
    if (ply < 0 || ply >= (int)g->moves.size()) return false;
    /* Replay to that ply so castling resolves to the king's target square. */
    Board b = g->start_fen.empty() ? Board() : Board(g->start_fen);
    for (int i = 0; i < ply; i++) b.makeMove(g->moves[i]);
    Move m = g->moves[ply];
    int from = m.from().index(), to = ui_to(b, m);
    char s[6] = { (char)('a' + CC_FILE(from)), (char)('1' + CC_RANK(from)),
                  (char)('a' + CC_FILE(to)),   (char)('1' + CC_RANK(to)), 0, 0 };
    if (m.typeOf() == Move::PROMOTION) {
        static const char p[] = "pnbrqk";
        s[4] = p[static_cast<int>(m.promotionType().internal())];
    }
    copy_out(s, out, len);
    return true;
}

extern "C" bool cc_last_move(const cc_game_t *g, int *from, int *to)
{
    if (g->moves.empty()) return false;
    Move m = g->moves.back();
    if (from) *from = m.from().index();
    if (to) {
        if (m.typeOf() == Move::CASTLING) {
            /* side that castled = the side NOT to move now */
            Color c = g->board.sideToMove() == Color::WHITE ? Color::BLACK : Color::WHITE;
            *to = Square::castling_king_square(m.to() > m.from(), c).index();
        } else {
            *to = m.to().index();
        }
    }
    return true;
}

extern "C" int cc_move_number_of(const cc_game_t *g, int ply)
{
    return g->start_fullmove + (ply + (g->start_black ? 1 : 0)) / 2;
}

/* ---- game state --------------------------------------------------------- */

extern "C" cc_status_t cc_status(const cc_game_t *g)
{
    switch (g->board.isGameOver().first) {
    case GameResultReason::CHECKMATE:             return CC_CHECKMATE;
    case GameResultReason::STALEMATE:             return CC_STALEMATE;
    case GameResultReason::INSUFFICIENT_MATERIAL: return CC_INSUFFICIENT;
    case GameResultReason::FIFTY_MOVE_RULE:       return CC_FIFTY_MOVES;
    case GameResultReason::THREEFOLD_REPETITION:  return CC_THREEFOLD;
    default:                                      return CC_ONGOING;
    }
}

extern "C" const char *cc_status_text(cc_status_t s)
{
    switch (s) {
    case CC_CHECKMATE:    return "Checkmate";
    case CC_STALEMATE:    return "Stalemate";
    case CC_INSUFFICIENT: return "Draw: insufficient material";
    case CC_FIFTY_MOVES:  return "Draw: fifty-move rule";
    case CC_THREEFOLD:    return "Draw: threefold repetition";
    default:              return "";
    }
}

extern "C" const char *cc_result(const cc_game_t *g)
{
    switch (cc_status(g)) {
    case CC_ONGOING:   return "*";
    case CC_CHECKMATE: return g->board.sideToMove() == Color::WHITE ? "0-1" : "1-0";
    default:           return "1/2-1/2";
    }
}

/* ---- PGN ---------------------------------------------------------------- */

static void tag(std::string &s, const char *name, const char *value, const char *dflt)
{
    s += '[';
    s += name;
    s += " \"";
    for (const char *p = value ? value : dflt; *p; p++) {
        if (*p == '"' || *p == '\\') s += '\\';   /* PGN string escaping */
        s += *p;
    }
    s += "\"]\n";
}

extern "C" size_t cc_export_pgn(const cc_game_t *g, const cc_pgn_tags_t *tags, char *out, size_t len)
{
    static const cc_pgn_tags_t none = {};
    const cc_pgn_tags_t *t = tags ? tags : &none;
    const char *result = t->result ? t->result : cc_result(g);

    std::string s;
    tag(s, "Event", t->event, "?");
    tag(s, "Site", t->site, "?");
    tag(s, "Date", t->date, "????.??.??");
    tag(s, "Round", t->round, "?");
    tag(s, "White", t->white, "?");
    tag(s, "Black", t->black, "?");
    tag(s, "Result", result, "*");
    if (!g->start_fen.empty()) {
        tag(s, "SetUp", "1", "1");
        tag(s, "FEN", g->start_fen.c_str(), "");
    }
    s += '\n';

    /* Movetext: "1. e4 e5 2. Nf3", or "5... Nc6" when the game starts with black. */
    std::string line;
    auto emit = [&](const std::string &tok) {
        if (!line.empty() && line.size() + 1 + tok.size() > 80) {
            s += line;
            s += '\n';
            line.clear();
        }
        if (!line.empty()) line += ' ';
        line += tok;
    };
    for (int i = 0; i < (int)g->sans.size(); i++) {
        bool white_move = ((i + (g->start_black ? 1 : 0)) % 2) == 0;
        int num = cc_move_number_of(g, i);
        if (white_move) {
            emit(std::to_string(num) + ".");
        } else if (i == 0) {
            emit(std::to_string(num) + "...");
        }
        emit(g->sans[i]);
    }
    emit(result);
    s += line;
    s += '\n';

    copy_out(s, out, len);
    return s.size();
}

/* ---- PGN import --------------------------------------------------------- */

static void tag_value(const char *p, char *out, size_t len)
{
    /* p points after the tag name: spaces, then "value" with \" and \\ escapes. */
    size_t n = 0;
    while (*p == ' ') p++;
    if (*p == '"') p++;
    for (; *p && *p != '"' && *p != '\n'; p++) {
        if (*p == '\\' && p[1]) p++;
        if (n + 1 < len) out[n++] = *p;
    }
    if (len) out[n] = '\0';
}

static bool is_result(const std::string &t)
{
    return t == "1-0" || t == "0-1" || t == "1/2-1/2" || t == "*";
}

extern "C" bool cc_import_pgn(cc_game_t *g, const char *pgn, cc_pgn_info_t *info, char *err, size_t err_len)
{
    cc_pgn_info_t tmp;
    if (!info) info = &tmp;
    memset(info, 0, sizeof(*info));
    if (err_len) err[0] = '\0';
    char fen[100] = "";
    const char *p = pgn;

    /* Tags: [Name "value"] lines, up to the movetext. */
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p != '[') break;
        p++;
        char name[16];
        size_t n = 0;
        while (*p && *p != ' ' && *p != ']' && *p != '\n') {
            if (n + 1 < sizeof(name)) name[n++] = *p;
            p++;
        }
        name[n] = '\0';
        if (!strcmp(name, "Event")) tag_value(p, info->event, sizeof(info->event));
        else if (!strcmp(name, "Site")) tag_value(p, info->site, sizeof(info->site));
        else if (!strcmp(name, "Date")) tag_value(p, info->date, sizeof(info->date));
        else if (!strcmp(name, "White")) tag_value(p, info->white, sizeof(info->white));
        else if (!strcmp(name, "Black")) tag_value(p, info->black, sizeof(info->black));
        else if (!strcmp(name, "Result")) tag_value(p, info->result, sizeof(info->result));
        else if (!strcmp(name, "FEN")) tag_value(p, fen, sizeof(fen));
        while (*p && *p != '\n') p++;
    }

    if (fen[0]) {
        if (!cc_set_fen(g, fen)) {
            snprintf(err, err_len, "the FEN tag is not valid");
            return false;
        }
    } else {
        cc_reset(g);
    }

    /* Movetext: move numbers, moves, comments, variations, NAGs, the result. */
    int depth = 0;                          /* inside ( ) */
    while (*p) {
        char c = *p;
        if (c == '{') {                     /* comment */
            while (*p && *p != '}') p++;
            if (*p) p++;
            continue;
        }
        if (c == ';') {                     /* comment to the end of the line */
            while (*p && *p != '\n') p++;
            continue;
        }
        if (c == '(') { depth++; p++; continue; }
        if (c == ')') { if (depth) depth--; p++; continue; }
        if (c == '[' && depth == 0) break;  /* the next game's tags */
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '.') { p++; continue; }
        std::string t;
        while (*p && !strchr(" \t\r\n{}();[", *p)) t += *p++;
        if (depth) continue;
        if (t[0] == '$') continue;          /* NAG */
        if (is_result(t)) break;
        size_t i = 0;                       /* "12." "12..." "12.e4" */
        while (i < t.size() && isdigit((unsigned char)t[i])) i++;
        if (i && i < t.size() && t[i] == '.') {
            while (i < t.size() && t[i] == '.') i++;
            t = t.substr(i);
        } else if (i == t.size()) {
            continue;                       /* a bare number */
        }
        if (t.empty()) continue;
        if (!cc_move_san(g, t.c_str(), NULL, 0)) {
            snprintf(err, err_len, "move %d: \"%s\" is not a legal move", cc_move_number_of(g, cc_ply_count(g)),
                     t.c_str());
            return false;
        }
    }
    return true;
}
