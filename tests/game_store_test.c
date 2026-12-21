// Tests for src/games/game_store: file numbering, replacing a game's file, and
// the PGN written, in a temporary TAB5_DATA_DIR.
#include "games/game_store.h"
#include "hal/storage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

static const char *read_game(const char *name)
{
    static char buf[4096];
    char path[512];
    game_store_path(name, path, sizeof(path));
    buf[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        buf[n] = '\0';
        fclose(f);
    }
    return buf;
}

static void play(cc_game_t *g, const char *const *uci, int n)
{
    for (int i = 0; i < n; i++) CHECK(cc_move_uci(g, uci[i], NULL, 0));
}

int main(void)
{
    char dir[] = "/tmp/game_store_test.XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("TAB5_DATA_DIR", dir, 1);
    CHECK(hal_storage_init());

    cc_game_t *g = cc_new();
    static const char *const mate[] = { "f2f3", "e7e5", "g2g4", "d8h4" };
    play(g, mate, 4);

    static const cc_pgn_tags_t tags = {
        .event = "Hot-seat game", .round = "-", .white = "White", .black = "Black",
    };
    char a[GAME_STORE_NAME_MAX] = "";
    CHECK(game_store_save(g, &tags, a));
    CHECK(strcmp(a, "game-0001.pgn") == 0);
    const char *pgn = read_game(a);
    static const char head[] = "[Event \"Hot-seat game\"]\n[Site \"Lichess-Tab5\"]\n[Date \"";
    CHECK(strncmp(pgn, head, sizeof(head) - 1) == 0);
    CHECK(strstr(pgn, "[Round \"-\"]\n[White \"White\"]\n[Black \"Black\"]\n[Result \"0-1\"]\n\n") != NULL);
    CHECK(strstr(pgn, "\n1. f3 e5 2. g4 Qh4# 0-1\n") != NULL);

    char b[GAME_STORE_NAME_MAX] = "";                 /* a second game gets the next number */
    cc_reset(g);
    static const char *const e4[] = { "e2e4" };
    play(g, e4, 1);
    CHECK(game_store_save(g, NULL, b));
    CHECK(strcmp(b, "game-0002.pgn") == 0);
    CHECK(strstr(read_game(b), "\n1. e4 *\n") != NULL);

    static const char *const e5[] = { "e7e5" };       /* saving again replaces the file */
    play(g, e5, 1);
    CHECK(game_store_save(g, NULL, b));
    CHECK(strcmp(b, "game-0002.pgn") == 0);
    CHECK(strstr(read_game(b), "\n1. e4 e5 *\n") != NULL);
    CHECK(strstr(read_game(a), "Qh4#") != NULL);       /* the first game is untouched */

    char tmp[512];                                      /* no temporary file left behind */
    game_store_path("game-0002.pgn.tmp", tmp, sizeof(tmp));
    CHECK(fopen(tmp, "r") == NULL);

    char c[GAME_STORE_NAME_MAX] = "";                 /* numbering continues after a gap */
    char p9[512];
    game_store_path("game-0009.pgn", p9, sizeof(p9));
    FILE *f = fopen(p9, "w");
    CHECK(f != NULL);
    if (f) fclose(f);
    CHECK(game_store_save(g, NULL, c));
    CHECK(strcmp(c, "game-0010.pgn") == 0);

    /* The list, newest first, and reading a game back. */
    char names[3][GAME_STORE_NAME_MAX];
    CHECK(game_store_list(names, 3) == 3);
    CHECK(strcmp(names[0], "game-0010.pgn") == 0 && strcmp(names[1], "game-0009.pgn") == 0 &&
          strcmp(names[2], "game-0002.pgn") == 0);
    CHECK(game_store_list(names, 2) == 2 && strcmp(names[1], "game-0009.pgn") == 0);
    char all[8][GAME_STORE_NAME_MAX];
    CHECK(game_store_list(all, 8) == 4 && strcmp(all[3], "game-0001.pgn") == 0);   /* no .tmp files */
    char text[2048];
    CHECK(game_store_read("game-0001.pgn", text, sizeof(text)) && strstr(text, "Qh4# 0-1") != NULL);
    CHECK(!game_store_read("game-0001.pgn", text, 20));      /* does not fit */
    CHECK(!game_store_read("game-0077.pgn", text, sizeof(text)));

    cc_free(g);
    char cmd[600];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0) printf("could not remove %s\n", dir);

    if (g_failures) {
        printf("%d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("all game_store tests passed\n");
    return 0;
}
