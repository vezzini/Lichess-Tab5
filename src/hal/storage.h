// HAL: persistence. firmware -> NVS (encrypted) + LittleFS; sim -> files in ~/.tab5chess
// (M1 implements the files side: hal_storage_init and hal_storage_files_root.)
#pragma once
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/** Mount the file system (firmware: LittleFS on the "storage" partition,
 *  formatted on first use; sim: create the directory). Call once at start-up. */
bool hal_storage_init(void);

/** Small settings (keys up to 15 characters): NVS namespace "tab5" on the
 *  device, the file <files root>/<key> in the sim. get_str is false if the
 *  key was never set; an empty value counts as set. Values are not logged.
 *  NVS is not encrypted until M6. */
bool hal_storage_get_str(const char *key, char *out, size_t out_len);
bool hal_storage_set_str(const char *key, const char *value);
bool hal_storage_erase(const char *key);

/** Directory for files (saved PGNs, assets), without a trailing slash:
 *  "/littlefs" on the device; in the sim $TAB5_DATA_DIR, else $HOME/.tab5chess. */
const char *hal_storage_files_root(void);

#ifdef __cplusplus
}
#endif
