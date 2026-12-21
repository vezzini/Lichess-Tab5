#include "games/game_store.h"
#include "hal/storage.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define DIR_NAME "games"

static void dir_path(char *out, size_t len)
{
    snprintf(out, len, "%s/" DIR_NAME, hal_storage_files_root());
}

void game_store_path(const char *name, char *out, size_t len)
{
    snprintf(out, len, "%s/" DIR_NAME "/%s", hal_storage_files_root(), name);
}

/* Highest NNNN among game-NNNN.pgn in the directory, 0 if none. */
static int highest_number(const char *dir)
{
    int best = 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        int n;
        char tail[8];
        if (sscanf(e->d_name, "game-%d.%7s", &n, tail) == 2 && strcmp(tail, "pgn") == 0 && n > best)
            best = n;
    }
    closedir(d);
    return best;
}

/* "2026.12.19" once the clock is set (SNTP), else the PGN "unknown" date. */
static void pgn_date(char *out, size_t len)
{
    time_t now = time(NULL);
    struct tm tm;
    if (now > 0 && localtime_r(&now, &tm) && tm.tm_year + 1900 >= 2025)
        strftime(out, len, "%Y.%m.%d", &tm);
    else
        snprintf(out, len, "????.??.??");
}

bool game_store_save(const cc_game_t *g, const cc_pgn_tags_t *tags_in, char name[GAME_STORE_NAME_MAX])
{
    char dir[256];
    dir_path(dir, sizeof(dir));
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) return false;
    if (name[0] == '\0')
        snprintf(name, GAME_STORE_NAME_MAX, "game-%04d.pgn", highest_number(dir) + 1);

    char date[16];
    pgn_date(date, sizeof(date));
    cc_pgn_tags_t tags = { 0 };
    if (tags_in) tags = *tags_in;
    if (!tags.site) tags.site = "Lichess-Tab5";
    if (!tags.date) tags.date = date;
    size_t need = cc_export_pgn(g, &tags, NULL, 0) + 1;
    char *pgn = malloc(need);
    if (!pgn) return false;
    cc_export_pgn(g, &tags, pgn, need);

    char path[300], tmp[310];
    game_store_path(name, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    bool ok = f != NULL;
    if (ok) {
        size_t n = strlen(pgn);
        ok = fwrite(pgn, 1, n, f) == n;
        ok = (fclose(f) == 0) && ok;
    }
    free(pgn);
    if (ok) {
        ok = rename(tmp, path) == 0;  /* replaces atomically (POSIX, LittleFS) */
    }
    if (!ok) remove(tmp);
    return ok;
}

static int number_of(const char *name)
{
    int n;
    char tail[8];
    return sscanf(name, "game-%d.%7s", &n, tail) == 2 && strcmp(tail, "pgn") == 0 ? n : -1;
}

static int newest_first(const void *a, const void *b)
{
    return number_of((const char *)b) - number_of((const char *)a);
}

int game_store_list(char names[][GAME_STORE_NAME_MAX], int max)
{
    char dir[256];
    dir_path(dir, sizeof(dir));
    DIR *d = opendir(dir);
    if (!d || max <= 0) {
        if (d) closedir(d);
        return 0;
    }
    /* Keep the `max` highest numbers seen (the directory is in no order). */
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        int n = number_of(e->d_name);
        if (n < 0 || strlen(e->d_name) >= GAME_STORE_NAME_MAX) continue;
        if (count < max) {
            memcpy(names[count++], e->d_name, strlen(e->d_name) + 1);   /* fits: checked above */
        } else {
            int low = 0;                        /* replace the oldest kept */
            for (int i = 1; i < count; i++)
                if (number_of(names[i]) < number_of(names[low])) low = i;
            if (n > number_of(names[low])) memcpy(names[low], e->d_name, strlen(e->d_name) + 1);
        }
    }
    closedir(d);
    qsort(names, (size_t)count, GAME_STORE_NAME_MAX, newest_first);
    return count;
}

bool game_store_read(const char *name, char *out, size_t len)
{
    char path[300];
    game_store_path(name, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f || len == 0) {
        if (f) fclose(f);
        return false;
    }
    size_t n = fread(out, 1, len - 1, f);
    bool whole = n < len - 1 || fgetc(f) == EOF;
    bool ok = !ferror(f) && whole;
    fclose(f);
    out[n] = '\0';
    return ok;
}
