#include "affine.h"
#include "trig.h"
static int32_t abs32(int32_t x){return x<0?-x:x;}
unsigned affine_angle(int32_t x,int32_t y){
 if(!x&&!y)return 0;
 /* Search one quadrant of the same 128-entry table used by simulation.
    Cross products bracket atan2 without a floating point library. */
 int32_t ax=abs32(x),ay=abs32(y);unsigned lo=0,hi=32;
 while(lo<hi){unsigned mid=(lo+hi)/2;if((int64_t)trig_sin[mid]*ax<(int64_t)trig_cos[mid]*ay)lo=mid+1;else hi=mid;}
 if(lo&&((int64_t)trig_sin[lo]*ax-(int64_t)trig_cos[lo]*ay > (int64_t)trig_cos[lo-1]*ay-(int64_t)trig_sin[lo-1]*ax))lo--;
 unsigned a=lo*2;return (x>=0?(y>=0?a:256-a):(y>=0?128-a:128+a))&255u;
}
__attribute__((section(".text.hot"))) int affine_make_cropped(Affine *o,unsigned tw,unsigned th,int32_t cx,int32_t cy,
 int32_t width,int32_t height,unsigned angle,unsigned flip,int32_t shear,uint32_t crop){
 if(!tw||!th||tw>64||th>64||width<256||height<256||width>640*256||height>640*256||shear< -256||shear>256)return 0;
 int32_t co=trig_cos[(angle>>1)&127],si=trig_sin[(angle>>1)&127];
 int32_t a=co*width/(int32_t)(tw*256),b=-si*height/(int32_t)(th*256);
 int32_t c=si*width/(int32_t)(tw*256),d=co*height/(int32_t)(th*256);
 c+=shear*a/256;d+=shear*b/256;if(flip){a=-a;c=-c;}
 unsigned sx=crop&255,sy=(crop>>8)&255,cw=(crop>>16)&255,ch=crop>>24;
 if(!cw||!ch||sx+cw>tw||sy+ch>th)return 0;
 int32_t ox=(int32_t)(sx*2+cw)-(int32_t)tw,oy=(int32_t)(sy*2+ch)-(int32_t)th;
 int32_t bx=cx+(a*ox+b*oy)/2,by=cy+(c*ox+d*oy)/2;
 int32_t ex=(abs32(a)*(int32_t)cw+abs32(b)*(int32_t)ch+1)/2,ey=(abs32(c)*(int32_t)cw+abs32(d)*(int32_t)ch+1)/2;
 /* One destination pixel protects inverse rounding on rotated/cropped edges.
    Identity crops are exact and need no guard. The sampling origin stays tied
    to the full source, so cropping never stretches or shifts a sprite. */
 if((cw!=tw||ch!=th)&&(abs32(a)!=256||b||c||d!=256)){ex+=256;ey+=256;}
 int32_t x0=(bx-ex)>>8,y0=(by-ey)>>8,x1=(bx+ex+255)>>8,y1=(by+ey+255)>>8;
 if(x0<0)x0=0;
 if(y0<0)y0=0;
 if(x1>640)x1=640;
 if(y1>360)y1=360;
 if(x1<=x0||y1<=y0)return 0;
 int64_t det=(int64_t)a*d-(int64_t)b*c;if(!det)return 0;
 /* Identity and shear dominate enemy drawing; avoid four software 64-bit divides. */
 if(!b&&(a==256||a== -256)&&d==256){o->du=a*256;o->dv=-c*a;o->ru=0;o->rv=65536;}
 else if(!b&&!c){o->du=16777216/a;o->dv=0;o->ru=0;o->rv=16777216/d;}
 else{o->du=(int32_t)(d*16777216ll/det);o->dv=(int32_t)(-c*16777216ll/det);o->ru=(int32_t)(-b*16777216ll/det);o->rv=(int32_t)(a*16777216ll/det);}
 int32_t dx=x0*256+128-cx,dy=y0*256+128-cy;
 o->u=(int32_t)(((int64_t)dx*o->du+(int64_t)dy*o->ru)>>8)+(int32_t)tw*32768;
 o->v=(int32_t)(((int64_t)dx*o->dv+(int64_t)dy*o->rv)>>8)+(int32_t)th*32768;
 o->x=(uint16_t)x0;o->y=(uint16_t)y0;o->w=(uint16_t)(x1-x0);o->h=(uint16_t)(y1-y0);o->tw=(uint16_t)tw;o->th=(uint16_t)th;return 1;
}
uint32_t affine_shade(uint32_t p,uint32_t t,uint32_t add){
 uint32_t result=0;for(unsigned i=0;i<4;i++){unsigned v=((p>>(i*8))&255u)*((t>>(i*8))&255u)/255u;
  if(i<3){v+=(add>>(i*8))&255u;if(v>255)v=255;}result|=v<<(i*8);
 }return result;
}
uint32_t affine_blend(uint32_t fg,uint32_t bg){
 unsigned a=fg>>24;if(!a)return bg;if(a==255)return fg;
 unsigned b=255-a,r=((fg>>16)&255)*a+((bg>>16)&255)*b,g=((fg>>8)&255)*a+((bg>>8)&255)*b,v=(fg&255)*a+(bg&255)*b;
 return 0xff000000u|((r+(r>>8)+1)>>8)<<16|((g+(g>>8)+1)>>8)<<8|((v+(v>>8)+1)>>8);
}

int affine_make(Affine *o,unsigned tw,unsigned th,int32_t cx,int32_t cy,
 int32_t width,int32_t height,unsigned angle,unsigned flip,int32_t shear){
 return affine_make_cropped(o,tw,th,cx,cy,width,height,angle,flip,shear,AFFINE_CROP(0,0,tw,th));
}
