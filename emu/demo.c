#include "panel.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
// A scrolling song list + a moving highlight, to exercise the panel and pacing.
static void fill(panel_t*p,int x,int y,int w,int h,uint32_t c){
  for(int j=y;j<y+h&&j<PANEL_H;j++) if(j>=0) for(int i=x;i<x+w&&i<PANEL_W;i++) if(i>=0) p->fb[j*PANEL_W+i]=c;
}
int main(void){
  panel_t p; memset(&p,0,sizeof p);
  panel_open("R3 Pro emu (esc=power  <-/-> track  space play  up/dn vol)");
  double scroll=0, last=panel_now(); int frames=0; double acc=0, fps=0;
  while(!p.quit){
    panel_poll(&p);
    double now=panel_now(), dt=now-last; last=now;
    if(p.keydown[KEY_NEXT]) scroll+=240*dt;
    if(p.keydown[KEY_PREV]) scroll-=240*dt;
    scroll+=30*dt; // gentle auto-scroll so motion is always visible
    for(int i=0;i<PANEL_W*PANEL_H;i++) p.fb[i]=0xff101216;
    fill(&p,0,0,PANEL_W,34,0xff1b1e26);           // status bar
    for(int row=0;row<16;row++){
      int y=40+row*40-((int)scroll%40);
      uint32_t bg=(row&1)?0xff15171d:0xff121419;
      fill(&p,0,y,PANEL_W,38,bg);
      fill(&p,12,y+14,10,10,0xff3aa0ff);          // track dot
      fill(&p,30,y+8,220,6,0xff2a2f3a);           // title bar
      fill(&p,30,y+22,140,5,0xff20242e);          // subtitle bar
    }
    if(p.touch){int x=p.tx,y=p.ty; fill(&p,x-8,y-8,16,16,0xff3aa0ff);} // touch marker
    panel_present(&p);
    frames++; acc+=dt; if(acc>=0.5){fps=frames/acc;frames=0;acc=0;printf("fps=%.1f scroll=%.0f\n",fps,scroll);fflush(stdout);}
  }
  panel_close(); return 0;
}
