#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "../firmware/affine.h"
#include "../firmware/display.h"
static void geometry(void){
 Affine a;assert(affine_make(&a,24,16,112*256,208*256,24*256,16*256,0,0,0));
 assert(a.x==100&&a.y==200&&a.w==24&&a.h==16&&a.u==32768&&a.v==32768&&a.du==65536&&a.rv==65536);
 assert(affine_make(&a,24,16,112*256,208*256,24*256,16*256,64,0,0));
 assert(a.w==16&&a.h==24&&a.du==0&&a.dv== -65536&&a.ru==65536&&a.rv==0);
 assert(affine_make(&a,24,16,0,0,48*256,32*256,0,1,0));
 assert(a.x==0&&a.y==0&&a.w==24&&a.h==16&&a.du== -32768&&a.rv==32768);
 assert(!affine_make(&a,65,16,0,0,32*256,32*256,0,0,0));
 assert(!affine_make(&a,32,32,-100*256,0,32*256,32*256,0,0,0));
 for(int angle=0;angle<256;angle++)for(int scale=64;scale<=1024;scale+=64){
  assert(affine_make(&a,32,24,320*256,180*256,32*scale,24*scale,(unsigned)angle,angle&1,17));
  assert(a.x+a.w<=DISPLAY_W&&a.y+a.h<=DISPLAY_H);
  int samples=0;for(unsigned y=0;y<a.h;y++)for(unsigned x=0;x<a.w;x++){
   int32_t u=a.u+(int32_t)x*a.du+(int32_t)y*a.ru,v=a.v+(int32_t)x*a.dv+(int32_t)y*a.rv;
   if(u>=0&&v>=0&&u<32*65536&&v<24*65536)samples++;
  }
  assert(samples>0);
 }
 for(unsigned angle=0;angle<256;angle+=2)for(unsigned flip=0;flip<2;flip++){
  Affine full,crop;assert(affine_make(&full,32,24,23*256+73,27*256+121,80*256,61*256,angle,flip,19));
  assert(affine_make_cropped(&crop,32,24,23*256+73,27*256+121,80*256,61*256,angle,flip,19,AFFINE_CROP(7,2,14,18)));
  for(unsigned y=0;y<full.h;y++)for(unsigned x=0;x<full.w;x++){
   int32_t u=full.u+(int32_t)x*full.du+(int32_t)y*full.ru,v=full.v+(int32_t)x*full.dv+(int32_t)y*full.rv;
   if(u>=7*65536&&u<21*65536&&v>=2*65536&&v<20*65536){
    int dx=(int)(full.x+x)-crop.x,dy=(int)(full.y+y)-crop.y;
    assert(dx>=0&&dy>=0&&dx<crop.w&&dy<crop.h);
    assert(u==crop.u+dx*crop.du+dy*crop.ru&&v==crop.v+dx*crop.dv+dy*crop.rv);
   }
  }
 }
 for(int y=-30;y<=30;y++)for(int x=-30;x<=30;x++)if(x||y){
  unsigned actual=affine_angle(x,y);double expected=atan2(y,x)*128/3.14159265358979323846;if(expected<0)expected+=256;
  double diff=fabs(actual-expected);if(diff>128)diff=256-diff;assert(diff<1.3);
 }
}
static void slices(void){
 for(unsigned scale=64;scale<=768;scale+=37)for(int cy=-180;cy<480;cy+=47){
  Affine a,b;int valid=affine_make(&a,64,64,31*256+113,cy*256+51,164*scale,392*scale,0,0,0);
  if(!valid)continue;
  unsigned covered[DISPLAY_H]={0};
  for(unsigned band=0;band<16;band++)if(affine_slice(&b,&a,0,band*4,64,band*4+4)){
   for(unsigned y=0;y<b.h;y++){
    covered[b.y+y]++;
    for(unsigned x=0;x<b.w;x++){
     int dx=b.x+x-a.x,dy=b.y+y-a.y;
     assert(b.u+(int)x*b.du==a.u+dx*a.du);
     assert(b.v+(int)y*b.rv==a.v+dy*a.rv);
     int v=(b.v+(int)y*b.rv)>>16;assert(v>=(int)band*4&&v<(int)band*4+4);
    }
   }
  }
  for(unsigned y=0;y<a.h;y++){
   int v=a.v+(int)y*a.rv;
   if(v>=0&&v<64*65536)assert(covered[a.y+y]==1);else assert(!covered[a.y+y]);
  }
 }
}
int main(void){
 geometry();slices();for(unsigned x=0;x<256;x++)for(unsigned t=0;t<256;t++){
  uint32_t p=x*0x01010101u,c=t*0x01010101u;unsigned v=x*t/255;
  assert(affine_shade(p,c,0)==v*0x01010101u);
  unsigned z=v+77;if(z>255)z=255;assert(affine_shade(p,c,0x4d4d4d)==(v<<24|z*0x010101u));
 }
 assert(affine_blend(0x00ffffff,0xff123456)==0xff123456);
 puts("Affine geometry / clipping / direction / RGBA golden PASS");
}
