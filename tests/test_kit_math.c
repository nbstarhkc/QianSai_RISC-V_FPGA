#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../firmware/kit/math.h"
static void check(uint32_t n){
 uint32_t r=kit_isqrt(n);
 assert((uint64_t)r*r<=n);
 assert((uint64_t)(r+1)*(r+1)>n);
}
int main(void){
 for(uint32_t n=0;n<65536;n++)check(n);
 for(uint32_t r=1;r<65536;r++){uint32_t n=r*r;check(n-1);check(n);check(n+1);}
 uint32_t state=0x12345678;
 for(unsigned i=0;i<2000000;i++){state^=state<<13;state^=state>>17;state^=state<<5;check(state);}
 check(UINT32_MAX);
 puts("Exact square root: all 16-bit inputs, every square boundary, 2 million 32-bit inputs PASS");
}
