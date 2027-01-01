/* settings.h - load, read, change and save settings.
 * File: <dir>/settings.txt, "name=value" lines. Unknown lines are kept as they are.
 * Save is temp file + fsync + rename + directory fsync, at most once per 2 s.
 * We never touch the stock /data/user.ini. Owner of the .c: core/services. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include "core_types.h"
#include "settings_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cfg_info {
    const char *name;
    int32_t     def, min, max;
} cfg_info;

/* Loads the file, clamps every value, cuts CFG_VOLUME to CFG_VOLUME_BOOT_MAX,
 * and sets CFG_LINEOUT to 0.
 * A missing or damaged file gives the defaults and still returns CORE_OK. */
int  cfg_init(const char *dir);
void cfg_close(void);                       /* saves what is pending */

/* Any thread, never blocks: one relaxed atomic load or store. */
int32_t cfg_get(cfg_id id);
int32_t cfg_set(cfg_id id, int32_t value);  /* clamps, marks dirty, returns the stored value */
const cfg_info *cfg_describe(cfg_id id);    /* NULL for a bad id */
void cfg_reset(void);                       /* everything back to the defaults */

/* Services thread only. cfg_flush(0) saves when something is dirty and 2 s have
 * passed since the first change; cfg_flush(1) saves now (before suspend, power off). */
int  cfg_flush(int now);

#ifdef __cplusplus
}
#endif
#endif
