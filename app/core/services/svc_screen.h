/* svc_screen.h - brightness steps and when the screen dims and goes off. Pure sums, no hardware:
 * today app/halo/port/halo_system drives the backlight, and only one program may do that.
 * The UI can use this, or compare its own numbers with it. Settings for it are the UI's. */
#ifndef SVC_SCREEN_H
#define SVC_SCREEN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SVC_BACKLIGHT "/sys/class/backlight/pwm-backlight.0/brightness"   /* 0..255, 0 is off */

/* The stock curve: 0..100 percent becomes 14..255. 14 is the darkest level that is still on. */
int svc_screen_level(int percent);

typedef enum svc_screen_state { SCREEN_ON = 0, SCREEN_DIM, SCREEN_OFF } svc_screen_state;

typedef struct svc_screen {
    int      percent, dim_percent;
    int      dim_ms, off_ms;     /* after the last touch or key; 0: never */
    int64_t  last;
    svc_screen_state state;
} svc_screen;

void svc_screen_init(svc_screen *s, int percent, int dim_ms, int off_ms, int64_t now);
/* A key or touch. Returns 1 when it only woke the screen, and should do nothing else. */
int  svc_screen_touch(svc_screen *s, int64_t now);
void svc_screen_off(svc_screen *s);                         /* the power key */
/* Moves on. Gives the backlight level to set. hold: keep the screen on (charging clock, USB). */
int  svc_screen_step(svc_screen *s, int64_t now, int hold);
/* When to call again, -1 when nothing changes by itself. */
int64_t svc_screen_next(const svc_screen *s);

#ifdef __cplusplus
}
#endif
#endif
