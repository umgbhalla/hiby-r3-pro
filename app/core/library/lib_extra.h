/* lib_extra.h - what core/library offers beyond include/library.h, until the contract has it. */
#ifndef LIB_EXTRA_H
#define LIB_EXTRA_H

#include "library.h"

/* Song ids by number of plays, most first (ties: played more recently first). Never played
 * songs are left out. Returns the count copied, or CORE_ERR_*. Worker thread. */
int lib_most_played(library *l, core_id *out, int max);

/* Forgets a cancel that had no scan to stop. Call it when a scan is decided on, before its thread
 * starts: every lib_scan_cancel after that stops this scan, even before it has begun. */
void lib_scan_arm(library *l);

#endif
