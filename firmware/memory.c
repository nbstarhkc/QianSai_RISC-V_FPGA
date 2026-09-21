/* Freestanding helpers emitted by GCC for aggregate initialization/copies. */
#include <stddef.h>
#include <stdint.h>
void *memset(void *dst,int value,size_t count){unsigned char *d=dst;while(count--)*d++=(unsigned char)value;return dst;}
/* GCC uses this helper for Affine/command copies. Use aligned words when both
   pointers have the same alignment; byte tails never touch past the object. */
typedef uint32_t CopyWord __attribute__((may_alias));
__attribute__((section(".text.hot.memory")))
void *memcpy(void *dst,const void *src,size_t count){
 unsigned char *d=dst;const unsigned char *s=src;
 if((((uintptr_t)d^(uintptr_t)s)&3u)==0){
  while(count&&((uintptr_t)d&3u)){*d++=*s++;count--;}
  while(count>=4){*(CopyWord *)d=*(const CopyWord *)s;d+=4;s+=4;count-=4;}
 }
 while(count--)*d++=*s++;
 return dst;
}
void *memmove(void *dst,const void *src,size_t count){unsigned char *d=dst;const unsigned char *s=src;if(d<s){while(count--)*d++=*s++;}else{d+=count;s+=count;while(count--)*--d=*--s;}return dst;}
/* Same signature the freestanding string users expect (the ported
   quantum-burst game measures its text with it). */
size_t strlen(const char *s){const char *p=s;while(*p)p++;return (size_t)(p-s);}
