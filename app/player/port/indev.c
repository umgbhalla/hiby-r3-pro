#include "hw.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#define SW 360
#define SH 480
static int tfd=-1; static int tx=SW/2,ty=SH/2,tdown=0;
static void read_cb(lv_indev_t *indev, lv_indev_data_t *data){
  (void)indev;
  struct input_event ev; int n;
  while(tfd>=0 && (n=read(tfd,&ev,sizeof ev))==sizeof ev){
    if(ev.type==EV_ABS){ if(ev.code==ABS_X||ev.code==ABS_MT_POSITION_X)tx=ev.value; else if(ev.code==ABS_Y||ev.code==ABS_MT_POSITION_Y)ty=ev.value; }
    else if(ev.type==EV_KEY && ev.code==BTN_TOUCH) tdown=ev.value;
  }
  int x=tx<0?0:tx>=SW?SW-1:tx, y=ty<0?0:ty>=SH?SH-1:ty;
  data->point.x=x; data->point.y=y;
  data->state = tdown?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}
void indev_init(void){
  for(int e=0;e<8;e++){ char p[32]; int f; snprintf(p,sizeof p,"/dev/input/event%d",e);
    f=open(p,O_RDONLY|O_NONBLOCK|O_CLOEXEC); if(f<0)continue; char nm[64]="";
    ioctl(f,EVIOCGNAME(sizeof nm),nm); if(strstr(nm,"TS")||strstr(nm,"GT9")){ tfd=f; break; } close(f); }
  lv_indev_t *indev=lv_indev_create();
  lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev,read_cb);
}
