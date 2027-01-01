#ifndef PANEL_H_GUARD
#define PANEL_H_GUARD
#include <stdint.h>
#define PANEL_W 360
#define PANEL_H 480
// key codes mirror the device evdev names we will map later
enum { KEY_POWER, KEY_PREV, KEY_PLAY, KEY_NEXT, KEY_VOLUP, KEY_VOLDN, KEY_COUNT };
typedef struct {
  uint32_t fb[PANEL_W*PANEL_H];   // XRGB8888, what the UI draws into
  int keydown[KEY_COUNT];
  int touch, tx, ty;              // single-finger (GT911): touch=1 while pressed
  int quit;
} panel_t;
// backend: present(), poll input, block until next 60Hz TE tick
void panel_open(const char *title);
void panel_present(panel_t *p);   // push fb to screen, latch at next "TE"
void panel_poll(panel_t *p);
double panel_now(void);
void panel_close(void);
#endif // PANEL_H_GUARD
