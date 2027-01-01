/* rdbg — R3 Pro on-device diagnostic / dev-player skeleton.
 * fb status screen + live evdev (touch/keys) + battery. Per docs/design/DEBUG-FIRMWARE.md.
 * --duration N : run N s then restore (test). 0 = run forever (boot/player mode). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>

#define SW 360
#define SH 480
#define STRIDE 1440
#define FRAME 691200
#define PXROW 360
#define GET_EMPTY_BUF 0x80044660u
#define START_DMA     0x80044661u

static int fd=-1; static volatile uint32_t *fbbase[2]; static uint32_t *shadow; static int mapped=0;
static double now_s(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static void restore(void){ if(mapped){munmap((void*)fbbase[0],FRAME*2);mapped=0;} if(fd>=0){close(fd);fd=-1;} }
static void onsig(int s){(void)s;restore();_exit(0);}
static inline uint32_t* px(int x,int y){return &shadow[(SH-1-y)*PXROW+(SW-1-x)];}
static void fill(uint32_t c){for(int i=0;i<SW*SH;i++)shadow[i]=c;}
static void box(int bx,int by,int bw,int bh,uint32_t c){for(int y=by;y<by+bh;y++)if(y>=0&&y<SH)for(int x=bx;x<bx+bw;x++)if(x>=0&&x<SW)*px(x,y)=c;}
static volatile sig_atomic_t alarmed=0;
static volatile sig_atomic_t dumpflag=0;
static void onusr1(int s){(void)s;dumpflag=1;} static void onalarm(int s){(void)s;alarmed=1;}
static int present_rect(int x1,int y1,int x2,int y2){
  if(x1<0)x1=0; if(y1<0)y1=0; if(x2>=SW)x2=SW-1; if(y2>=SH)y2=SH-1; if(x2<x1||y2<y1)return 0;
  sigset_t b,o;sigemptyset(&b);sigaddset(&b,SIGINT);sigaddset(&b,SIGTERM);sigaddset(&b,SIGHUP);
  sigprocmask(SIG_BLOCK,&b,&o); int idx=0;alarmed=0;alarm(2);
  int r=ioctl(fd,GET_EMPTY_BUF,&idx);alarm(0);
  if(r!=0||alarmed||idx<0||idx>1){sigprocmask(SIG_SETMASK,&o,NULL);return -1;}
  for(int y=y1;y<=y2;y++){int off=y*PXROW+x1; memcpy((void*)(fbbase[idx]+off),shadow+off,(x2-x1+1)*4);}
  int z=0;ioctl(fd,START_DMA,&z); sigprocmask(SIG_SETMASK,&o,NULL); return idx;
}
static int present_full(void){return present_rect(0,0,SW-1,SH-1);}
static int rdint(const char*p){FILE*f=fopen(p,"r");if(!f)return -1;int v=-1;if(fscanf(f,"%d",&v)!=1)v=-1;fclose(f);return v;}
static void rdstr(const char*p,char*o,int n){o[0]=0;FILE*f=fopen(p,"r");if(!f)return;if(fgets(o,n,f)){int L=strlen(o);if(L&&o[L-1]=='\n')o[L-1]=0;}fclose(f);}

int main(int argc,char**argv){
  int duration=0;
  for(int i=1;i<argc;i++) if(!strcmp(argv[i],"--duration")&&i+1<argc) duration=atoi(argv[++i]);
  fd=open("/dev/fb0",O_RDWR); if(fd<0){perror("fb0");return 2;}
  struct fb_var_screeninfo v; if(ioctl(fd,FBIOGET_VSCREENINFO,&v)){perror("vinfo");return 3;}
  if(v.xres!=SW||v.yres!=SH||v.bits_per_pixel!=32){fprintf(stderr,"geom mismatch\n");close(fd);return 4;}
  void*m=mmap(NULL,FRAME*2,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); if(m==MAP_FAILED){perror("mmap");return 5;}
  fbbase[0]=(uint32_t*)m;fbbase[1]=(uint32_t*)((char*)m+FRAME);mapped=1;
  shadow=malloc(FRAME); if(!shadow){restore();return 6;}
  struct sigaction sa;memset(&sa,0,sizeof sa);sa.sa_handler=onsig;
  int sg[]={SIGINT,SIGTERM,SIGHUP,SIGSEGV,SIGBUS,SIGABRT};
  for(unsigned i=0;i<6;i++)sigaction(sg[i],&sa,NULL);
  struct sigaction al;memset(&al,0,sizeof al);al.sa_handler=onalarm;sigaction(SIGALRM,&al,NULL);
  struct sigaction u1;memset(&u1,0,sizeof u1);u1.sa_handler=onusr1;sigaction(SIGUSR1,&u1,NULL);
  atexit(restore);

  /* open all evdev */
  struct pollfd pf[8]; int nfd=0; int kind[8]; /* 1=touch 2=key */
  for(int e=0;e<7;e++){ char p[32]; snprintf(p,sizeof p,"/dev/input/event%d",e);
    int f=open(p,O_RDONLY|O_NONBLOCK|O_CLOEXEC); if(f<0)continue;
    char nm[64]="?"; ioctl(f,EVIOCGNAME(sizeof nm),nm);
    int k=0; if(strstr(nm,"TS")||strstr(nm,"GT9"))k=1; else k=2;
    pf[nfd].fd=f; pf[nfd].events=POLLIN; kind[nfd]=k; nfd++;
    fprintf(stderr,"input %s = %s (kind %d)\n",p,nm,k);
  }

  int tx=SW/2,ty=SH/2,tdown=0,ptx=tx,pty=ty,ptdown=0; int lastkey=-1,keyval=0; double keyflash=0,pkeyflash=0;
  long frames=0; double t0=now_s(); char status[256]; int bat=-1,pbat=-1; char bs[32]="?"; double lastbat=0;

  /* static background drawn ONCE into a bg buffer; shadow starts as a copy; full present once */
  uint32_t *bg=malloc(FRAME);
  fill(0x00eef2f7);                         /* light background */
  box(0,0,SW,60,0x00d73b2a);                /* HiBy-red header bar */
  box(0,60,SW,3,0x00b02a1c);
  for(int x=0;x<SW;x+=40)box(x,64,1,SH-64,0x00dfe5ec);
  for(int y=64;y<SH;y+=40)box(0,y,SW,1,0x00dfe5ec);
  /* three placeholder "app tiles" so it reads as a UI */
  box(30,90,130,130,0x002f80ff); box(200,90,130,130,0x0034b36b);
  box(30,250,130,130,0x00ff8c1a); box(200,250,130,130,0x009b59b6);
  memcpy(bg,shadow,FRAME);
  present_full();                         /* the only full-frame DMA */

  #define CH 13                           /* crosshair half-extent */
  while((duration==0 || now_s()-t0<duration)){
    double fstart=now_s();
    /* ---- input ---- */
    int pr=poll(pf,nfd,16);
    if(pr>0) for(int i=0;i<nfd;i++) if(pf[i].revents&POLLIN){
      struct input_event ev; int n;
      while((n=read(pf[i].fd,&ev,sizeof ev))==sizeof ev){
        if(kind[i]==1){ if(ev.type==EV_ABS){ if(ev.code==ABS_X||ev.code==ABS_MT_POSITION_X)tx=ev.value; else if(ev.code==ABS_Y||ev.code==ABS_MT_POSITION_Y)ty=ev.value; }
          else if(ev.type==EV_KEY&&ev.code==BTN_TOUCH)tdown=ev.value; }
        else if(ev.type==EV_KEY&&ev.value){ lastkey=ev.code; keyval=ev.value; keyflash=now_s(); }
      }
    }
    if(now_s()-lastbat>1){ bat=rdint("/sys/class/power_supply/battery/capacity"); rdstr("/sys/class/power_supply/battery/status",bs,sizeof bs); lastbat=now_s(); }

    /* ---- damage-based redraw: only touch changed regions, present each ---- */
    /* battery bar changed? */
    if(bat!=pbat){ int bw=(bat<0?0:bat)*(SW-40)/100; box(20,34,SW-40,16,0x00ffffff); box(20,34,bw,16,bat>20?0x0020c040:0x00ffd000); present_rect(0,30,SW-1,52); pbat=bat; }

    int cx=tx<0?0:tx>=SW?SW-1:tx, cy=ty<0?24:ty>=SH?SH-1:ty;
    int changed = (cx!=ptx||cy!=pty||tdown!=ptdown);
    if(changed){
      /* erase old crosshair: copy bg back over old box, present it */
      int ox=ptx,oy=pty;
      for(int y=oy-CH;y<=oy+CH;y++) if(y>=24&&y<SH){int o=y*PXROW+(ox-CH<0?0:ox-CH); int w=(ox+CH>=SW?SW-1:ox+CH)-(ox-CH<0?0:ox-CH)+1; memcpy(shadow+o,bg+o,w*4);}
      /* erase crosses into bg too (already bg) then present union is simpler: present old then new */
      present_rect(ox-CH,oy-CH,ox+CH,oy+CH);
      /* draw new crosshair */
      uint32_t tc=tdown?0x00ffd000:0x0040a0ff;
      box(cx-CH,cy,2*CH+1,2,tc); box(cx,cy-CH,2,2*CH+1,tc); box(cx-4,cy-4,9,9,tc);
      present_rect(cx-CH,cy-CH,cx+CH,cy+CH);
      ptx=cx;pty=cy;ptdown=tdown;
    }
    /* key flash corners: draw on new flash, erase when it ends */
    if(keyflash!=pkeyflash){ uint32_t kc=0x00ff40ff;
      box(0,24,20,20,kc);box(SW-20,24,20,20,kc);box(0,SH-20,20,20,kc);box(SW-20,SH-20,20,20,kc);
      present_rect(0,24,19,43);present_rect(SW-20,24,SW-1,43);present_rect(0,SH-20,19,SH-1);present_rect(SW-20,SH-20,SW-1,SH-1);
      pkeyflash=keyflash; }
    else if(keyflash>0 && now_s()-keyflash>0.6){ /* erase flash corners from bg */
      int cs[4][2]={{0,24},{SW-20,24},{0,SH-20},{SW-20,SH-20}};
      for(int k=0;k<4;k++){int X=cs[k][0],Y=cs[k][1]; for(int y=Y;y<Y+20;y++){int o=y*PXROW+X; memcpy(shadow+o,bg+o,20*4);} present_rect(X,Y,X+19,Y+19);} keyflash=0; }

    { static int hb=0; static double hbt=0; if(now_s()-hbt>1.0){ hbt=now_s(); hb^=1; box(SW/2-14,SH-34,28,28, hb?0x00d73b2a:0x00eef2f7); present_rect(SW/2-14,SH-34,SW/2+14,SH-6); } }
    frames++;
    if(dumpflag){ dumpflag=0; int df=open("/tmp/rdbg.fb",O_WRONLY|O_CREAT|O_TRUNC,0644); if(df>=0){ (void)!write(df,shadow,FRAME); close(df);} }
    snprintf(status,sizeof status,"BAT %d%% %s | touch %d,%d %s | key %d(v%d) | frame %ld | up %.0fs",bat,bs,tx,ty,tdown?"DOWN":"up",lastkey,keyval,frames,now_s()-t0);
    if((frames%60)==0) fprintf(stderr,"%s\n",status);
    /* pace ~33ms/frame */
    double el=now_s()-fstart; if(el<0.028) usleep((useconds_t)((0.028-el)*1e6));
  }
  fprintf(stderr,"EXIT %s\n",status);
  free(bg);
  free(shadow); restore(); return 0;
}
