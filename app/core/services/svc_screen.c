/* svc_screen.c - see svc_screen.h */
#include "svc_screen.h"

int svc_screen_level(int p)
{
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return p * 241 / 100 + 14;
}

void svc_screen_init(svc_screen *s, int percent, int dim_ms, int off_ms, int64_t now)
{
    s->percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    s->dim_percent = s->percent < 10 ? s->percent : 10;
    s->dim_ms = dim_ms < 0 ? 0 : dim_ms;
    s->off_ms = off_ms < 0 ? 0 : off_ms;
    s->last = now;
    s->state = SCREEN_ON;
}

int svc_screen_touch(svc_screen *s, int64_t now)
{
    int woke = s->state == SCREEN_OFF;
    s->state = SCREEN_ON;
    s->last = now;
    return woke;
}

void svc_screen_off(svc_screen *s) { s->state = SCREEN_OFF; }

int svc_screen_step(svc_screen *s, int64_t now, int hold)
{
    if (s->state != SCREEN_OFF) {
        int64_t idle = now - s->last;
        if (hold) { s->last = now; s->state = SCREEN_ON; }
        else if (s->off_ms && idle >= s->off_ms) s->state = SCREEN_OFF;
        else if (s->dim_ms && idle >= s->dim_ms) s->state = SCREEN_DIM;
        else s->state = SCREEN_ON;
    }
    return s->state == SCREEN_OFF ? 0 : svc_screen_level(s->state == SCREEN_DIM ? s->dim_percent : s->percent);
}

int64_t svc_screen_next(const svc_screen *s)
{
    int64_t dim = s->dim_ms && s->state == SCREEN_ON ? s->last + s->dim_ms : -1;
    int64_t off = s->off_ms && s->state != SCREEN_OFF ? s->last + s->off_ms : -1;
    return dim < 0 ? off : off < 0 || dim < off ? dim : off;
}
