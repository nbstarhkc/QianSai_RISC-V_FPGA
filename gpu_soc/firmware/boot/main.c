/* Flash -> DDR stage loader. SPI register protocol follows the official Sapphire
   MIT driver (Copyright 2025 SaxonSoc contributors; see bsp/include/LICENSE.MD).
   Boot never writes Flash. Bad/missing images leave JTAG download available. */
#include <stdint.h>
#include "soc.h"
#include "../memory.h"
#define R(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define S(o) R(SYSTEM_SPI_0_IO_CTRL+(o))
#define U(o) R(SYSTEM_UART_0_IO_CTRL+(o))
static uint32_t ticks(void){return R(SYSTEM_CLINT_CTRL+0xbff8u);}
static void tx(char c){while(!((U(4)>>16)&255u)){} U(0)=(uint8_t)c;}
static void msg(const char *p,uint32_t v){while(*p)tx(*p++);for(int n=28;n>=0;n-=4)tx("0123456789abcdef"[(v>>n)&15u]);tx('\r');tx('\n');}
static void stop(uint32_t why){msg("BOOT WAIT=",why);R(MAILBOX_BASE)=0xb0070000u|why;for(;;){}}
static void command(uint32_t c){uint32_t t=ticks();while(!(S(4)&65535u))if(ticks()-t>10000000u)stop(1);S(0)=c;}
static uint8_t response(void){uint32_t t=ticks();while(!(S(4)>>16))if(ticks()-t>10000000u)stop(2);return (uint8_t)S(0);}
static void select_(void){command(0x880);}
static void deselect(void){command(0x800);uint32_t t=ticks();while(ticks()-t<2000u){}}
static void read_flash(uint32_t a,uint8_t *dst,uint32_t size){
 select_();command(0x103);command(0x100|((a>>16)&255));command(0x100|((a>>8)&255));command(0x100|(a&255));
 while(size){uint32_t n=size>64?64:size;for(uint32_t i=0;i<n;i++)command(0x200);for(uint32_t i=0;i<n;i++)*dst++=response();size-=n;}
 deselect();
}
static uint32_t crc32(const uint8_t *p,uint32_t n){
 uint32_t c=~0u;while(n--){c^=*p++;for(uint32_t j=0;j<8;j++)c=(c>>1)^(0xedb88320u & (0u-(c&1u)));}return ~c;
}
void boot_main(void){
 U(8)=54;U(12)=7;
 msg("BOOT OCR32 DDR ABI=",APP_ABI);
 /* Gate on scanout pixel-clock lock (video @0xf8100100, status bit2): the old
    blit-ready bit at 0xf8100004 no longer exists in this memory map. */
 uint32_t t=ticks();while(!(R(IO_APB_SLAVE_0_INPUT+0x104u)&4u))if(ticks()-t>200000000u)stop(3);
 S(8)=0;S(0x20)=4;S(0x24)=5;S(0x28)=2;S(0x2c)=7;
 deselect();select_();command(0x1ab);deselect();
 select_();command(0x19f);command(0x200);command(0x200);command(0x200);
 uint32_t id=(uint32_t)response()<<16;id|=(uint32_t)response()<<8;id|=response();deselect();
 msg("FLASH JEDEC=",id);if(!id || id==0xffffffu)stop(4);
 uint32_t h[8];read_flash(APP_FLASH_OFFSET,(uint8_t *)h,sizeof(h));
 if(h[0]!=APP_MAGIC || h[1]!=APP_ABI || h[2]!=APP_BASE || h[3]!=APP_BASE || !h[4] || h[4]>APP_MAX_BYTES || crc32((uint8_t *)h,28)!=h[7])stop(5);
 read_flash(APP_FLASH_OFFSET+32,(uint8_t *)(uintptr_t)APP_BASE,h[4]);
 if(crc32((uint8_t *)(uintptr_t)APP_BASE,h[4])!=h[5])stop(6);
 msg("FLASH TO DDR bytes=",h[4]);
 __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence.i":::"memory");
 ((void(*)(void))(uintptr_t)APP_BASE)();stop(7);
}
