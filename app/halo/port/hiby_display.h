/* HiBy R3 Pro display: RGB565 bands in, tear-free 60 fps out. Facts and numbers: docs/design/MEASURED-DISPLAY.md.
 * One thread, one program at a time. Coordinates are upright (0,0 = top left as the user sees it); rotation is done inside. */
#ifndef HIBY_DISPLAY_H
#define HIBY_DISPLAY_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define HIBY_W 360
#define HIBY_H 480

typedef struct { uint32_t presents, pixels, index[2], eof_timeouts; float copy_ms, wait_ms; } HibyDisplayStats; /* totals since init; *_ms = last present */

int  hiby_display_init(void);                 /* 0 on success, negative on error (reason on stderr) */
/* Rows y..y+rows-1, columns x0..x1 inclusive. rgb565 points at COLUMN 0 of row y; stride is in pixels. Unchanged pixels cost nothing later. */
void hiby_display_band(int y, int rows, int x0, int x1, const uint16_t *rgb565, int stride);
void hiby_display_present(void);              /* send everything since the last present as one frame; returns at once if nothing changed */
void hiby_display_invalidate(void);           /* framebuffer contents unknown (after SIGCONT): send everything next time */
void hiby_display_backlight(int level);       /* 0..255, remembered across sleep */
int  hiby_display_sleep(int on);              /* 1: light off, presents held back. 0: the light returns with the next present. Returns the old state */
void hiby_display_stats(HibyDisplayStats *out);
const uint32_t *hiby_display_shadow(void);    /* XRGB8888, rotated 180 degrees, 360x480: for screenshots */
#ifdef __cplusplus
}
#endif
#endif
