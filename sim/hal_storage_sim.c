// HAL storage for the simulator and tests: files under $TAB5_DATA_DIR, else
// $HOME/.tab5chess.
#include "hal/storage.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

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
