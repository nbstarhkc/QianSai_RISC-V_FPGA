/* Freestanding helpers emitted by GCC for aggregate initialization/copies. */
#include <stddef.h>
void *memset(void *dst,int value,size_t count){unsigned char *d=dst;while(count--)*d++=(unsigned char)value;return dst;}
void *memcpy(void *dst,const void *src,size_t count){unsigned char *d=dst;const unsigned char *s=src;while(count--)*d++=*s++;return dst;}
void *memmove(void *dst,const void *src,size_t count){unsigned char *d=dst;const unsigned char *s=src;if(d<s){while(count--)*d++=*s++;}else{d+=count;s+=count;while(count--)*--d=*--s;}return dst;}
