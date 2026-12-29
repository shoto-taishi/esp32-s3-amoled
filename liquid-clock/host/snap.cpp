#include "../LiquidClock/liquid.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
using namespace liquid;
static int16_t scr[Clock::SCRATCH]; static Clock c; static Frame f; static Renderer r; static uint16_t buf[SCREEN_W*SCREEN_H];
static void dump(const char*n){ c.publish(f); for(int y=0;y<SCREEN_H;y+=16) r.strip(f,y,16,buf+y*SCREEN_W);
 FILE*o=fopen(n,"wb"); fprintf(o,"P6 %d %d 255\n",SCREEN_W,SCREEN_H); for(int i=0;i<SCREEN_W*SCREEN_H;i++){uint16_t v=buf[i]>>8|buf[i]<<8; uint8_t p[3]={(uint8_t)((v>>11)*255/31),(uint8_t)((v>>5&63)*255/63),(uint8_t)((v&31)*255/31)}; fwrite(p,1,3,o);} fclose(o);}
int main(){ c.begin(10,28,true,0,scr); r.begin(); Input in; char n[64]; int k=0; printf("n=%d\n",c.particles());
 for(int i=0;i<900;i++){ 
  float t=i/60.f; if(t<5){in.gx=0;in.gy=1;} else if(t<8){float a=(t-5)*0.6f; in.gx=sinf(a);in.gy=cosf(a);} else if (t<10){in.gx=-1;in.gy=.3;} else {in.gx=0;in.gy=1;}
  if(i==660) c.setTime(10,29); if(i==720){c.nextPalette();}
  if(i==800){c.nextPalette();}
  c.step(1/60.f,in);
  if(i==30||i==70||i==280||i==400||i==470||i==510||i==690||i==790||i==880){sprintf(n,"/tmp/s%d.ppm",k++);dump(n);} } }
