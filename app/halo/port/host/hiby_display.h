/* Host/tests display stub for the HiBy R3 Pro Halo port.
 * Mirrors app/halo/port/hiby_display.h (claude's device backend) exactly, plus host-only
 * inspection helpers at the end. build.sh puts this directory before app/halo/port for the
 * host target and for mips when the real hiby_display.c is absent.
 *
 * Coordinates passed to hiby_display_band are upright (0,0 = top left as the user sees it);
 * columns x0..x1 inclusive, rgb565 points at COLUMN 0 of row y, stride is in pixels. */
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

/* ---- Host stub only (not present in the device backend) ---- */
/* Upright logical RGB565 framebuffer: fb[y * 360 + x], y=0 top, x=0 left. */
const uint16_t *hiby_display_host_fb(void);
int hiby_display_host_sleeping(void);         /* 1 while asleep */
int hiby_display_host_backlight_level(void);  /* last backlight value, 0..255 */
unsigned hiby_display_host_invalidates(void); /* count of hiby_display_invalidate() calls */
#ifdef __cplusplus
}
#endif
#endif
