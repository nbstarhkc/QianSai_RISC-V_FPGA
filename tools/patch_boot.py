#!/usr/bin/env python3
"""把片上 loader 改成"应用中心"版：

1) QBAP 头 word[2] 变成「载入地址」（0 = 老行为 0x1000）。应用中心菜单链接在
   0xC0000，落在 DDR 应用区（0x1000..0xB0000）之上、帧缓冲（0x100000）之下，
   于是菜单可以把游戏 app 装回 0x1000 再跳转，不会自我覆盖 → 选 rrootage 连
   重配置都不用。
2) 应用槽偏移由 RR_BOOT_SLOT 决定（默认还是 0x380000）：同一份 loader 编出
   不同镜像，各自加载自己的 app 槽。
3) stage map（QBM1）拷贝只在 RR_BOOT_MAP 打开时做（本工程的镜像不需要）。
4) 启动横幅打印 hw 修订号与镜像标签，上板一眼看出跑的是哪个位流/哪个镜像。
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BOOT_C = os.path.join(ROOT, 'board', 'firmware', 'boot.c')

OLD_DEFS = """#define APP_BASE 0x00001000u
#define APP_MAX  0x000A0000u
#define APP_FLASH 0x00380000u      // user application slot in the SPI flash
#define MAP_FLASH 0x00400000u      // pre-rendered stage map slot"""

NEW_DEFS = """#define APP_BASE 0x00001000u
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
#define BLIT_APB 0xf8100000u       // 引擎寄存器窗口（含应用中心的 0xb4）"""

OLD_FN_START = "static int boot_from_flash(void) {"
NEW_FN = """static int boot_from_flash(void) {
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
      puts_("BOOT: stage map copied, len="); hex(mlen); puts_("\\r\\n");
    }
  }
#endif
  __asm__ volatile("fence iorw,iorw" ::: "memory");
  puts_("BOOT: image "); puts_(RR_BOOT_TAG);
  puts_(" app 0x"); hex(RR_BOOT_SLOT);
  puts_(" len="); hex(len); puts_(" -> 0x"); hex(dest); puts_("\\r\\n");
  __asm__ volatile(".word 0x500F\\nfence.i" ::: "memory");
  ((void (*)(void))(uintptr_t)dest)();
  puts_("BOOT: app returned\\r\\n");
  return 1;
}"""

OLD_MAIN_BANNER = """  REG(UART+8)=107; REG(UART+12)=7;
  puts_("\\r\\nBOOT: on-chip loader (flash boot + UART update)\\r\\n");"""

NEW_MAIN_BANNER = """  REG(UART+8)=107; REG(UART+12)=7;
  puts_("\\r\\nBOOT: on-chip loader (flash boot + UART update)\\r\\n");
  // 一眼确认位流版本 + 应用中心寄存器在位：0xac 应是 0x26091504（含 CBSEL/CONFIG）
  {
    uint32_t rev = REG(BLIT_APB + 0xac);
    uint32_t ctr = REG(BLIT_APB + 0xb4);
    puts_("BOOT: hw "); hex(rev);
    puts_(" boot_ctr "); hex(ctr);       // bit[1:0]=CBSEL bit8=CONFIG bit9=cfg_ERROR
    puts_("\\r\\n");
  }"""


def main():
    raw = open(BOOT_C, 'rb').read()
    crlf = b'\r\n' in raw
    text = raw.decode('utf-8').replace('\r\n', '\n')

    def rep(old, new):
        n = text.count(old)
        if n != 1:
            raise SystemExit('!! boot.c: 期望 1 处匹配，实际 %d 处:\n%s' % (n, old[:100]))
        return text.replace(old, new)

    if 'RR_BOOT_SLOT' in text:
        print('skip (already patched) board/firmware/boot.c')
    else:
        text = rep(OLD_DEFS, NEW_DEFS)
        # 整段替换 boot_from_flash
        start = text.index(OLD_FN_START)
        end = text.index('void main(void) {')
        text = text[:start] + NEW_FN + '\n\n' + text[end:]
        text = rep(OLD_MAIN_BANNER, NEW_MAIN_BANNER)
        open(BOOT_C, 'wb').write(text.replace('\n', '\r\n').encode('utf-8') if crlf
                                 else text.encode('utf-8'))
        print('patched board/firmware/boot.c')


if __name__ == '__main__':
    main()
