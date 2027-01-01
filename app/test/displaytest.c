/* On-device check of app/halo/port/hiby_display.c. Stop the installed app first (kill -STOP), resume it after.
 * displaytest          random bands, then compares the frame the panel was sent with an independent reference; then full-motion fps; then sleep
 * displaytest --lose   takes a buffer and exits without sending it (simulates a crash)
 * displaytest --start  sends START once, as a possible recovery
 * displaytest --probe  counts which buffers come back over 60 frames */
#define _GNU_SOURCE
#include "../halo/port/hiby_display.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
static uint16_t ref[480][360];
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static uint32_t x888(uint16_t c){int r=c>>11,g=c>>5&63,b=c&31;return (r<<3|r>>2)<<16|(g<<2|g>>4)<<8|(b<<3|b>>2);}
int main(int c,char**v){
  int f=open("/dev/fb0",O_RDWR),i=-1,z=0;
  if(c>1&&!strcmp(v[1],"--lose")){ int r=ioctl(f,0x80044660u,&i); printf("lost buffer %d rc=%d\n",i,r); return 0; }
  if(c>1&&!strcmp(v[1],"--start")){ printf("start rc=%d\n",ioctl(f,0x80044661u,&z)); usleep(60000); return 0; }
  if(c>1&&!strcmp(v[1],"--probe")){ int n[2]={0,0}; double t=now(); for(int k=0;k<60;k++){ i=-1; if(ioctl(f,0x80044660u,&i)||i<0||i>1)return 1; n[i]++; ioctl(f,0x80044661u,&z);} printf("probe index0=%d index1=%d %.1f fps\n",n[0],n[1],60/(now()-t)); return 0; }
  if(hiby_display_init())return 1;
  const uint32_t*m=mmap(0,1384448,PROT_READ,MAP_SHARED,f,0); srand(7); HibyDisplayStats s,p={0}; long bad=0; int checks=0;
  for(int k=0;k<400;k++){
    for(int q=rand()%4;q>=0;q--){ int y=rand()%480,h=1+rand()%60,x0=rand()%360,x1=x0+rand()%(360-x0); uint16_t col=rand(); if(y+h>480)h=480-y;
      for(int r=y;r<y+h;r++)for(int x=x0;x<=x1;x++)ref[r][x]=col^(rand()%5==0?0x1111:0);
      hiby_display_band(y,h,x0,x1,ref[y],360); }
    hiby_display_present(); hiby_display_stats(&s); int shown=s.index[1]!=p.index[1]; int sent=s.presents!=p.presents; p=s;
    if(sent&&k%10==0){ checks++; const uint32_t*b=m+shown*(692224/4); for(int y=0;y<480;y++)for(int x=0;x<360;x++)if((b[(479-y)*360+359-x]&0xffffff)!=x888(ref[y][x]))bad++; }
  }
  printf("random: presents=%u index0=%u index1=%u checks=%d wrong_pixels=%ld timeouts=%u\n",s.presents,s.index[0],s.index[1],checks,bad,s.eof_timeouts);
  double t=now(),conv=0,cp=0,wt=0; int n=0; for(;now()-t<4;n++){ for(int y=0;y<480;y++)for(int x=0;x<360;x++)ref[y][x]=((x+y+n*6)/40&1)?0x3c1f:0x10a6;
    double a=now(); hiby_display_band(0,480,0,359,ref[0],360); conv+=now()-a; hiby_display_present(); hiby_display_stats(&s); cp+=s.copy_ms; wt+=s.wait_ms; }
  printf("full motion incl. test pattern: %.1f fps convert=%.2fms copy=%.2fms wait=%.2fms\n",n/(now()-t),conv/n*1e3,cp/n,wt/n);
  int bl; FILE*q; hiby_display_sleep(1); usleep(300000); q=fopen("/sys/class/backlight/pwm-backlight.0/brightness","r"); if(fscanf(q,"%d",&bl)!=1)bl=-1; fclose(q); printf("asleep light=%d ",bl);
  ref[0][0]^=1; hiby_display_band(0,1,0,0,ref[0],360); hiby_display_sleep(0); hiby_display_present(); q=fopen("/sys/class/backlight/pwm-backlight.0/brightness","r"); if(fscanf(q,"%d",&bl)!=1)bl=-1; fclose(q); printf("awake light=%d\n",bl);
  return bad!=0; }
