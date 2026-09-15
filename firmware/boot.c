// UART bootloader: receive an application image or an asset blob over the
// serial port, place it in DDR and jump to the application. Same idea as the
// official SaxonSoc bootloader (on-chip RAM loader -> DDR at 0x1000 -> jump),
// except the image arrives over UART instead of SPI Flash, so nothing is
// written to Flash during development.
//
// Frames from the host (all little-endian):
//   'APP1' | u32 length | <length bytes> | u32 byte-sum      -> load app at 0x1000 and jump
//   'ASET' | u32 addr   | u32 length | <length bytes> | u32 byte-sum  -> write asset, keep waiting
// The loader verifies the sum, replies "OK ..." (or "OKA ..." for an asset)
// and either jumps or goes back to waiting.
#include <stdint.h>
#include "soc.h"
#include "clint.h"
// The spiflash driver calls the BSP's microsecond delay; provide the same macro
// without pulling in the whole BSP.
#define bsp_uDelay(usec) clint_uDelay(usec, SYSTEM_CLINT_HZ, SYSTEM_CLINT_CTRL)
#include "spiFlash.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define UART SYSTEM_UART_0_IO_CTRL
#define APP_BASE 0x00001000u
#define APP_MAX  0x000A0000u
#define APP_FLASH 0x00380000u      // user application slot in the SPI flash
#define MAP_FLASH 0x00400000u      // pre-rendered stage map slot
// —— 应用中心 ——
// 一个位流里可以放多个应用；本镜像加载哪一个由 RR_BOOT_SLOT 决定（编译期）。
// 菜单应用链接在 0xC0000（DDR 应用区之上、帧缓冲之下），自己再把游戏 app
// 装回 0x1000 并跳转，所以同一镜像内切应用不需要重新配置器件。
#ifndef RR_BOOT_SLOT
#define RR_BOOT_SLOT APP_FLASH
#endif
#ifndef RR_BOOT_TAG
#define RR_BOOT_TAG "app"
#endif
#define BLIT_APB 0xf8100000u       // 引擎寄存器窗口（含应用中心的 0xb4）
#define MAGIC 0x50414251u          // 'QBAP'
#define MAGIC_MAP 0x314d4251u      // 'QBM1'
#define MAP_DEST 0x00400000u

static void putc_(char c) { while(((REG(UART+4)>>16)&0xff)==0){} REG(UART)=(uint32_t)c; }
static void puts_(const char *s) { while(*s) putc_(*s++); }
static void hex(uint32_t v) { for(int n=28;n>=0;n-=4) putc_("0123456789abcdef"[(v>>n)&15]); }
static char getc_(void) {
  while(((REG(UART+4)>>24)&0xff)==0) {}
  return (char)(REG(UART)&0xff);
}
static int try_getc_(char *c) {
  if(((REG(UART+4)>>24)&0xff)==0) return 0;
  *c = (char)(REG(UART)&0xff);
  return 1;
}
static uint32_t get_u32(void) {
  uint32_t v=0;
  for(int i=0;i<4;i++) v|=((uint32_t)(uint8_t)getc_())<<(8*i);
  return v;
}
static uint32_t mtime_(void) { return REG(SYSTEM_CLINT_CTRL+0xbff8u); }

// Boot the application stored in the SPI flash, if one is present.
// Layout at APP_FLASH: 'QBAP' | u32 length | u32 reserved | u32 reserved | image
static int boot_from_flash(void) {
  volatile uint32_t *hdr = (volatile uint32_t *)(uintptr_t)0xf9000c00u;   // scratch
  spiFlash_init(SYSTEM_SPI_0_IO_CTRL, 0);
  spiFlash_wake(SYSTEM_SPI_0_IO_CTRL, 0);
  spiFlash_exit4ByteAddr(SYSTEM_SPI_0_IO_CTRL, 0);
  spiFlash_f2m(SYSTEM_SPI_0_IO_CTRL, 0, RR_BOOT_SLOT, 0xf9000c00u, 16);
  if(hdr[0] != MAGIC) return 0;
  uint32_t len  = hdr[1];
  uint32_t dest = hdr[2] ? hdr[2] : APP_BASE;   // word[2] = 载入地址，0 = 0x1000
  if(len == 0u || len > APP_MAX) return 0;
  if(dest < APP_BASE || (dest & 3u) || dest + len > 0x01000000u) return 0;
  spiFlash_f2m(SYSTEM_SPI_0_IO_CTRL, 0, RR_BOOT_SLOT + 16u, dest, len);
#ifdef RR_BOOT_MAP
  // The pre-rendered stage map lives in flash too, so a cold boot has it.
  spiFlash_f2m(SYSTEM_SPI_0_IO_CTRL, 0, MAP_FLASH, 0xf9000c00u, 16);
  if(hdr[0] == MAGIC_MAP) {
    uint32_t mlen = hdr[1];
    if(mlen != 0u && mlen <= 0x00800000u) {
      spiFlash_f2m(SYSTEM_SPI_0_IO_CTRL, 0, MAP_FLASH + 16u, MAP_DEST, mlen);
      puts_("BOOT: stage map copied, len="); hex(mlen); puts_("\r\n");
    }
  }
#endif
  __asm__ volatile("fence iorw,iorw" ::: "memory");
  puts_("BOOT: image "); puts_(RR_BOOT_TAG);
  puts_(" app 0x"); hex(RR_BOOT_SLOT);
  puts_(" len="); hex(len); puts_(" -> 0x"); hex(dest); puts_("\r\n");
  __asm__ volatile(".word 0x500F\nfence.i" ::: "memory");
  ((void (*)(void))(uintptr_t)dest)();
  puts_("BOOT: app returned\r\n");
  return 1;
}

void main(void) {
  REG(UART+8)=107; REG(UART+12)=7;
  puts_("\r\nBOOT: on-chip loader (flash boot + UART update)\r\n");
  // 一眼确认位流版本 + 应用中心寄存器在位：0xac 应是 0x26091504（含 CBSEL/CONFIG）
  {
    uint32_t rev = REG(BLIT_APB + 0xac);
    uint32_t ctr = REG(BLIT_APB + 0xb4);
    puts_("BOOT: hw "); hex(rev);
    puts_(" boot_ctr "); hex(ctr);       // bit[1:0]=CBSEL bit8=CONFIG bit9=cfg_ERROR
    puts_("\r\n");
  }

  // Give the host a short window to interrupt and update over UART; otherwise
  // start the flashed application automatically. A byte consumed here is
  // harmless: the host always sends a 'R' prefix before its frame.
  uint32_t t0 = mtime_();
  char c = 0;
  int interrupted = 0;
  while((uint32_t)(mtime_()-t0) < 150000000u) {
    if(try_getc_(&c)) { interrupted = 1; break; }
  }
  if(!interrupted) {
    (void)boot_from_flash();
    puts_("BOOT: no flash image, staying in the UART loader\r\n");
  }

  for(;;) {
    puts_("BOOT: waiting (APP1 len data sum | ASET addr len data sum)\r\n");
    uint32_t magic=0; int asset=0;
    for(;;) {
      magic=(magic>>8)|((uint32_t)(uint8_t)getc_()<<24);
      if(magic==0x31505041u) { asset=0; break; }   // 'APP1'
      if(magic==0x54455341u) { asset=1; break; }   // 'ASET'
    }

    uint32_t addr = asset ? get_u32() : APP_BASE;
    uint32_t len  = get_u32();
    if(len==0u || (asset ? (addr<0x00100000u || addr+len>0x01000000u) : (len>APP_MAX))) {
      puts_("ERR args addr="); hex(addr); puts_(" len="); hex(len); puts_("\r\n"); continue;
    }

    volatile uint8_t *p=(volatile uint8_t *)(uintptr_t)addr;
    uint32_t s=0;
    for(uint32_t i=0;i<len;i++) { uint8_t b=(uint8_t)getc_(); p[i]=b; s+=b; }

    uint32_t want=get_u32();
    if(s!=want) { puts_("ERR sum "); hex(s); putc_(' '); hex(want); puts_("\r\n"); continue; }

    __asm__ volatile("fence iorw,iorw" ::: "memory");
    if(asset) {
      puts_("OKA addr="); hex(addr); puts_(" len="); hex(len); puts_(" sum="); hex(s); puts_("\r\n");
      continue;
    }
    puts_("OK len="); hex(len); puts_(" sum="); hex(s); puts_("\r\n");
    __asm__ volatile(".word 0x500F\nfence.i" ::: "memory");
    ((void (*)(void))(uintptr_t)APP_BASE)();
    puts_("BOOT: app returned\r\n");
  }
}
