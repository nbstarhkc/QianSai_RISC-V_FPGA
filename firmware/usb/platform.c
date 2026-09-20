#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "soc.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
unsigned long timer_now(void) {
    uint32_t hi,lo,hi2;
    do {
        hi=REG(SYSTEM_CLINT_CTRL+0xbffcu);
        lo=REG(SYSTEM_CLINT_CTRL+0xbff8u);
        hi2=REG(SYSTEM_CLINT_CTRL+0xbffcu);
    } while(hi!=hi2);
    return (unsigned long)((((uint64_t)hi<<32)|lo)/(SYSTEM_CLINT_HZ/1000u));
}
void timer_sleep(int ms) {
    unsigned long t=timer_now();
    while((unsigned long)(timer_now()-t)<(unsigned)ms) {}
}
static void uart_char(char c) {
    if(c=='\n') uart_char('\r');
    while(((REG(SYSTEM_UART_0_IO_CTRL+4)>>16)&255)==0) {}
    REG(SYSTEM_UART_0_IO_CTRL)=(uint8_t)c;
}
int puts(const char *s) { while(*s) uart_char(*s++); uart_char('\n'); return 0; }
int printf(const char *fmt,...) {
    va_list ap; va_start(ap,fmt);
    while(*fmt) {
        if(*fmt!='%') { uart_char(*fmt++); continue; }
        fmt++; int width=0; char pad=' ';
        if(*fmt=='0') { pad='0'; fmt++; }
        while(*fmt>='0' && *fmt<='9') width=width*10+(*fmt++-'0');
        if(*fmt=='l') fmt++;
        char f=*fmt++; char b[16]; unsigned n=0,base=10,v;
        if(f=='s') { const char *s=va_arg(ap,const char*); while(*s) uart_char(*s++); continue; }
        if(f=='%') { uart_char('%'); continue; }
        if(f=='c') { uart_char((char)va_arg(ap,int)); continue; }
        if(f=='x' || f=='X') base=16;
        if(f=='d') { int x=va_arg(ap,int); if(x<0) {uart_char('-'); v=0u-(unsigned)x;} else v=x; }
        else v=va_arg(ap,unsigned);
        do { b[n++]="0123456789abcdef"[v%base]; v/=base; } while(v);
        while(width-->(int)n) uart_char(pad);
        while(n) uart_char(b[--n]);
    }
    va_end(ap); return 0;
}
void *memset(void *p,int c,size_t n) { unsigned char *d=p; while(n--) *d++=(unsigned char)c; return p; }
void *memcpy(void *p,const void *s,size_t n) { unsigned char *d=p; const unsigned char *q=s; while(n--) *d++=*q++; return p; }
int memcmp(const void *a,const void *b,size_t n) { const unsigned char *p=a,*q=b; while(n--) { if(*p!=*q) return (int)*p-(int)*q; p++;q++; } return 0; }
void __assert_func(const char *file,int line,const char *func,const char *expr) {
    printf("ASSERT %s:%d %s %s\n",file,line,func,expr); for(;;) {}
}
