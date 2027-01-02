/* out_extra.h - calls the output offers beyond include/output.h. Public to the engine and player;
 * asked for in output.h, and then this part goes away. */
#ifndef OUT_EXTRA_H
#define OUT_EXTRA_H

#include "output.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Underruns since out_new, each followed by a full safe start. Any thread. */
uint32_t out_underruns(const output *o);

/* Writes the quietest volume to both channels and stops the stream. Only system calls, no locks:
 * safe in a signal handler. Does nothing before the DAC was opened. */
void out_emergency_quiet(void);

/* Calls out_emergency_quiet on SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGSEGV, SIGABRT, SIGBUS, SIGILL,
 * SIGFPE, SIGTRAP, SIGSYS and SIGXCPU, then lets the signal do what it did before. Install the program's own handlers first. */
int out_install_guard(void);

/* out_config.settle_ms = OUT_SETTLE_NONE: no leading silence, no fade, no waiting. For exact
 * comparisons on the host. Accepted only with out_sink_wav or out_sink_null. */
#define OUT_SETTLE_NONE (-1)

#ifdef __cplusplus
}
#endif
#endif
