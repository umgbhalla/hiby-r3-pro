/* mock_kernel.h - a small model of the R3 Pro's sound kernel, behind out_kern.
 *
 * It models what docs/re/k05, k07, k09, k10 and p36 found: the register tables loaded at a port
 * change, the unmute job after every stream start that may write the loudest volume, a hardware
 * pointer that moves once per period, the 127-period DMA limit, and underruns. And it has an ear: it
 * plays every frame through the registers of that moment and remembers the loudest it got.
 * Nothing here was measured on the device. */
#ifndef MOCK_KERNEL_H
#define MOCK_KERNEL_H

#include <stdint.h>
#include "../out_kern.h"

typedef enum { MOCK_ES9218 = 0, MOCK_ES9219, MOCK_CS43131 } mock_dac;
typedef enum {
    MOCK_JOB_LOUDEST = 0,   /* the suspected bug: the unmute job writes 0 to both channels */
    MOCK_JOB_CACHED         /* as the kernel's author meant it: volume kept while muted, then restored */
} mock_job;

typedef struct mock_cfg {
    mock_dac dac;
    mock_job job;
    int      job_delay_us;  /* from the trigger to the job; 0: 500 */
    int      realtime;      /* 1: the real clock, for tests with threads */
    int      usb;           /* 1: a USB DAC is card 2: 44.1 to 96 kHz, 24-bit packed and 16-bit */
    int      fail_at;       /* n > 0: the nth call fails */
    int      fail_sticky;   /* and every later one */
    int      fail_err;      /* positive errno; 0: EIO */
} mock_cfg;

typedef enum {
    EV_ATT_L = 1, EV_ATT_R, EV_PORT, EV_FILTER, EV_OPEN, EV_CLOSE, EV_HWPARAMS, EV_START, EV_STOP,
    EV_JOB_UNMUTE, EV_JOB_MUTE, EV_SOUND   /* first write holding a sample that is not silence */
} mock_ev_type;
typedef struct { mock_ev_type type; int v; int64_t us; } mock_ev;

typedef struct mock_ear {
    int     min_att;        /* smallest attenuation met by any sample that was not silence; 999: none */
    int     peak;           /* largest |sample| >> 16 that came out of any port */
    int64_t frames;         /* frames played with sound in them */
    int64_t stale;          /* frames played that were never written: old data heard again */
    int64_t exposed_us;     /* time unmuted at less attenuation than the allowed one, in silence or not */
    int     broke;          /* a sample met less attenuation than allowed */
} mock_ear;

void mock_reset(const mock_cfg *c);              /* also installs it as out_kern_cur */
void mock_restore(void);
void mock_allow(int left, int right);            /* the least attenuation sound may meet from now on */
mock_ear mock_get_ear(void);
int  mock_calls(void);                           /* kernel calls so far */
int  mock_events(const mock_ev **e);
int  mock_quiet(void);                           /* 1: no stream runs, and the DAC is muted, off or at 254 up */
int  mock_running(void);
int  mock_filter(void);                          /* what the driver holds as digital filter, 0..7 */
int  mock_fds(void);                             /* open descriptors */
void mock_sleep(int us);                         /* let time pass */
void mock_fail_ctl(int after_us);                /* control writes fail from then on; below 0: no more */
void mock_stall(int us);                         /* the thread loses the CPU this long before every fourth control write */
int64_t mock_play_pos(void);                     /* frames the running stream has truly played */
int  mock_misclocked(void);                      /* a stream started at a rate the FPGA lacks */
/* everything played on the running port since the reset, as left-justified stereo */
int64_t mock_heard(const int32_t **f);
const uint8_t *mock_ring(int *bytes);            /* ring of the last opened stream */

#endif
