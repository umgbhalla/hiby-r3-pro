/* fake_output.h - an output.h for the engine tests: plays in simulated real time (or as fast as
 * it is fed), keeps every frame, and can be told to fail. */
#ifndef FAKE_OUTPUT_H
#define FAKE_OUTPUT_H
#include "output.h"

typedef struct fake_run { out_params p; int64_t at; } fake_run;  /* one out_start: where its frames begin */

output  *fake_new(double speed);         /* 0: no clock, delay is always 0. 20: twenty times real time */
/* frames that were really heard, in order. The number may be asked for at any time, the
 * frames may be read only after the engine is gone or stopped. */
int64_t  fake_heard(output *o, const int32_t **frames);
int      fake_runs(output *o, const fake_run **r);
void     fake_fail_write(output *o, int after_writes, int err);
void     fake_fail_start(output *o, int times, int err);
void     fake_allow_dsd(int dop, int native);
int      fake_violations(const output *o);
int      fake_halts(const output *o);
void     fake_stall(output *o, int ms);  /* the clock jumps: an underrun */
#endif
