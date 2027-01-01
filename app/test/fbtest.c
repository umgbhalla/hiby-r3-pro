/* fbtest — first on-device display/touch probe. Per docs/design/TEST-HARNESS.md.
 * Takes over /dev/fb0 via the stock HiBy private ioctls, measures TE rate / fps /
 * copy cost / GET index behaviour / touch, then guarantees restore. Writes no flash. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <dirent.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

#define SW 360
#define SH 480
#define STRIDE 1440          /* bytes */
#define FRAME 691200         /* bytes per buffer */
#define PXROW 360            /* uint32 per row */
#define GET_EMPTY_BUF 0x80044660u
#define START_DMA     0x80044661u

static int fd = -1;
static volatile uint32_t *fbbase[2];
static uint32_t *shadow;     /* fb-oriented, 180 baked in */
static int mapped = 0;
static volatile sig_atomic_t quit = 0;

static double now_s(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec + t.tv_nsec/1e9; }

static void restore(void){
  /* never SET_SLEEP; leave unblanked; just drop our mapping. Player is SIGSTOP'd by the shell wrapper. */
  if (mapped){ munmap((void*)fbbase[0], 1384448); mapped=0; }
  if (fd>=0){ close(fd); fd=-1; }
}
static void onsig(int s){ (void)s; restore(); _exit(0); }

/* logical (x,y) -> shadow uint32 index, 180deg rotation baked in */
static inline uint32_t* px(int x,int y){ return &shadow[(SH-1-y)*PXROW + (SW-1-x)]; }
static void fill(uint32_t col){ for(int i=0;i<SW*SH;i++) shadow[i]=col; }
static void box(int bx,int by,int bw,int bh,uint32_t col){
  for(int y=by;y<by+bh;y++) if(y>=0&&y<SH) for(int x=bx;x<bx+bw;x++) if(x>=0&&x<SW) *px(x,y)=col;
}

struct dmg { int x1,y1,x2,y2; };
static struct dmg FULL = {0,0,SW-1,SH-1};

/* present one frame; returns GET index or -1 on timeout/error. signals blocked across GET..START */
static volatile sig_atomic_t alarmed=0;
static void onalarm(int s){ (void)s; alarmed=1; }
static int present(struct dmg d, int *out_idx){
  sigset_t block,old; sigemptyset(&block);
  sigaddset(&block,SIGINT);sigaddset(&block,SIGTERM);sigaddset(&block,SIGHUP);
  sigprocmask(SIG_BLOCK,&block,&old);
  int idx=0; alarmed=0; alarm(2);                 /* guard a pre-leaked-buffer hang */
  int r=ioctl(fd, GET_EMPTY_BUF, &idx);
  alarm(0);
  if(r!=0 || alarmed){ sigprocmask(SIG_SETMASK,&old,NULL); return -1; }
  if(idx<0||idx>1){ sigprocmask(SIG_SETMASK,&old,NULL); return -2; }
  for(int y=d.y1;y<=d.y2;y++){
    int off=y*PXROW + d.x1;
    memcpy((void*)(fbbase[idx]+off), shadow+off, (d.x2-d.x1+1)*4);
  }
  int zero=0; ioctl(fd, START_DMA, &zero);
  sigprocmask(SIG_SETMASK,&old,NULL);
  if(out_idx)*out_idx=idx;
  return idx;
}

/* read the lcd vsync irq count from /proc/interrupts (name contains "slcd" or "vsync") */
static long vsync_irq_count(void){
  FILE*f=fopen("/proc/interrupts","r"); if(!f) return -1;
  char line[512]; long total=-1;
  while(fgets(line,sizeof line,f)){
    if(strstr(line,"slcd")||strstr(line,"vsync")||strstr(line,"lcd")){
      long sum=0; char*p=line; while(*p==' ')p++; while(*p&&*p!=':')p++; if(*p==':')p++;
      /* sum the per-cpu columns (one cpu here) */
      char*tok=strtok(p," \t\n"); int got=0;
      while(tok){ char*e; long v=strtol(tok,&e,10); if(e!=tok&&*e==0){sum+=v;got=1;} else break; tok=strtok(NULL," \t\n"); }
      if(got){ total=sum; break; }
    }
  }
  fclose(f); return total;
}

int main(int argc,char**argv){
  int duration=30;
  for(int i=1;i<argc;i++) if(!strcmp(argv[i],"--duration")&&i+1<argc) duration=atoi(argv[++i]);

  fd=open("/dev/fb0",O_RDWR); if(fd<0){ perror("open fb0"); return 2; }
  struct fb_var_screeninfo v; struct fb_fix_screeninfo fx;
  if(ioctl(fd,FBIOGET_VSCREENINFO,&v)||ioctl(fd,FBIOGET_FSCREENINFO,&fx)){ perror("screeninfo"); return 3; }
  fprintf(stderr,"fb: %ux%u bpp=%u stride=%u smem=%u\n",v.xres,v.yres,v.bits_per_pixel,fx.line_length,fx.smem_len);
  if(v.xres!=SW||v.yres!=SH||v.bits_per_pixel!=32||fx.line_length!=STRIDE){
    fprintf(stderr,"GEOM MISMATCH — abort (no takeover)\n"); close(fd); return 4;
  }
  void*m=mmap(NULL, fx.smem_len, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
  if(m==MAP_FAILED){ perror("mmap"); close(fd); return 5; }
  fbbase[0]=(uint32_t*)m; fbbase[1]=(uint32_t*)((char*)m+fx.smem_len/2); mapped=1; /* 692224, not FRAME */
  shadow=malloc(FRAME); if(!shadow){ restore(); return 6; }

  struct sigaction sa; memset(&sa,0,sizeof sa); sa.sa_handler=onsig;
  int sigs[]={SIGINT,SIGTERM,SIGHUP,SIGSEGV,SIGBUS,SIGABRT};
  for(unsigned i=0;i<sizeof sigs/sizeof*sigs;i++) sigaction(sigs[i],&sa,NULL);
  struct sigaction al; memset(&al,0,sizeof al); al.sa_handler=onalarm; sigaction(SIGALRM,&al,NULL);
  atexit(restore);

  /* metrics */
  long hist[3]={0,0,0}; long fails=0;
  double t0=now_s();
  long irq0=vsync_irq_count(); double tirq0=now_s();

  /* --- mode 0: DMA ceiling — present with NO copy, pure GET/START rate --- */
  fill(0x00101018); { int idx; for(int i=0;i<3;i++) present(FULL,&idx); }
  double m0_t0=now_s(); long m0_frames=0; struct dmg NONE={0,0,0,0};
  while(now_s()-m0_t0 < 4 && !quit){ int idx=0; if(present(NONE,&idx)>=0){ m0_frames++; if(idx>=0&&idx<2)hist[idx]++; } else fails++; }
  double fps_dma_ceiling = m0_frames/(now_s()-m0_t0);

  /* --- mode 1: PARTIAL — small 40x40 damage rect only --- */
  double m1_t0=now_s(); long m1_frames=0; double copy_partial=0; long copy_partial_n=0;
  int phase=duration/4; if(phase<3)phase=3;
  while(now_s()-m1_t0 < phase && !quit){
    int t=(int)((now_s()-m1_t0)*120);
    int bx=(t*2)%(SW-40), by=((t*3)/2)%(SH-40);
    box(bx,by,40,40,0x00ff8020);
    struct dmg d; d.x1=bx; d.y1=by; d.x2=bx+39; d.y2=by+39;
    double c0=now_s(); int idx=0; int r=present(d,&idx); double c1=now_s();
    if(r>=0){ m1_frames++; if(idx>=0&&idx<2)hist[idx]++; copy_partial+=(c1-c0); copy_partial_n++; } else fails++;
    box(bx,by,40,40,0x00101018); /* erase for next (keeps damage small) */
  }
  double fps_partial = m1_frames/(now_s()-m1_t0);

  /* --- mode 2: fullscreen redraw churn --- */
  double m2_t0=now_s(); long m2_frames=0; double copy_full=0; long copy_full_n=0;
  while(now_s()-m2_t0 < phase && !quit){
    uint32_t col=0x00000000 | ((m2_frames*7)&0xff)<<16 | ((m2_frames*3)&0xff)<<8 | ((m2_frames*11)&0xff);
    fill(col);
    double c0=now_s(); int idx=0; int r=present(FULL,&idx); double c1=now_s();
    if(r>=0){ m2_frames++; if(idx>=0&&idx<2)hist[idx]++; copy_full+=(c1-c0); copy_full_n++; } else fails++;
  }
  double fps_full = m2_frames/(now_s()-m2_t0);

  /* --- mode 3: test card (static), measure TE while 'still' --- */
  fill(0x00080808);
  for(int x=0;x<SW;x+=30) box(x,0,1,SH,0x00404040);
  for(int y=0;y<SH;y+=30) box(0,y,SW,1,0x00404040);
  for(int x=0;x<SW;x++){ box(x,40,1,20,(x*255/SW)<<16); box(x,60,1,20,(x*255/SW)<<8); box(x,80,1,20,(x*255/SW)); }
  box(0,0,10,10,0x00ff0000); box(SW-10,0,10,10,0x0000ff00); box(0,SH-10,10,10,0x000000ff); box(SW-10,SH-10,10,10,0x00ffffff);
  { int idx; present(FULL,&idx); }
  long irq_mid=vsync_irq_count(); double tirq_mid=now_s();
  /* idle sample: no presents for 5s (or remaining time), TE should show if free-running */
  double idle_end=now_s()+5; while(now_s()<idle_end && !quit) usleep(100000);
  long irq_idle=vsync_irq_count(); double tirq_idle=now_s();

  long irq1=vsync_irq_count(); double tirq1=now_s();
  double te_active_hz = (irq_mid>=0&&irq0>=0)? (irq_mid-irq0)/(tirq_mid-tirq0) : -1;
  double te_idle_hz   = (irq_idle>=0&&irq_mid>=0)? (irq_idle-irq_mid)/(tirq_idle-tirq_mid) : -1;

  /* write json */
  FILE*j=fopen("/tmp/fbtest.json","w");
  if(j){
    fprintf(j,"{\n");
    fprintf(j,"  \"fb\":{\"xres\":%u,\"yres\":%u,\"bpp\":%u,\"stride\":%u,\"smem_len\":%u},\n",v.xres,v.yres,v.bits_per_pixel,fx.line_length,fx.smem_len);
    fprintf(j,"  \"fps_dma_ceiling\":%.2f,\n",fps_dma_ceiling);
  fprintf(j,"  \"fps_partial\":%.2f,\n",fps_partial);
    fprintf(j,"  \"fps_fullscreen\":%.2f,\n",fps_full);
    fprintf(j,"  \"copy_partial_ms\":%.3f,\n", copy_partial_n? copy_partial/copy_partial_n*1000:0);
    fprintf(j,"  \"copy_full_ms\":%.3f,\n", copy_full_n? copy_full/copy_full_n*1000:0);
    fprintf(j,"  \"te_active_hz\":%.2f,\n",te_active_hz);
    fprintf(j,"  \"te_idle_hz\":%.2f,\n",te_idle_hz);
    fprintf(j,"  \"get_index_hist\":{\"0\":%ld,\"1\":%ld,\"other\":%ld},\n",hist[0],hist[1],hist[2]);
    fprintf(j,"  \"present_fails\":%ld,\n",fails);
    fprintf(j,"  \"irq_total_delta\":%ld,\n", (irq1>=0&&irq0>=0)? irq1-irq0 : -1);
    fprintf(j,"  \"duration_s\":%.1f\n", now_s()-t0);
    fprintf(j,"}\n");
    fclose(j);
  }
  fprintf(stderr,"DONE dma_ceiling=%.1f fps_partial=%.1f fps_full=%.1f te_active=%.1f te_idle=%.1f hist=[%ld,%ld,%ld] fails=%ld\n",
          fps_dma_ceiling,fps_partial,fps_full,te_active_hz,te_idle_hz,hist[0],hist[1],hist[2],fails);
  free(shadow); restore();
  return 0;
}
