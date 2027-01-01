#include "panel.h"
#include <SDL.h>
#include <string.h>
static SDL_Window *win; static SDL_Renderer *ren; static SDL_Texture *tex;
static double t0;
void panel_open(const char *title){
  SDL_Init(SDL_INIT_VIDEO);
  win=SDL_CreateWindow(title,SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,PANEL_W*2,PANEL_H*2,SDL_WINDOW_ALLOW_HIGHDPI);
  ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
  SDL_RenderSetLogicalSize(ren,PANEL_W,PANEL_H);
  tex=SDL_CreateTexture(ren,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,PANEL_W,PANEL_H);
  t0=SDL_GetPerformanceCounter()/(double)SDL_GetPerformanceFrequency();
}
double panel_now(void){ return SDL_GetPerformanceCounter()/(double)SDL_GetPerformanceFrequency()-t0; }
void panel_present(panel_t *p){
  SDL_UpdateTexture(tex,NULL,p->fb,PANEL_W*4);
  SDL_RenderClear(ren); SDL_RenderCopy(ren,tex,NULL,NULL); SDL_RenderPresent(ren);
}
static int mapkey(SDL_Keycode k){
  switch(k){case SDLK_ESCAPE:return KEY_POWER;case SDLK_LEFT:return KEY_PREV;
  case SDLK_SPACE:return KEY_PLAY;case SDLK_RIGHT:return KEY_NEXT;
  case SDLK_UP:return KEY_VOLUP;case SDLK_DOWN:return KEY_VOLDN;default:return -1;}
}
void panel_poll(panel_t *p){
  SDL_Event e;
  while(SDL_PollEvent(&e)){
    if(e.type==SDL_QUIT) p->quit=1;
    else if(e.type==SDL_KEYDOWN||e.type==SDL_KEYUP){int k=mapkey(e.key.keysym.sym); if(k>=0)p->keydown[k]=(e.type==SDL_KEYDOWN);}
    else if(e.type==SDL_MOUSEBUTTONDOWN&&e.button.button==SDL_BUTTON_LEFT){p->touch=1;p->tx=e.button.x;p->ty=e.button.y;}
    else if(e.type==SDL_MOUSEBUTTONUP&&e.button.button==SDL_BUTTON_LEFT){p->touch=0;}
    else if(e.type==SDL_MOUSEMOTION&&p->touch){p->tx=e.motion.x;p->ty=e.motion.y;}
  }
}
void panel_close(void){ SDL_DestroyTexture(tex);SDL_DestroyRenderer(ren);SDL_DestroyWindow(win);SDL_Quit(); }
