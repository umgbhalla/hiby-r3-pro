/* output.h - everything between the engine and the ears.
 *
 * Two layers. out_sink_ops moves samples (ALSA, Bluetooth, USB, WAV file, null).
 * out_mixer_ops turns the DAC's knobs. The output object sits on both and is the only
 * code that may change volume, port or stream state. Tests replace both layers.
 *
 * HEARING SAFETY. The DAC volume is an attenuation in 0.5 dB steps: 0 is LOUDEST,
 * 255 is quietest. The kernel's own unmute job runs at every stream start and may write
 * a wrong, possibly loudest, volume after we set ours (device check S1). So:
 *   start = quiet volume, digital silence, wait, volume again, then fade in.
 * The state machine is in docs/design/CORE-SPEC.md, section 4. Owner: core/output. */
#ifndef OUTPUT_H
#define OUTPUT_H

#include "core_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- volume scale ------------------------------------------------------- */
#define OUT_ATT_QUIET 255  /* quietest register value. What every failure leads to */
#define OUT_ATT_LINE   12  /* fixed line-out level, -6 dB, as stock */

/* Volume 0..100 to the DAC attenuation register. The high-gain stock curve: 0 is 255,
 * 1 is 176, 50 is 50, 100 is 0. Low gain is 12 steps (6 dB) quieter.
 * Anything out of range is treated as silence, never as loud. */
static inline int out_volume_att(int percent, int high_gain)
{
    int att;
    if (percent <= 0 || percent > 100) return OUT_ATT_QUIET;
    if (percent <= 4)       att = 176 - 10 * (percent - 1);
    else if (percent <= 9)  att = 142 - 4 * (percent - 5);
    else if (percent <= 44) att = 124 - 2 * (percent - 10);
    else                    att = 100 - percent;
    if (!high_gain) att += 12;
    return att > OUT_ATT_QUIET ? OUT_ATT_QUIET : att;
}

/* ---- sample sinks ------------------------------------------------------- */
typedef struct out_params {
    out_mode mode;
    uint32_t rate;            /* frames per second on the wire */
    uint8_t  bits;            /* 16 or 24 for PCM */
    uint32_t period_frames;   /* in: wanted, out: what the device gave */
    uint32_t periods;
} out_params;

/* All calls come from one thread at a time. write() blocks for at most 2 s.
 * Input is stereo int32_t left-justified (PCM, DoP) or packed bytes (native DSD); the sink
 * converts to the device layout in a buffer it allocated in configure(). */
typedef struct out_sink_ops {
    const char *name;
    int  (*open)(void **st, const char *target);  /* card path, MAC, file name; may be NULL */
    int  (*configure)(void *st, out_params *p);   /* sets up and prepares; makes no sound */
    int  (*write)(void *st, const void *frames, int n);  /* frames taken or < 0 */
    int  (*delay)(void *st);                      /* frames written and not yet heard */
    int  (*drop)(void *st);                       /* stop now and discard; then configured, empty */
    int  (*drain)(void *st);                      /* play out what is queued, then stop */
    void (*close)(void *st);
} out_sink_ops;

extern const out_sink_ops out_sink_alsa;  /* target "0,0" PCM, "0,1" native DSD, "1,0" S/PDIF, "3,0" USB */
extern const out_sink_ops out_sink_bt;    /* target is the MAC; audio goes through a child process */
extern const out_sink_ops out_sink_wav;   /* tests and the host player: target is a file name */
extern const out_sink_ops out_sink_null;  /* tests: runs as fast as it is fed */
extern const out_sink_ops out_sink_paced; /* silent, at real speed, runs dry like a DAC: load tests on the device */

/* A write that returns CORE_ERR_IO after an underrun leaves the sink stopped. The output
 * must go through the whole safe start again: a restart also triggers the unmute job. */

/* ---- DAC knobs ---------------------------------------------------------- */
typedef struct out_mixer_ops {
    /* Finds the DAC. CORE_ERR_UNSAFE for an unknown family. */
    int  (*open)(void **st);
    /* Both channels. Writes the hardware even when the value is unchanged. */
    int  (*set_att)(void *st, int left, int right);   /* 0..255 each */
    int  (*set_port)(void *st, core_port port);       /* stream must be stopped. Blocks about 100 ms */
    int  (*set_filter)(void *st, int choice);         /* 0..7, CFG_FILTER */
    void (*close)(void *st);
} out_mixer_ops;

extern const out_mixer_ops out_mixer_es9218;  /* ALSA controls of card 0 */
extern const out_mixer_ops out_mixer_null;    /* no hardware */

/* ---- the output object -------------------------------------------------- */
typedef struct output output;

typedef enum out_state {
    OUT_CLOSED = 0,  /* no stream. Port off or idle, volume quiet */
    OUT_ARMING,      /* quiet volume set, stream opening */
    OUT_SETTLING,    /* stream runs on silence, waiting for the kernel unmute job */
    OUT_RUNNING,     /* audio passes. Fades happen here */
    OUT_FAULT        /* volume quiet, stream closed. Only out_close or a new route leaves it */
} out_state;

typedef struct out_config {
    const out_mixer_ops *mixer;      /* NULL: out_mixer_es9218 */
    const out_sink_ops  *test_sink;  /* not NULL: used for every port (WAV file, null) */
    const char          *test_target;
    int settle_ms;                   /* 0: the default, 150. Longer until device check S1 passes */
} out_config;

output *out_new(const out_config *c);
void    out_free(output *o);

/* -- control side. Any thread, serialised inside. May block up to 1 s; never from the UI. -- */

/* Stops the stream, goes quiet, switches, goes quiet again. target: MAC for Bluetooth, else NULL. */
int  out_route(output *o, core_port port, const char *target);
/* 0..100 after the cap (CFG_VOLUME_MAX) was applied by the caller. Anything else gives silence.
 * Louder moves at most 4 dB per 10 ms. Quieter is at once on the jacks. S/PDIF, USB and Bluetooth
 * carry the volume in the samples: there it is heard after what is queued, 0.19 s at most on S/PDIF
 * and USB. Never waits for the audio thread. CORE_ERR_UNSAFE: a DoP stream on a digital port cannot
 * carry this volume; it goes silent and has to be started again as PCM. */
int  out_set_volume(output *o, int percent, int high_gain, int balance);
int  out_set_filter(output *o, int choice);
/* Quiet at once, stop, drop what is queued. Used for pause, seek, skip and unplug.
 * *unheard gets the number of written frames that were not played. May be NULL. */
int  out_halt(output *o, int *unheard);
out_state out_get_state(const output *o);
core_port out_get_port(const output *o);

/* -- what fits -- */
/* The rate to send for a source rate: itself when the port can clock it, else the nearest
 * supported one of the same family (22050 gives 44100, 64000 gives 96000). */
uint32_t out_pick_rate(core_port port, uint32_t rate);
/* 1 when this DSD rate can go out in this mode on this port. Native is refused until D1 passes. */
int  out_dsd_ok(core_port port, out_mode mode, uint32_t dsd_rate);

/* -- audio thread only. No allocation, no locks held across a device write -- */
/* Opens and arms a stream. Returns when silence is running, volume is set, and the fade-in
 * is armed, about 200 ms. Same parameters and still running: returns at once (gapless). */
int  out_start(output *o, out_params *p);
/* Blocking. Returns n, or < 0 and the output is quiet and closed or in OUT_FAULT. */
int  out_write(output *o, const void *frames, int n);
int  out_finish(output *o);            /* end of the queue: play out, go quiet, stop */
int  out_delay(output *o);             /* frames written and not yet heard */

#ifdef __cplusplus
}
#endif
#endif
