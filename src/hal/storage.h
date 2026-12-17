// HAL: persistence. firmware -> NVS (encrypted) + LittleFS; sim -> files in ~/.tab5chess
#pragma once
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

bool hal_storage_get_str(const char *key, char *out, size_t out_len);
bool hal_storage_set_str(const char *key, const char *value);
bool hal_storage_erase(const char *key);

/** Path prefix for files (saved PGNs, assets): "/littlefs" or "~/.tab5chess". */
const char *hal_storage_files_root(void);

#ifdef __cplusplus
}
#endif
