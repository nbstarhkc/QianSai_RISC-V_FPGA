/* menu_main.c — 应用中心（开机自启的"选游戏"菜单）
 *
 * 由片上 loader 从 Flash 应用槽装进 DDR 0xC0000 后运行（见 board/firmware/boot.c）。
 * 菜单本身只用引擎的 SOLID 矩形（8x8 点阵字体逐行游程）画一帧静态画面，选择
 * 变化时重画到另一块帧缓冲再 present，不占引擎时间。
 *
 * 两条"选游戏"的路：
 *   K_APP —— 同一镜像内换应用：把该游戏的 app 从 Flash 槽装到 0x1000 再跳转。
 *            （rrootage 走这条：它就在本镜像上，不需要重新配置器件）
 *   K_IMG —— 换镜像：写引擎寄存器 0xb4 的 CBSEL + CONFIG，让器件从 SPI Flash
 *            自我重配置到那个镜像（幸存者 / 队友主线各自一个镜像）。
 *           该镜像的 loader 会加载它自己的 app。
 *
 * 返回菜单：按板上复位键（器件重新从 Flash 0x0 = golden 镜像启动），
 * 或在本菜单里选 "RECONFIG TO IMAGE 0"。
 */
#include <stdint.h>
#include "blit2.h"
#include "soc.h"
#include "clint.h"
#define bsp_uDelay(usec) clint_uDelay(usec, SYSTEM_CLINT_HZ, SYSTEM_CLINT_CTRL)
#include "spiFlash.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define UART       SYSTEM_UART_0_IO_CTRL
#define GPIO_KEY   0xf8015000u

#define RR_DESC_BASE 0x00360000u
#define APP_BASE     0x00001000u
#define MENU_SLOT    0x00380000u   /* 本菜单自己的 Flash 槽（QBAP 头，dest=0xC0000） */
#define GAME_SLOT    0x00390000u   /* rrootage 游戏 app 的 Flash 槽（dest=0x1000） */
#define MAGIC_APP    0x50414251u   /* 'QBAP' */
#define BOOT_REG     0xb4u         /* 应用中心寄存器：CBSEL/CONFIG */
#define BOOT_MAGIC   0xB0070000u   /* 写 0xb4 时必须带的 magic（防误写） */

/* 配色沿用游戏标题页：深底 + 金色高亮 */
#define C_BG     0xff0d0f12u
#define C_BAR    0xff1b2230u
#define C_PANEL  0xff202836u
#define C_PANEL2 0xff151b26u
#define C_TEXT   0xffe8e8f0u
#define C_DIM    0xff8b94a3u
#define C_GOLD   0xfffaCD3Cu

static void putc_(char c) { while(((REG(UART+4)>>16)&0xff)==0){} REG(UART)=(uint32_t)c; }
static void puts_(const char *s) { while(*s) putc_(*s++); }
static void hex_(uint32_t v) { for(int n=28;n>=0;n-=4) putc_("0123456789abcdef"[(v>>n)&15]); }

/* 抓帧：与游戏同一套格式（"SHOTRAW1" + 12B 头 + 640*480*4 + "SHOTEND1"），
 * 于是 tools/grab_frame.py 直接可用 —— 菜单自己也能被"看"到。 */
static void uart_write_(const uint8_t *p, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) putc_((char)p[i]);
}
static void send_shot(uint32_t fb)
{
    uint32_t hdr[3];
    hdr[0] = FB_W; hdr[1] = FB_H; hdr[2] = 0xFFFFFFFFu;
    puts_("[menu] shot...\r\n");
    uart_write_((const uint8_t *)"SHOTRAW1", 8);
    uart_write_((const uint8_t *)hdr, 12);
    uart_write_((const uint8_t *)(uintptr_t)fb, (uint32_t)FB_W * FB_H * 4u);
    uart_write_((const uint8_t *)"SHOTEND1", 8);
    puts_("[menu] shot sent\r\n");
}

/* ---------------- 8x8 点阵字体 → SOLID 矩形 ---------------- */
extern char font8x8_basic[128][8];

static uint32_t g_dst;                       /* 本次重画的目标帧缓冲基址 */

static void box_(int x, int y, int w, int h, uint32_t color)
{
    if (w <= 0 || h <= 0) return;
    blit2_push_rect(BL2_SOLID, 0,
                    g_dst + (uint32_t)(y * FB_STRIDE + x * 4),
                    w, h, 0, FB_STRIDE, color, 0, 255);
}

static void frame_(int x, int y, int w, int h, int t, uint32_t color)
{
    box_(x, y, w, t, color); box_(x, y + h - t, w, t, color);
    box_(x, y, t, h, color); box_(x + w - t, y, t, h, color);
}

static void text_(int x, int y, int scale, const char *s, uint32_t color)
{
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        if (ch < 128u) {
            const char *g = font8x8_basic[ch];
            int r;
            for (r = 0; r < 8; r++) {
                unsigned bits = (unsigned char)g[r];
                int c = 0;
                while (c < 8) {
                    if (bits & (1u << c)) {          /* 连续置位位合成一条矩形 */
                        int c0 = c;
                        while (c < 8 && (bits & (1u << c))) c++;
                        box_(x + c0 * scale, y + r * scale, (c - c0) * scale, scale, color);
                    } else c++;
                }
            }
        }
        x += 8 * scale;
    }
}

/* ---------------- 菜单模型 ---------------- */
enum { K_APP = 0, K_IMG = 1 };
typedef struct { const char *label; int kind; uint32_t arg; const char *note; } MenuItem;

static const MenuItem g_items[] = {
    { "PLAY rROOTAGE",        K_APP, GAME_SLOT, "load app 0x390000 -> 0x1000" },
    { "RECONFIG TO IMAGE 1",  K_IMG, 1u,        "CBSEL=1 + CONFIG" },
    { "RECONFIG TO IMAGE 0",  K_IMG, 0u,        "reboot this menu image" },
};
#define N_ITEMS ((int)(sizeof(g_items)/sizeof(g_items[0])))

static int g_sel;
static volatile uint32_t g_sink;             /* 防止优化掉读串口 */

static void draw_menu(int sel)
{
    int i, y;
    static int fb = 1;
    fb ^= 1;                                  /* 画不在扫描的那块 */
    g_dst = fb ? FB1_BASE : FB0_BASE;

    blit2_frame_begin();
    box_(0, 0, FB_W, FB_H, C_BG);
    box_(0, 0, FB_W, 76, C_BAR);
    text_(32, 22, 4, "GAME CENTER", C_TEXT);
    text_(360, 30, 2, "3 GAMES / 3 IMAGES", C_GOLD);

    y = 120;
    for (i = 0; i < N_ITEMS; i++) {
        int on = (i == sel);
        box_(48, y, 544, 76, on ? C_PANEL : C_PANEL2);
        if (on) frame_(48, y, 544, 76, 4, C_GOLD);
        text_(84, y + 26, 4, g_items[i].label, on ? C_GOLD : C_DIM);
        y += 96;
    }

    text_(48, 408, 2, g_items[sel].note, C_GOLD);
    text_(48, 436, 2, "KEY2/KEY4 SELECT   KEY3 START", C_DIM);
    text_(48, 456, 2, "UART: WASD SELECT  ENTER START", C_DIM);
}

/* ---------------- 动作 ---------------- */
static void flash_begin(void)
{
    spiFlash_init(SYSTEM_SPI_0_IO_CTRL, 0);
    spiFlash_wake(SYSTEM_SPI_0_IO_CTRL, 0);
    spiFlash_exit4ByteAddr(SYSTEM_SPI_0_IO_CTRL, 0);
}

/* 同镜像内换应用：从 Flash 槽读 QBAP 头 -> 把 app 装到它声明的地址 -> 跳过去 */
static void act_app(uint32_t slot)
{
    volatile uint32_t *hdr = (volatile uint32_t *)(uintptr_t)0xf9000c00u;  /* OCR 里的空闲区 */
    uint32_t len, dest;
    /* 交接干净：等 scanout 上一次 present 落定再走（≤3 ms）。
     * 否则游戏启动时那次 present 会被拒，游戏侧要多等一帧。 */
    {
        uint32_t t0 = blit2_hal_tick();
        while ((blit2_hal_read(SCANOUT_APB_BASE + SC_STATUS) & 2u) &&
               (uint32_t)(blit2_hal_tick() - t0) < 30000u) { }   /* SC_STATUS bit1 = pending */
    }
    puts_("[menu] load app slot 0x"); hex_(slot); puts_("\r\n");
    flash_begin();
    spiFlash_f2m(SYSTEM_SPI_0_IO_CTRL, 0, slot, 0xf9000c00u, 16);
    if (hdr[0] != MAGIC_APP) { puts_("[menu] ERR: no QBAP header in that slot\r\n"); return; }
    len  = hdr[1];
    dest = hdr[2] ? hdr[2] : APP_BASE;
    puts_("[menu] app len="); hex_(len); puts_(" -> 0x"); hex_(dest); puts_("\r\n");
    spiFlash_f2m(SYSTEM_SPI_0_IO_CTRL, 0, slot + 16u, dest, len);
    __asm__ volatile("fence iorw,iorw" ::: "memory");
    /* 换掉正在执行的代码之前必须清缓存：0x500F 是 Sapphire 的 cache 操作 */
    __asm__ volatile(".word 0x500F\nfence.i" ::: "memory");
    puts_("[menu] jump 0x"); hex_(dest); puts_("\r\n");
    ((void (*)(void))(uintptr_t)dest)();
    puts_("[menu] app returned\r\n");
}

/* 换镜像：写 CBSEL + 拉高 CONFIG，器件自己从 SPI Flash 重新配置 */
static void act_img(unsigned img)
{
    uint32_t before = blit2_hal_read(BLIT2_APB_BASE + BOOT_REG);
    uint32_t v = BOOT_MAGIC | ((uint32_t)img & 3u) | (1u << 8);
    puts_("[menu] reconfig -> image "); hex_((uint32_t)img & 3u);
    puts_("  0xb4 before "); hex_(before); puts_("\r\n");
    blit2_hal_write(BLIT2_APB_BASE + BOOT_REG, v);
    puts_("[menu] 0xb4 after  "); hex_(blit2_hal_read(BLIT2_APB_BASE + BOOT_REG)); puts_("\r\n");
    /* 器件马上开始重配置，CPU 会被复位；这里只是等它 */
    for (;;) __asm__ volatile("nop");
}

static int uart_getc_(void)
{
    if (((REG(UART + 4u) >> 24) & 0xffu) == 0u) return -1;
    return (int)(REG(UART) & 0xffu);
}

int main(void)
{
    uint32_t prev = 0;
    int dirty = 1;
    int c;

    puts_("\r\n[menu] GAME CENTER (boot from slot 0x"); hex_(MENU_SLOT); puts_(")\r\n");
    puts_("[menu] hw rev "); hex_(blit2_hal_read(BLIT2_APB_BASE + BL2_HW_REVISION));
    puts_(" caps "); hex_(blit2_hal_read(BLIT2_APB_BASE + BL2_EXT_CAPS));
    puts_(" boot_ctr "); hex_(blit2_hal_read(BLIT2_APB_BASE + BOOT_REG)); puts_("\r\n");

    blit2_drv_init(RR_DESC_BASE);

    for (;;) {
        if (dirty) {
            int rc;
            draw_menu(g_sel);
            rc = blit2_submit();
            if (rc < 0) { puts_("[menu] ERR: engine submit "); hex_((uint32_t)(-rc)); puts_("\r\n"); }
            blit2_present(g_dst);
            puts_("[menu] draw sel="); hex_((uint32_t)g_sel); puts_(" fb=0x"); hex_(g_dst); puts_("\r\n");
            dirty = 0;
        }

        /* 板载四键（低有效）：KEY2=上移/KEY4=下移/KEY3=开始 —— 与标题页一致 */
        {
            uint32_t now = (~REG(GPIO_KEY)) & 0xfu;
            uint32_t edge = now & ~prev;
            prev = now;
            if (edge & 2u) { g_sel = (g_sel + N_ITEMS - 1) % N_ITEMS; dirty = 1; puts_("[menu] key2 up\r\n"); }
            if (edge & 8u) { g_sel = (g_sel + 1) % N_ITEMS; dirty = 1; puts_("[menu] key4 down\r\n"); }
            if (edge & 4u) { puts_("[menu] key3 start\r\n"); goto activate; }
        }
        /* 串口：WASD/方向 = 选择，回车/空格 = 开始（与桌面键盘脚本一致） */
        c = uart_getc_();
        if (c >= 0) {
            g_sink = (uint32_t)c;
            if (c == '\r' || c == '\n' || c == ' ') { puts_("[menu] uart start\r\n"); goto activate; }
            else if (c=='w'||c=='W'||c=='a'||c=='A') { g_sel = (g_sel + N_ITEMS - 1) % N_ITEMS; dirty = 1; }
            else if (c=='s'||c=='S'||c=='d'||c=='D') { g_sel = (g_sel + 1) % N_ITEMS; dirty = 1; }
            else if (c=='p'||c=='P') { send_shot(g_dst); }
            else if (c=='i'||c=='I') { puts_("[menu] hw rev "); hex_(blit2_hal_read(BLIT2_APB_BASE + BL2_HW_REVISION));
                                      puts_(" boot_ctr "); hex_(blit2_hal_read(BLIT2_APB_BASE + BOOT_REG)); puts_("\r\n"); }
        }
        continue;
    activate:
        if (g_items[g_sel].kind == K_APP) act_app(g_items[g_sel].arg);
        else                               act_img(g_items[g_sel].arg);
        /* 动作失败（如槽里没有 app）就退回菜单继续 */
        dirty = 1;
    }
}
