/* out_internal.h - shared inside core/output only. */
#ifndef OUT_INTERNAL_H
#define OUT_INTERNAL_H

#include "output.h"

#define OUT_CHUNK 1024          /* frames handed to a sink at a time */
#define OUT_WAIT_MS 20          /* a sink write gives up waiting after this and returns 0 */

/* Sinks: CORE_ERR_IO means "underrun, the sink stopped" and nothing else. Any other error is final. */

/* ALSA */
int      out_alsa_find_usb(void);                     /* card number, or CORE_ERR_NOENT */
uint32_t out_alsa_probe_rates(const char *target);    /* bit i set: out_rates[i] works */
void     out_alsa_emergency_drop(void);               /* signal-safe */

#define OUT_NRATES 9
extern const uint32_t out_rates[OUT_NRATES];          /* what the FPGA can clock */
uint32_t out_default_period(uint32_t rate);

/* mixer */
void out_mixer_emergency(void);                       /* signal-safe */

/* Bluetooth */
int  out_bt_addr_ok(const char *mac);
void out_bt_set_program(const char *path, const char *conf);  /* tests only; NULL: the stock ones */

/* left-justified 32-bit to fewer bits, rounded, never wrapped */
static inline int32_t out_round(int32_t x, int drop)
{
    int32_t half = (int32_t)1 << (drop - 1);
    return (x > INT32_MAX - half ? INT32_MAX : x + half) >> drop;
}

#endif
