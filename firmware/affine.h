#ifndef AFFINE_H
#define AFFINE_H
#include <stdint.h>
extern uint32_t identity_fast;
typedef struct {int32_t u,v,du,dv,ru,rv;uint16_t x,y,w,h,tw,th;} Affine;
/* Coordinates, output dimensions and vertical shear are Q8; angle 0..255.
   Pixel-centre inverse mapping, clipped to DISPLAY_W x DISPLAY_H. Source <=64x64. */
int affine_make(Affine *a,unsigned tw,unsigned th,int32_t cx,int32_t cy,
 int32_t width,int32_t height,unsigned angle,unsigned flip,int32_t shear);
int affine_make_cropped(Affine *a,unsigned tw,unsigned th,int32_t cx,int32_t cy,
 int32_t width,int32_t height,unsigned angle,unsigned flip,int32_t shear,uint32_t crop);
#define AFFINE_CROP(x,y,w,h) ((uint32_t)(x)|((uint32_t)(y)<<8)|((uint32_t)(w)<<16)|((uint32_t)(h)<<24))
unsigned affine_angle(int32_t x,int32_t y);
uint32_t affine_shade(uint32_t pixel,uint32_t tint,uint32_t add);
uint32_t affine_blend(uint32_t fg,uint32_t bg);
/* Exact non-overlapping subrectangle of an axis-aligned inverse map. */
int affine_slice(Affine *out,const Affine *in,int sx0,int sy0,int sx1,int sy1);
#endif
