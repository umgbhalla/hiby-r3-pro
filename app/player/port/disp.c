#include "hw.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#define SW 360
#define SH 480
#define PXROW 360
#define FRAME 691200
#define GET_EMPTY_BUF 0x80044660u
#define START_DMA     0x80044661u
static int fd=-1;
static uint32_t *fbbase[2];
static uint32_t *shadow;
/* pending damage per hw buffer, in fb coords; empty when x1>x2 */
static int px1[2]={1,1},py1[2]={0,0},px2[2]={0,0},py2[2]={0,0};
static volatile sig_atomic_t alarmed=0;
static void dump_usr1(int s){(void)s; int f=open("/tmp/player.fb",O_WRONLY|O_CREAT|O_TRUNC,0644); if(f>=0){ ssize_t w=write(f,shadow,FRAME); (void)w; close(f);} } static void onalarm(int s){(void)s;alarmed=1;}

uint32_t hw_tick_ms(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint32_t)(t.tv_sec*1000u + t.tv_nsec/1000000u); }

static void mark(int x1,int y1,int x2,int y2){
  for(int b=0;b<2;b++){
    if(px1[b]>px2[b]){ px1[b]=x1;py1[b]=y1;px2[b]=x2;py2[b]=y2; }
    else { if(x1<px1[b])px1[b]=x1; if(y1<py1[b])py1[b]=y1; if(x2>px2[b])px2[b]=x2; if(y2>py2[b])py2[b]=y2; }
  }
}
static void present(void){
  sigset_t b,o; sigemptyset(&b); sigaddset(&b,SIGINT);sigaddset(&b,SIGTERM);sigaddset(&b,SIGHUP);
  sigprocmask(SIG_BLOCK,&b,&o);
  int idx=0; alarmed=0; alarm(2);
  int r=ioctl(fd,GET_EMPTY_BUF,&idx); alarm(0);
  if(r!=0||alarmed||idx<0||idx>1){ sigprocmask(SIG_SETMASK,&o,NULL); return; }
  if(px1[idx]<=px2[idx]){
    int x1=px1[idx],y1=py1[idx],x2=px2[idx],y2=py2[idx];
    if(x1<0)x1=0; if(y1<0)y1=0; if(x2>=SW)x2=SW-1; if(y2>=SH)y2=SH-1;
    for(int y=y1;y<=y2;y++){ int off=y*PXROW+x1; memcpy((void*)(fbbase[idx]+off),shadow+off,(x2-x1+1)*4); }
    px1[idx]=1;px2[idx]=0; /* clear */
  }
  int z=0; ioctl(fd,START_DMA,&z);
  sigprocmask(SIG_SETMASK,&o,NULL);
}
static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map){
  uint32_t *src=(uint32_t*)px_map; int aw=area->x2-area->x1+1;
  for(int y=area->y1;y<=area->y2;y++) for(int x=area->x1;x<=area->x2;x++)
    shadow[(SH-1-y)*PXROW+(SW-1-x)] = src[(y-area->y1)*aw+(x-area->x1)];
  mark(SW-1-area->x2, SH-1-area->y2, SW-1-area->x1, SH-1-area->y1);
  if(lv_display_flush_is_last(disp)) present();
  lv_display_flush_ready(disp);
}
void disp_init(void){
  fd=open("/dev/fb0",O_RDWR); if(fd<0){ LV_LOG_ERROR("fb0 open"); exit(2);}  
  struct fb_fix_screeninfo fx; if(ioctl(fd,FBIOGET_FSCREENINFO,&fx)||fx.smem_len/2<FRAME){ LV_LOG_ERROR("finfo"); exit(4);}
  void*m=mmap(NULL,fx.smem_len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
  if(m==MAP_FAILED){ LV_LOG_ERROR("mmap"); exit(3);}  
  fbbase[0]=(uint32_t*)m; fbbase[1]=(uint32_t*)((char*)m+fx.smem_len/2); /* 692224, not FRAME: else buffer 1 shows shifted 256 px */
  shadow=malloc(FRAME); memset(shadow,0xee,FRAME);
  struct sigaction al; memset(&al,0,sizeof al); al.sa_handler=onalarm; sigaction(SIGALRM,&al,NULL);
  struct sigaction u1; memset(&u1,0,sizeof u1); u1.sa_handler=dump_usr1; sigaction(SIGUSR1,&u1,NULL);
  lv_display_t *disp=lv_display_create(SW,SH);
  lv_display_set_flush_cb(disp,flush_cb);
  static uint32_t b1[SW*SH/8], b2[SW*SH/8];
  lv_display_set_buffers(disp,b1,b2,sizeof b1,LV_DISPLAY_RENDER_MODE_PARTIAL);
}
