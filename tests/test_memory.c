#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void *firmware_memcpy(void *dst,const void *src,size_t count);
int main(void){
 for(unsigned a=0;a<4;a++)for(unsigned b=0;b<4;b++)
  for(unsigned n=0;n<=1024;n++){
   unsigned char *src=malloc(n+a+1),*dst=malloc(n+b+1);
   assert(src&&dst);
   for(unsigned i=0;i<n+a+1;i++)src[i]=(unsigned char)(i*97+n);
   for(unsigned i=0;i<n+b+1;i++)dst[i]=0xa5;
   assert(firmware_memcpy(dst+b,src+a,n)==dst+b);
   for(unsigned i=0;i<b;i++)assert(dst[i]==0xa5);
   assert(dst[b+n]==0xa5);
   assert(!memcmp(dst+b,src+a,n));
   free(src);free(dst);
  }
 /* ASan allocations end exactly at the requested copy boundary. */
 for(unsigned n=1;n<=4096;n++){
  unsigned char *src=malloc(n),*dst=malloc(n);assert(src&&dst);
  for(unsigned i=0;i<n;i++)src[i]=(unsigned char)(i+n);
  firmware_memcpy(dst,src,n);assert(!memcmp(dst,src,n));free(src);free(dst);
 }
 puts("Word memcpy: every alignment, size, byte tail and allocation boundary PASS");
 return 0;
}
