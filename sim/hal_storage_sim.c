// HAL storage for the simulator and tests: files under $TAB5_DATA_DIR, else
// $HOME/.tab5chess.
#include "hal/storage.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char s_root[512];

bool hal_storage_init(void)
{
    const char *dir = getenv("TAB5_DATA_DIR");
    if (dir && *dir) {
        snprintf(s_root, sizeof(s_root), "%s", dir);
    } else {
        const char *home = getenv("HOME");
        snprintf(s_root, sizeof(s_root), "%s/.tab5chess", home && *home ? home : ".");
    }
    if (mkdir(s_root, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "storage: cannot create %s\n", s_root);
        return false;
    }
    return true;
}

const char *hal_storage_files_root(void)
{
    return s_root;
}

/* Settings: one file per key, readable only by the user. */
static bool key_path(const char *key, char *out, size_t len)
{
    if (!s_root[0] || !key[0] || strchr(key, '/') || strchr(key, '.')) return false;
    snprintf(out, len, "%s/%s", s_root, key);
    return true;
}

bool hal_storage_get_str(const char *key, char *out, size_t out_len)
{
    char path[600];
    if (!out_len || !key_path(key, path, sizeof(path))) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    size_t n = fread(out, 1, out_len - 1, f);
    fclose(f);
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = '\0';
    return true;
}

bool hal_storage_set_str(const char *key, const char *value)
{
    char path[600], tmp[610];
    if (!key_path(key, path, sizeof(path))) return false;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return false;
    chmod(tmp, 0600);
    bool ok = fputs(value, f) >= 0 && fputc('\n', f) != EOF;
    ok = fclose(f) == 0 && ok;
    return ok && rename(tmp, path) == 0;
}

bool hal_storage_erase(const char *key)
{
    char path[600];
    return key_path(key, path, sizeof(path)) && (unlink(path) == 0 || errno == ENOENT);
}
