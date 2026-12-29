// Host test: fingers in, a pretend host's text out; and a picture of the screen.
#include "../main/kbd.h"
#include "../main/ui.h"
#include "lvgl.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t t; static char out[4096]; static int on; static kbd_report_t prev; static int downs[256];
static const char lo[]="abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\?;'`,./", up[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|?:\"~<>?";
static void host(void){kbd_report_t r; if(!kbd_next(&r))return; for(int i=0;i<6;i++) if(r.keys[i]&&!memchr(prev.keys,r.keys[i],6)){downs[r.keys[i]]++; if(r.keys[i]>=4&&r.keys[i]<=0x38) out[on++]=((r.mods&0x22)?up:lo)[r.keys[i]-4];} out[on]=0; prev=r;}
static void run(kbd_point_t*p,int n,int ms){for(int e=t+ms;(int)t<e;t+=2){if(t%8==0)kbd_update(p,n,t);if(t%8==4)host();}}
static kbd_point_t at(int code,int id){for(int i=0;i<kbd_count;i++)if(kbd_keys[i].code==code)return(kbd_point_t){id,kbd_keys[i].x+kbd_keys[i].w/2,kbd_keys[i].y+kbd_keys[i].h/2};assert(0);}
static void tap(int code){kbd_point_t p=at(code,0);run(&p,1,64);run(0,0,72);}
static void clean(void){run(0,0,300);kbd_report_t z={0};assert(!memcmp(&prev,&z,8));}
static uint16_t fb[1024*600];
static void fl(lv_display_t*d,const lv_area_t*a,uint8_t*px){int w=lv_area_get_width(a);for(int y=a->y1;y<=a->y2;y++)memcpy(fb+y*1024+a->x1,(uint16_t*)px+(y-a->y1)*w,w*2);lv_display_flush_ready(d);}
static uint32_t tk(void){return t;}
static void shot(const char*f){for(int i=0;i<10;i++){t+=20;lv_timer_handler();}FILE*o=fopen(f,"wb");fprintf(o,"P6 1024 600 255\n");for(int i=0;i<1024*600;i++){uint16_t c=fb[i];fputc((c>>11)*255/31,o);fputc((c>>5&63)*255/63,o);fputc((c&31)*255/31,o);}fclose(o);}
int main(void){
 kbd_init();
 float u=0;int rows=0;for(int i=0;i<kbd_count;i++){u+=kbd_keys[i].units;if(u>14.99){assert(u<15.01);u=0;rows++;}assert(kbd_keys[i].x+kbd_keys[i].w<=1024&&kbd_keys[i].y+kbd_keys[i].h<=600);}assert(rows==6&&u==0);
 for(int i=0;i<kbd_count;i++)for(int j=0;j<i;j++)assert(kbd_keys[i].code!=kbd_keys[j].code);
 for(int c=4;c<=0x38;c++)if(c!=0x32)tap(c);
 char want[80];int n=0;for(int c=4;c<=0x38;c++)if(c!=0x32)want[n++]=lo[c-4];want[n]=0;assert(!strcmp(out,want));clean();
 on=0;for(int c=4;c<=0x38;c++)if(c!=0x32){tap(0xE1);tap(c);} n=0;for(int c=4;c<=0x38;c++)if(c!=0x32)want[n++]=up[c-4];want[n]=0;assert(!strcmp(out,want));clean();
 on=0;tap(0xE1);tap(4);tap(4);assert(!strcmp(out,"Aa"));             // latched for one key only
 on=0;tap(0xE1);tap(0xE1);tap(4);assert(!strcmp(out,"a"));clean();     // taken back
 on=0;{kbd_point_t p[2]={at(0xE1,1),at(4,2)};run(p,1,80);run(p,2,80);run(p,1,80);p[1]=at(5,2);run(p,2,80);run(p,1,80);run(0,0,80);tap(6);}assert(!strcmp(out,"ABc"));clean(); // held
 {tap(0xE0);tap(0xE2);kbd_point_t p=at(KBD_DEL,0);run(&p,1,64);assert(prev.mods==5&&prev.keys[0]==KBD_DEL);run(0,0,72);clean();}   // Ctrl Alt Del
 on=0;{kbd_point_t p=at(4,0);run(&p,1,40);p.x+=60;run(&p,1,100);run(0,0,16);run(&p,1,40);run(0,0,80);}assert(!strcmp(out,"a"));clean(); // slides, and a 16 ms gap
 on=0;{kbd_point_t p[2]={at(4,0),at(5,1)};run(p,1,40);run(p,2,40);run(p+1,1,80);run(0,0,80);}assert(!strcmp(out,"ab"));clean();   // rollover
 memset(downs,0,sizeof downs);ui_state_t st=ST_WAIT;ui_bar_touch(600,30,st,t);assert(kbd_repeating()==KBD_DEL);run(0,0,1000);assert(downs[KBD_DEL]>=10);printf("Del taps in 1 s: %d\n",downs[KBD_DEL]);
 on=0;tap(4);assert(!kbd_repeating()&&on==0);clean();
 ui_bar_touch(760,30,st,t);assert(kbd_repeat_armed());memset(downs,0,sizeof downs);tap(0x40);assert(kbd_repeating()==0x40);run(0,0,1000);assert(downs[0x40]>=10);ui_bar_touch(600,30,st,t);assert(kbd_repeating()==KBD_DEL);ui_bar_touch(600,30,st,t);assert(!kbd_repeating());clean();
 ui_bar_touch(600,30,st,t);run(0,0,61000);assert(!kbd_repeating());clean();
 ui_bar_touch(600,30,st,t);for(int i=0;i<2000;i++){t+=2;if(t%8==0)kbd_update(0,0,t);kbd_drop();}memset(downs,0,sizeof downs);memset(&prev,0,8);run(0,0,1000);assert(downs[KBD_DEL]>=10);ui_bar_touch(600,30,st,t);clean(); // started before the host was there
 {for(int i=0;i<100;i++){kbd_point_t p=at(4+i%20,0);for(int k=0;k<8;k++){kbd_update(&p,1,t);t+=8;}for(int k=0;k<8;k++){kbd_update(0,0,t);t+=8;}}for(int i=0;i<400;i++){t+=8;kbd_update(0,0,t);host();}clean();}   // the host asleep for 100 keys: nothing stuck
 assert(ui_bar_touch(1000,30,ST_READY,t)==UI_NONE&&ui_bar_touch(1000,30,ST_WRONG_PORT,t)==UI_SWITCH_PORT);
 lv_init();lv_tick_set_cb(tk);static uint8_t b[1024*40*2] __attribute__((aligned(64)));lv_display_t*d=lv_display_create(1024,600);lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);lv_display_set_flush_cb(d,fl);lv_display_set_buffers(d,b,0,sizeof b,LV_DISPLAY_RENDER_MODE_PARTIAL);
 ui_build();tap(0xE1);{kbd_point_t p=at(0x0B,0);kbd_update(&p,1,t);}ui_refresh(ST_READY,true);shot("test/ready.ppm");run(0,0,100);
 ui_refresh(ST_WRONG_PORT,false);shot("test/port.ppm");ui_bar_touch(600,30,st,t);ui_refresh(ST_READY,false);shot("test/repeat.ppm");
 puts("all passed");return 0;}
