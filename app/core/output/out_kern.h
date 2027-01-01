/* out_kern.h - the only door from this directory to the kernel's sound devices and the clock.
 * The tests put a mock kernel behind it. Private to core/output. */
#ifndef OUT_KERN_H
#define OUT_KERN_H

#include <stdint.h>

/* Every function returns a negative errno on failure, never sets errno for the caller. */
typedef struct out_kern {
    int     (*open)(const char *path);                  /* read-write, non-blocking, close-on-exec */
    int     (*close)(int fd);
    int     (*ioctl)(int fd, uint32_t req, void *arg);
    int     (*writei)(int fd, const void *buf, uint32_t frames);  /* frames taken */
    int     (*wait)(int fd, int ms);                    /* 1: room or an error to fetch, 0: time is up */
    int64_t (*now_us)(void);                            /* monotonic */
    void    (*sleep_us)(int us);
} out_kern;

extern const out_kern *out_kern_cur;   /* the real one unless a test changed it */

#endif
