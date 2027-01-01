#include "lvgl.h"
#include "port/hw.h"
#include <unistd.h>
int main(void){
  lv_init();
  lv_tick_set_cb(hw_tick_ms);
  disp_init();
  indev_init();
  lv_obj_t *scr=lv_screen_active();
  lv_obj_set_style_bg_color(scr, lv_color_hex(0xeef2f7), 0);
  /* header */
  lv_obj_t *hdr=lv_obj_create(scr);
  lv_obj_set_size(hdr,360,64); lv_obj_set_pos(hdr,0,0);
  lv_obj_set_style_bg_color(hdr,lv_color_hex(0xd73b2a),0);
  lv_obj_set_style_radius(hdr,0,0); lv_obj_set_style_border_width(hdr,0,0);
  lv_obj_t *t=lv_label_create(hdr); lv_label_set_text(t,"HiBy R3 Pro");
  lv_obj_set_style_text_color(t,lv_color_white(),0);
  lv_obj_set_style_text_font(t,&lv_font_montserrat_24,0); lv_obj_center(t);
  /* a rounded button to prove widgets + touch */
  lv_obj_t *btn=lv_button_create(scr);
  lv_obj_set_size(btn,220,80); lv_obj_align(btn,LV_ALIGN_CENTER,0,20);
  lv_obj_set_style_radius(btn,18,0); lv_obj_set_style_bg_color(btn,lv_color_hex(0x2f80ff),0);
  lv_obj_t *bl=lv_label_create(btn); lv_label_set_text(bl,"LVGL is live"); lv_obj_center(bl);
  lv_obj_set_style_text_font(bl,&lv_font_montserrat_20,0);
  while(1){ uint32_t d=lv_timer_handler(); if(d>30)d=30; usleep(d*1000); }
  return 0;
}
