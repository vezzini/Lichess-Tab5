// Crash logging on the Tab5 (crash_log_esp.c).
#pragma once

/* First thing at start-up: notes whether the last start ended in a crash,
 * with the log lines kept from it, and keeps the log lines from now on. */
void crash_log_init(void);

/* Once the file system is up (root, or NULL without one): after a crash,
 * prints the report over USB and appends it to <root>/crash.log. */
void crash_log_save(const char *root);
