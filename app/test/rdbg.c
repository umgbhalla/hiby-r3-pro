/* rdbg v3: R3 Pro on-device debug UI.
 * One composited present per loop, only changed pixels reach the (uncached) framebuffer, anti-aliased shapes,
 * event-driven loop, idle/manual sleep (backlight off, no drawing).
 * --duration N : run N s then restore (0 = forever).  --idle N : sleep after N s idle (default 30, 0 = never).
 * Display only: no on-screen controls. Any touch or key wakes it. Power: short press sleeps, 2 s hold powers off.
 * Every button is logged with its hold time and lights the status LED in its own colour while held.
 * SIGUSR1 dumps the composited frame to /tmp/rdbg.fb, SIGUSR2 (or --bench) runs the FPS test and shows the result for 30 s. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <math.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <spawn.h>
#include "font.h"

#define SW 360
#define SH 480
#define FRAME (SW*SH*4)
#define GET_EMPTY_BUF 0x80044660u
#define START_DMA     0x80044661u
#define BLPATH "/sys/class/backlight/pwm-backlight.0/brightness"
#define PS "/sys/class/power_supply/"
_Static_assert(sizeof(struct input_event)==16,"evdev ABI");

static int fd=-1, saved_bl=120;
static uint32_t *fbbase[2];
static uint32_t *scene;    /* what the UI draws into */
static uint32_t *shadow;   /* rotated frame that should be on the panel */
static uint32_t *hw[2];    /* cached copy of what each framebuffer holds */
static int hwvalid[2];
static volatile sig_atomic_t dumpflag, quitsig, resumed, benchsig;

static double now_s(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static int rdint(const char*p){FILE*f=fopen(p,"r");if(!f)return -1;int v=-1;if(fscanf(f,"%d",&v)!=1)v=-1;fclose(f);return v;}
static void rdstr(const char*p,char*o,int n){o[0]=0;FILE*f=fopen(p,"r");if(!f)return;if(fgets(o,n,f))o[strcspn(o,"\n")]=0;fclose(f);}
static void set_bl(int v){FILE*f=fopen(BLPATH,"w");if(!f)return;fprintf(f,"%d",v<0?0:v>255?255:v);fclose(f);}
static void onsig(int s){quitsig=s;}
static void onusr1(int s){(void)s;dumpflag=1;}
static void onalarm(int s){(void)s;}
static void onusr2(int s){(void)s;benchsig=1;}
static void oncont(int s){(void)s;resumed=1;} /* another program may have drawn while we were stopped */

/* ---- buttons and status LED ---- */
static const struct{int code;const char*name;unsigned char r,g,b,w;}BTN[]={ /* LED colour while held */
  {KEY_POWER,"Power",255,0,0,0},{KEY_PREVIOUSSONG,"Previous",255,0,255,0},{KEY_PLAYPAUSE,"Play",0,255,0,0},
  {KEY_NEXTSONG,"Next",0,0,255,0},{KEY_VOLUMEUP,"Volume up",0,0,0,255},{KEY_VOLUMEDOWN,"Volume down",255,160,0,0}};
enum{NBTN=sizeof BTN/sizeof*BTN};
static double btn_t[NBTN]; static int btn_seen[NBTN],btn_last=-1,led_idle=-1,led_err;
#define LEDPAT "/sys/bus/i2c/devices/2-0030/led_pattern"
static int wrint(const char*p,int v){ char b[16]; int n=snprintf(b,sizeof b,"%d\n",v),f=open(p,O_WRONLY|O_CLOEXEC); if(f<0)return -1; int r=(int)write(f,b,n); close(f); return r==n?0:-1; }
static void led_rgbw(int r,int g,int b,int w){ /* pattern 0 stops the LED engines, then the channels follow brightness */
  int e=wrint(LEDPAT,0); e|=wrint("/sys/class/leds/R/brightness",r); e|=wrint("/sys/class/leds/G/brightness",g);
  e|=wrint("/sys/class/leds/B/brightness",b); e|=wrint("/sys/class/leds/W/brightness",w); led_err=e; }
static void led_restore(void){ led_rgbw(0,0,0,0); if(led_idle>0)led_err|=wrint(LEDPAT,led_idle); }
static int btn_index(int code){ for(int i=0;i<NBTN;i++)if(BTN[i].code==code)return i; return -1; }
static int btn_count(void){ int n=0; for(int i=0;i<NBTN;i++)n+=btn_seen[i]; return n; }

/* ---- drawing: logical coords in, panel is mounted rotated 180 ---- */
static inline uint32_t mix(uint32_t o,uint32_t n,int a){ /* a 0..255 */
  a+=a>>7; uint32_t rb=o&0xff00ff,g=o&0x00ff00;
  rb+=(((n&0xff00ff)-rb)*a)>>8; g+=(((n&0x00ff00)-g)*a)>>8;
  return (rb&0xff00ff)|(g&0x00ff00); }
static inline uint32_t* at(uint32_t*b,int x,int y){return &b[(SH-1-y)*SW+(SW-1-x)];}
static void blend(uint32_t*b,int x,int y,uint32_t c,int a){ if(a<=0||x<0||y<0||x>=SW||y>=SH)return; uint32_t*p=at(b,x,y); *p=a>=255?c:mix(*p,c,a); }
/* Rounded rect. Edge pixels get analytic coverage from the signed distance to the outline. r=h/2 gives a pill, r=w/2=h/2 a disc. */
static void rrect(uint32_t*b,int x,int y,int w,int h,float r,uint32_t c){
  float hx=w*.5f,hy=h*.5f; if(r>hx)r=hx; if(r>hy)r=hy; int ri=(int)ceilf(r);
  for(int j=0;j<h;j++){ int cy=j<ri||j>=h-ri;
    for(int i=0;i<w;i++){ int a=255;
      if(cy&&(i<ri||i>=w-ri)){ float qx=fabsf(i+.5f-hx)-(hx-r),qy=fabsf(j+.5f-hy)-(hy-r);
        if(qx>0&&qy>0){ float cov=r-sqrtf(qx*qx+qy*qy)+.5f; a=cov<=0?0:cov>=1?255:(int)(cov*255+.5f); } }
      blend(b,x+i,y+j,c,a); } } }
static int text(int x,int y,const char*s,uint32_t col,const Font*f){
  for(;*s;s++){ int c=(unsigned char)*s; if(c<32||c>126)c=32; c-=32; const unsigned char*g=f->a+c*f->w*f->h;
    for(int j=0;j<f->h;j++)for(int i=0;i<f->w;i++)blend(scene,x+i,y+j,col,g[j*f->w+i]);
    x+=f->adv[c]; } return x; }
static int textw(const char*s,const Font*f){int w=0;for(;*s;s++){int c=(unsigned char)*s;if(c<32||c>126)c=32;w+=f->adv[c-32];}return w;}

/* ---- damage and present ----
 * One frame in flight. The kernel queue is not a FIFO: with both buffers queued it sends buffer 0 first even if buffer 1
 * is older, so the screen would step back. The lcdc interrupt count goes up when a transfer has finished. */
static int irqfd=-1,inflight,idxhist[2]; static long eof0; static double t_start,xfer_max,xfer_sum; static long xfer_n,xfer_lost;
static long irq_count(const char*name){ char b[4096]; int n=irqfd<0?-1:(int)pread(irqfd,b,sizeof b-1,0); if(n<=0)return -1; b[n]=0;
  char*p=strstr(b,name); if(!p)return -1; while(p>b&&p[-1]!='\n')p--; p=strchr(p,':'); return p?strtol(p+1,0,10):-1; }
static long eof_count(void){return irq_count("lcdc");}
static double copy_s; /* time spent writing the framebuffer */
static int busy(void){ if(!inflight)return 0; double dt=now_s()-t_start; long c=eof_count();
  if(c>=0&&c!=eof0){ inflight=0; xfer_n++; xfer_sum+=dt; if(dt>xfer_max)xfer_max=dt; return 0; }
  if(dt>0.1){ inflight=0; if(c>=0)xfer_lost++; return 0; } return 1; }
typedef struct{int x1,y1,x2,y2;}R;
#define NONE ((R){SW,SH,-1,-1})
static R pend, owed[2];
static void grow(R*r,int x1,int y1,int x2,int y2){
  if(x1<0)x1=0; if(y1<0)y1=0; if(x2>=SW)x2=SW-1; if(y2>=SH)y2=SH-1; if(x2<x1||y2<y1)return;
  if(x1<r->x1)r->x1=x1; if(y1<r->y1)r->y1=y1; if(x2>r->x2)r->x2=x2; if(y2>r->y2)r->y2=y2; }
static void mark(int x,int y,int w,int h){grow(&pend,x,y,x+w-1,y+h-1);}
static long presents,pxwritten; static double present_ms;
/* The framebuffer mapping is write-through: storing whole 32-byte groups is about 6x faster than musl memcpy here.
 * n is a multiple of 8 words and d is 32-byte aligned (a row is 45 groups). */
static void copy_words(volatile uint32_t*d,const uint32_t*s,int n){
  for(;n>=8;n-=8,d+=8,s+=8){ uint32_t a=s[0],b=s[1],c=s[2],e=s[3],f=s[4],g=s[5],h=s[6],i=s[7]; d[0]=a;d[1]=b;d[2]=c;d[3]=e;d[4]=f;d[5]=g;d[6]=h;d[7]=i; } }
/* Everything drawn this loop goes out in one present. The copy may overlap the previous transfer (GET then returns the
 * other buffer), but a frame is only queued once that transfer has finished. */
static void flush(void){
  if(pend.x2<0)return;
  double t=now_s();
  for(int y=pend.y1;y<=pend.y2;y++)memcpy(at(shadow,pend.x2,y),at(scene,pend.x2,y),(pend.x2-pend.x1+1)*4);
  for(int i=0;i<2;i++)grow(&owed[i],pend.x1,pend.y1,pend.x2,pend.y2);
  /* A buffer claimed by GET but never queued stays lost to every process, so no signal may land in between. */
  sigset_t b,o; sigfillset(&b); sigdelset(&b,SIGALRM); sigprocmask(SIG_BLOCK,&b,&o);
  int idx=-1; alarm(2); int r=ioctl(fd,GET_EMPTY_BUF,&idx); alarm(0);
  if(r==0&&(idx==0||idx==1)){
    R d=hwvalid[idx]?owed[idx]:(R){0,0,SW-1,SH-1};
    double c0=now_s();
    for(int y=d.y1;y<=d.y2;y++){ uint32_t*s=at(shadow,d.x2,y),*c=at(hw[idx],d.x2,y); int a=0,e=d.x2-d.x1;
      if(hwvalid[idx]){ while(a<=e&&s[a]==c[a])a++; if(a>e)continue; while(s[e]==c[e])e--; }
      int o0=(int)(c-hw[idx])+a,o1=(int)(c-hw[idx])+e; o0&=~7; o1|=7; int n=o1-o0+1; /* widen to whole 32-byte groups */
      copy_words(fbbase[idx]+o0,shadow+o0,n); memcpy(hw[idx]+o0,shadow+o0,n*4); pxwritten+=n; }
    copy_s+=now_s()-c0; hwvalid[idx]=1; owed[idx]=NONE; idxhist[idx]++; while(busy())usleep(200); int z=0; eof0=eof_count(); t_start=now_s(); inflight=1; ioctl(fd,START_DMA,&z); presents++; pend=NONE;
  } /* on failure pend is kept and retried next loop */
  sigprocmask(SIG_SETMASK,&o,NULL); present_ms=(now_s()-t)*1000;
}

/* ---- screen ---- */
#define BG   0x101418
#define HEAD 0x1b2128
#define FG   0xe8eef4
#define DIM  0x8391a0
#define OK   0x3ddc84
#define WARN 0xffb020
#define HOT  0xff5a4f
enum{ROW_Y=66,ROW_H=40,NROW=10};
static char shown[NROW][64]; static uint32_t shownc[NROW];
static void row(int i,const char*k,const char*v,uint32_t c){ /* redraws only when the text changed */
  if(!strcmp(shown[i],v)&&shownc[i]==c)return;
  snprintf(shown[i],sizeof shown[i],"%s",v); shownc[i]=c; int y=ROW_Y+i*ROW_H;
  rrect(scene,0,y,SW,ROW_H,0,BG); text(16,y+7,k,DIM,&SM); text(128,y+7,v,c,&SM); mark(0,y,SW,ROW_H); }
static int page; /* 0 live values, 1 FPS results */
static int shown_cap=-2,shown_chg=-1;
static void header(int cap,int chg){
  if(cap==shown_cap&&chg==shown_chg)return; shown_cap=cap; shown_chg=chg;
  rrect(scene,0,0,SW,50,0,HEAD); text(16,(50-LG.h)/2,"R3 Pro debug",FG,&LG);
  uint32_t c=cap<=10?HOT:cap<=20?WARN:chg?OK:FG; char b[8]; snprintf(b,sizeof b,"%d%%",cap);
  int x=SW-16-44; rrect(scene,x,15,40,20,6,c); rrect(scene,x+2,17,36,16,4,HEAD); rrect(scene,x+41,21,3,8,1.5f,c);
  int w=32*(cap<0?0:cap>100?100:cap)/100; if(w>0)rrect(scene,x+4,19,w,12,2.5f,c);
  text(x-8-textw(b,&SM),(50-SM.h)/2,b,c,&SM); mark(0,0,SW,50); }
static void redraw_all(void){ for(int i=0;i<SW*SH;i++)scene[i]=BG; memset(shown,0,sizeof shown); shown_cap=-2; mark(0,0,SW,SH); }

/* ---- FPS test: each stage on its own, so the limiting one is visible ---- */
static void settle(void){ while(pend.x2>=0){flush();usleep(300);} while(busy())usleep(300); }
static int grab(void){ int idx=-1; return ioctl(fd,GET_EMPTY_BUF,&idx)?-1:idx; }
static void send(void){ int z=0; ioctl(fd,START_DMA,&z); }
static void bars(int y0,int h,int phase){ /* every row changes end to end: worst case for its area */
  uint32_t line[SW]; for(int x=0;x<SW;x++)line[x]=((x+phase)/24)&1?0x3b82f6:0x16324f; line[0]=line[SW-1]=0x202020+(phase&255);
  for(int y=y0;y<y0+h;y++)memcpy(at(scene,SW-1,y),line,sizeof line); mark(0,y0,SW,h); }
static void bench(void){
  char b[64]; page=1; redraw_all(); header(rdint(PS"battery/capacity"),1); row(0,"FPS test","running...",WARN); settle();
  double t; long e0,v0;
  v0=irq_count("slcd_vsync"); t=now_s(); usleep(1500000); double te=(irq_count("slcd_vsync")-v0)/(now_s()-t);
  /* transfer time: from the refresh edge that starts it to the finished interrupt */
  double tr_sum=0,tr_min=9,tr_max=0,wt=0; int n=0;
  for(int i=0;i<40;i++){ if(grab()<0)break; e0=eof_count(); v0=irq_count("slcd_vsync"); double a=now_s(),c=0; send();
    while(irq_count("slcd_vsync")==v0&&now_s()-a<.1){} c=now_s(); while(eof_count()==e0&&now_s()-a<.2){} double d=now_s()-c; wt+=c-a;
    tr_sum+=d; if(d<tr_min)tr_min=d; if(d>tr_max)tr_max=d; n++; usleep(3000); }
  double tr=n?tr_sum/n:0;
  /* send only, queue kept full / one in flight */
  e0=eof_count(); v0=irq_count("slcd_vsync"); t=now_s(); int got[2]={0,0}; while(now_s()-t<2){ int i=grab(); if(i<0)break; got[i&1]++; send(); } double dt=now_s()-t;
  double full_q=(eof_count()-e0)/dt, sent=(got[0]+got[1])/dt, te2=(irq_count("slcd_vsync")-v0)/dt; usleep(60000);
  n=0; t=now_s(); while(now_s()-t<2){ e0=eof_count(); if(grab()<0)break; send(); double a=now_s(); while(eof_count()==e0&&now_s()-a<.1)usleep(200); n++; } double one=n/(now_s()-t);
  /* framebuffer write speed */
  double c1=0,c2=0,c3=0; for(int i=0;i<4;i++){ int k=grab(); if(k<0)break; for(int q=0;q<2;q++){ t=now_s(); if(q==(i&1)){memcpy(fbbase[k],shadow,FRAME); c1+=now_s()-t;} else {copy_words(fbbase[k],shadow,SW*SH); c2+=now_s()-t;} } /* order alternates */
    t=now_s(); memcpy(hw[k],shadow,FRAME); c3+=now_s()-t; send(); usleep(60000); } c1/=4; c2/=4; c3/=4;
  hwvalid[0]=hwvalid[1]=0; mark(0,0,SW,SH); settle();
  fprintf(stderr,"BENCH te=%.1fHz busy_te=%.1fHz transfer avg=%.2f min=%.2f max=%.2f ms te_wait=%.1f ms | queue_full: eof=%.1f start=%.1f idx0=%d idx1=%d | one_in_flight=%.1f | full copy memcpy=%.1f words=%.1f ram=%.1f ms\n",
    te,te2,tr*1e3,tr_min*1e3,tr_max*1e3,wt/40*1e3,full_q,sent,got[0],got[1],one,c1*1e3,c2*1e3,c3*1e3);
  static const int hs[5]={30,60,120,240,344}; double f[5];
  for(int k=0;k<5;k++){ int p=0; long p0=presents; double r=0; copy_s=0; settle(); t=now_s();
    while(now_s()-t<1.5){ double a=now_s(); bars(54,hs[k],p+=5); r+=now_s()-a; while(pend.x2>=0){flush(); if(pend.x2>=0)usleep(200);} }
    dt=now_s()-t; long np=presents-p0; f[k]=np/dt; fprintf(stderr,"BENCH rows=%d (%d%%) fps=%.1f draw=%.2fms copy=%.2fms\n",hs[k],hs[k]*100/SH,f[k],r/np*1e3,copy_s/np*1e3); }
  redraw_all(); header(rdint(PS"battery/capacity"),1);
  snprintf(b,sizeof b,"%.1f Hz refresh",te); row(0,"Panel",b,FG);
  snprintf(b,sizeof b,"%.1f ms per frame",tr*1e3); row(1,"Transfer",b,tr>.0164?WARN:OK);
  snprintf(b,sizeof b,"%.1f fps sending only",one>full_q?one:full_q); row(2,"Ceiling",b,FG);
  snprintf(b,sizeof b,"%.0f ms full screen",(c1<c2?c1:c2)*1e3); row(3,"Copy",b,FG);
  for(int k=0;k<5;k++){ char l[16]; snprintf(l,sizeof l,"%d%% area",hs[k]*100/SH); snprintf(b,sizeof b,"%.1f fps",f[k]); row(4+k,l,b,f[k]>=55?OK:f[k]>=28?FG:WARN); }
  int top=0; for(int k=0;k<5;k++)if(f[k]>=55)top=hs[k]*100/SH; if(top)snprintf(b,sizeof b,"yes, up to %d%% moving",top); else snprintf(b,sizeof b,"no"); row(9,"60 fps",b,top?OK:WARN);
}

static int cpu_pct(void){ static unsigned long long pt,pi; unsigned long long v[8]={0}; FILE*f=fopen("/proc/stat","r"); if(!f)return -1;
  int n=fscanf(f,"cpu %llu %llu %llu %llu %llu %llu %llu %llu",v,v+1,v+2,v+3,v+4,v+5,v+6,v+7); fclose(f); if(n<4)return -1;
  unsigned long long t=0,i=v[3]+v[4]; for(int k=0;k<8;k++)t+=v[k]; int r=(pt&&t>pt)?(int)(100-100*(i-pi)/(t-pt)):0; pt=t; pi=i; return r; }
static int mem_mb(void){ char l[80]; int fr=0,bu=0,ca=0; FILE*f=fopen("/proc/meminfo","r"); if(!f)return -1;
  while(fgets(l,sizeof l,f)){ sscanf(l,"MemFree: %d",&fr); sscanf(l,"Buffers: %d",&bu); if(sscanf(l,"Cached: %d",&ca)==1)break; } fclose(f); return (fr+bu+ca)/1024; }

int main(int argc,char**argv){
  int duration=0,idle_s=30,runbench=0;
  for(int i=1;i<argc;i++)if(!strcmp(argv[i],"--bench"))runbench=1;
  for(int i=1;i+1<argc;i++){ if(!strcmp(argv[i],"--duration"))duration=atoi(argv[++i]); else if(!strcmp(argv[i],"--idle"))idle_s=atoi(argv[++i]); }
  fd=open("/dev/fb0",O_RDWR|O_CLOEXEC); if(fd<0){perror("fb0");return 2;}
  struct fb_var_screeninfo v; if(ioctl(fd,FBIOGET_VSCREENINFO,&v)){perror("vinfo");return 3;}
  if(v.xres!=SW||v.yres!=SH||v.bits_per_pixel!=32){fprintf(stderr,"geom mismatch\n");return 4;}
  /* The second buffer starts at smem_len/2 = 692224, NOT at FRAME = 691200: the kernel page-aligns it.
   * Getting this wrong shifts every buffer-1 frame by 256 px, which looks like flicker. */
  struct fb_fix_screeninfo fx; if(ioctl(fd,FBIOGET_FSCREENINFO,&fx)){perror("finfo");return 3;}
  if(fx.line_length!=SW*4||fx.smem_len/2<FRAME){fprintf(stderr,"stride mismatch\n");return 4;}
  void*m=mmap(NULL,fx.smem_len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); if(m==MAP_FAILED){perror("mmap");return 5;}
  fbbase[0]=m; fbbase[1]=(uint32_t*)((char*)m+fx.smem_len/2);
  scene=malloc(FRAME); shadow=calloc(1,FRAME); hw[0]=malloc(FRAME); hw[1]=malloc(FRAME); if(!scene||!shadow||!hw[0]||!hw[1])return 6;
  pend=owed[0]=owed[1]=NONE;
  saved_bl=rdint(BLPATH); if(saved_bl<=0)saved_bl=120;
  struct sigaction sa; memset(&sa,0,sizeof sa); sa.sa_handler=onsig; sigaction(SIGINT,&sa,0); sigaction(SIGTERM,&sa,0); sigaction(SIGHUP,&sa,0);
  sa.sa_handler=onusr1; sigaction(SIGUSR1,&sa,0); sa.sa_handler=onusr2; sigaction(SIGUSR2,&sa,0); sa.sa_handler=onalarm; sigaction(SIGALRM,&sa,0); sa.sa_handler=oncont; sigaction(SIGCONT,&sa,0);

  struct pollfd pf[8]; int nfd=0,touch[8];
  for(int e=0;e<8;e++){ char p[32],nm[64]="?"; snprintf(p,sizeof p,"/dev/input/event%d",e);
    int f=open(p,O_RDONLY|O_NONBLOCK|O_CLOEXEC); if(f<0)continue; ioctl(f,EVIOCGNAME(sizeof nm),nm);
    int ts=strstr(nm,"GT9")!=0; if(!ts&&!strstr(nm,"key")){close(f);continue;} /* skip jack and motion sensors */
    fprintf(stderr,"event%d=%s\n",e,nm); pf[nfd].fd=f; pf[nfd].events=POLLIN; touch[nfd++]=ts; }

  led_idle=rdint(LEDPAT); int pwr_woke=0,off=0;
  int tx=0,ty=0,down=0,slept=0,lightup=0; double t0=now_s(),last_input=t0,tick=0,draw_ms=0; long wakes=0; double page_t=0;
  irqfd=open("/proc/interrupts",O_RDONLY|O_CLOEXEC);
  send(); usleep(40000); /* gives back a buffer lost by a program that died between GET and START */
  redraw_all();
  while(!quitsig){
    double t=now_s(); if(duration&&t-t0>=duration)break;
    double wait=slept?5:tick+1-t; if(duration&&t0+duration-t<wait)wait=t0+duration-t; if(pend.x2>=0||lightup)wait=0.003; if(btn_t[0]>0&&btn_t[0]+2-t<wait)wait=btn_t[0]+2-t;
    int ms=wait<0?0:(int)(wait*1000)+1; int pr=poll(pf,nfd,ms); wakes++;
    int input=0,req_sleep=0,refresh=0;
    if(pr>0)for(int i=0;i<nfd;i++)if(pf[i].revents&POLLIN){ struct input_event ev;
      while(read(pf[i].fd,&ev,sizeof ev)==sizeof ev){
        if(touch[i]){ if(ev.type==EV_ABS&&(ev.code==ABS_X||ev.code==ABS_MT_POSITION_X)){tx=ev.value;input=1;}
          else if(ev.type==EV_ABS&&(ev.code==ABS_Y||ev.code==ABS_MT_POSITION_Y)){ty=ev.value;input=1;}
          else if(ev.type==EV_KEY&&ev.code==BTN_TOUCH){down=ev.value!=0;input=1;}
          }
        else if(ev.type==EV_KEY&&ev.value!=2){ int b=btn_index(ev.code); double n=now_s(); /* a release must not count as activity: it would undo the sleep */
          if(b<0){ fprintf(stderr,"%.2f KEY code %d %s (unknown)\n",n-t0,ev.code,ev.value?"down":"up"); if(ev.value)input=1; continue; }
          if(ev.value){ input=1; btn_seen[b]=1; btn_last=b; btn_t[b]=n; if(b==0)pwr_woke=slept; led_rgbw(BTN[b].r,BTN[b].g,BTN[b].b,BTN[b].w); fprintf(stderr,"%.2f KEY %s down led=%s\n",n-t0,BTN[b].name,led_err?"error":"ok"); }
          else if(btn_t[b]>0){ fprintf(stderr,"%.2f KEY %s up after %.0f ms\n",n-t0,BTN[b].name,(n-btn_t[b])*1000); btn_t[b]=0; refresh=1;
            int held=-1; for(int k=0;k<NBTN;k++)if(btn_t[k]>0)held=k;
            if(held<0)led_restore(); else led_rgbw(BTN[held].r,BTN[held].g,BTN[held].b,BTN[held].w);
            if(b==0&&!pwr_woke&&!slept)req_sleep=1; } } } }
    t=now_s();
    if(resumed){ resumed=0; hwvalid[0]=hwvalid[1]=0; inflight=0; mark(0,0,SW,SH); }
    if(benchsig){ benchsig=0; runbench=1; input=1; }
    if(input){ last_input=t;
      if(slept){ slept=0; lightup=1; tick=0; } } /* light comes on after fresh values are on the panel */
    if(btn_t[0]>0&&t-btn_t[0]>=2&&!off){ off=1; fprintf(stderr,"%.2f POWER OFF asked\n",t-t0); header(shown_cap,shown_chg); row(9,"Sleep","powering off",WARN); flush();
      sync(); pid_t pid; char*a[]={"poweroff",0}; extern char**environ; if(posix_spawn(&pid,"/sbin/poweroff",0,0,a,environ))fprintf(stderr,"poweroff failed\n"); }
    if(off){ flush(); usleep(50000); continue; }
    if(slept){flush();goto dump;}
    double d0=now_s();
    if(runbench){ runbench=0; bench(); last_input=t=page_t=now_s(); }
    else if(page&&t-page_t>30){ page=0; redraw_all(); tick=0; } /* results stay for 30 s */
    if(t-tick>=1||tick==0||input||refresh){ char b[64],st[24],he[16]; static int cap,ac,usb,mv,cpu,mem; static char sst[24],she[16];
      if(t-tick>=1||tick==0){ tick=t; cap=rdint(PS"battery/capacity"); rdstr(PS"battery/status",st,sizeof st); strcpy(sst,st); mv=rdint(PS"battery/voltage_now")/1000;
        rdstr(PS"battery/health",he,sizeof he); strcpy(she,he); ac=rdint(PS"ac/online"); usb=rdint(PS"usb/online"); cpu=cpu_pct(); mem=mem_mb(); }
      int chg=!strcmp(sst,"Charging")||!strcmp(sst,"Full"); header(cap,chg);
      if(!page){
      snprintf(b,sizeof b,"%d%%  %s",cap,sst); row(0,"Battery",b,cap<=20?WARN:chg?OK:FG);
      snprintf(b,sizeof b,"%d mV  %s",mv,she); row(1,"Voltage",b,FG);
      row(2,"Power in",usb>0&&ac>0?"USB + AC":usb>0?"USB":ac>0?"AC":"none",usb>0||ac>0?OK:DIM);
      { FILE*f=fopen("/sys/block/mmcblk0/size","r"); unsigned long long s=0; if(f){ if(fscanf(f,"%llu",&s)!=1)s=0; fclose(f); }
        if(s)snprintf(b,sizeof b,"%.1f GB inserted",s*512/1e9); else snprintf(b,sizeof b,"none"); row(3,"SD card",b,s?OK:DIM); }
      snprintf(b,sizeof b,"%d%%",cpu); row(4,"CPU",b,cpu>70?WARN:FG);
      snprintf(b,sizeof b,"%d MB available",mem); row(5,"Memory",b,mem<8?WARN:FG);
      { int h=-1; for(int k=0;k<NBTN;k++)if(btn_t[k]>0)h=k; static const char*const cn[NBTN]={"red","purple","green","blue","white","yellow"};
        row(6,"LED",led_err?"write failed":h>=0?cn[h]:"idle",led_err?HOT:h>=0?OK:FG); }
      if(down)snprintf(b,sizeof b,"touch %d, %d",tx,ty); else if(btn_last>=0)snprintf(b,sizeof b,"%s, %d of %d seen",BTN[btn_last].name,btn_count(),NBTN); else snprintf(b,sizeof b,"none pressed yet"); row(7,"Buttons",b,down||btn_count()==NBTN||(btn_last>=0&&btn_t[btn_last]>0)?OK:FG);
      int u=(int)(t-t0); snprintf(b,sizeof b,"%d:%02d:%02d",u/3600,u/60%60,u%60); row(8,"Uptime",b,FG);
      if(idle_s){int left=idle_s-(int)(t-last_input);snprintf(b,sizeof b,"in %d s",left<0?0:left);}else snprintf(b,sizeof b,"off"); row(9,"Sleep",b,FG); } }
    if(req_sleep||(idle_s&&t-last_input>=idle_s)){
      set_bl(0); slept=1; lightup=0;
      fprintf(stderr,"%.1f SLEEP bl=%d (%s) presents=%ld px=%ld loops=%ld\n",t-t0,rdint(BLPATH),req_sleep?"asked":"idle",presents,pxwritten,wakes); }
    flush(); if(lightup&&pend.x2<0&&!busy()){ lightup=0; set_bl(saved_bl); fprintf(stderr,"%.1f WAKE bl=%d after %.0f ms\n",now_s()-t0,rdint(BLPATH),(now_s()-last_input)*1000); }
    { double dt=(now_s()-d0)*1000; if(dt>draw_ms&&presents>2)draw_ms=dt; }
  dump:
    if(dumpflag){ dumpflag=0; int df=open("/tmp/rdbg.fb",O_WRONLY|O_CREAT|O_TRUNC,0644); if(df>=0){ if(write(df,shadow,FRAME)!=FRAME)perror("dump"); close(df); } }
  }
  led_restore(); set_bl(saved_bl);
  fprintf(stderr,"%.1f EXIT sig=%d presents=%ld px=%ld loops=%ld worst_frame=%.1fms\n",now_s()-t0,quitsig,presents,pxwritten,wakes,draw_ms);
  fprintf(stderr,"transfer avg=%.1f max=%.1f ms n=%ld lost=%ld, buffer use 0:%d 1:%d\n",xfer_n?xfer_sum/xfer_n*1000:0,xfer_max*1000,xfer_n,xfer_lost,idxhist[0],idxhist[1]);
  return quitsig?128+quitsig:0; /* the boot wrapper relaunches on any non-zero code */
}
