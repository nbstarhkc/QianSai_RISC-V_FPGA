/* rr_board.c — 板端胶水：串口 printf、DDR 竞技场、以及把 sim 的"引擎模型 API"
 * 换成真的 blit_dma_v2 驱动（blit2.c）。
 *
 * 游戏侧（sim/*.c）完全不知道自己跑在板上：它以为 `blit2_desc_write` 写进了模型、
 * `blit2_queue_run` 是模型在跑；实际上描述符落进 DDR 的 0x360000 环、门铃交给引擎。
 */
#include "rr_board.h"

#include <stdarg.h>

#include "blit2.h"                 /* 板端驱动（blit2_drv_init / present / wait_vsync） */
#include "atlas_table.h"           /* g_rr_atlas / RR_ATLAS_BLOB_SIZE（tools/bake_board_assets.py） */
#include "barrage_table.h"         /* g_rr_barrage / RR_BARRAGE_BLOB_SIZE */
#include "foe_sim.h"               /* foe_load_barrage_mem */

/* ---- 资源 blob：objcopy -I binary 生成（符号名 = 路径把非字母数字换成下划线） ---- */
extern const uint8_t _binary_firmware_assets_atlas_blob_bin_start[];
extern const uint8_t _binary_firmware_assets_barrage_blob_bin_start[];

/* ---------------- 串口 ---------------- */
#define RR_UART   0xf8010000u      /* SYSTEM_UART_0_IO_CTRL（board/bsp/include/soc.h） */
#define RR_REG(a) (*(volatile uint32_t *)(uintptr_t)(a))

static void uart_putc_blocking(char c)
{
    while (((RR_REG(RR_UART + 4u) >> 16) & 0xffu) == 0u) { }
    RR_REG(RR_UART) = (uint32_t)(uint8_t)c;
}

/* Runtime diagnostics must not block a frame for tens of milliseconds at
 * 115200 baud. Startup/upload/screenshot data retain the blocking path. */
static char log_ring[2048];
static unsigned log_rd, log_wr, log_async;
unsigned rr_log_dropped;
void rr_log_poll(void)
{
    unsigned budget=64;
    while(log_rd!=log_wr && budget-- && ((RR_REG(RR_UART+4u)>>16)&0xffu)) {
        RR_REG(RR_UART)=(uint8_t)log_ring[log_rd];
        log_rd=(log_rd+1u)&2047u;
    }
}
void rr_log_set_async(int enable) { log_async=(unsigned)enable; }
static void uart_putc(char c)
{
    unsigned next;
    if(!log_async) { uart_putc_blocking(c); return; }
    next=(log_wr+1u)&2047u;
    if(next==log_rd) { rr_log_dropped++; return; }
    log_ring[log_wr]=c; log_wr=next;
}

typedef struct { char* buf; size_t cap; size_t len; } Sink;

static void sk_put(Sink* s, char c)
{
    if (s->buf) {
        if (s->cap && s->len + 1u < s->cap) s->buf[s->len] = c;
    } else {
        if (c == '\n') uart_putc('\r');
        uart_putc(c);
    }
    s->len++;
}

static void sk_str(Sink* s, const char* p) { while (*p) sk_put(s, *p++); }

static void sk_uint(Sink* s, unsigned long long v, int base, int upper, int width, char pad)
{
    char tmp[24];
    int n = 0;
    const char* dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = dig[v % (unsigned)base]; v /= (unsigned)base; }
    while (width > n) { sk_put(s, pad); width--; }
    while (n) sk_put(s, tmp[--n]);
}

static void sk_int(Sink* s, long long v, int width, char pad)
{
    if (v < 0) { sk_put(s, '-'); sk_uint(s, (unsigned long long)(-v), 10, 0, width ? width - 1 : 0, pad); }
    else sk_uint(s, (unsigned long long)v, 10, 0, width, pad);
}

/* 支持：%[-][0][width][l|ll]d/u/x/X/s/c/% 以及 %f（保留 1 位小数，够诊断用）*/
static void rr_vformat(Sink* s, const char* fmt, va_list ap)
{
    while (*fmt) {
        int width = 0, left = 0, zero = 0, lng = 0, dec = 1;
        if (*fmt != '%') { sk_put(s, *fmt++); continue; }
        fmt++;
        if (*fmt == '-') { left = 1; fmt++; }
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        if (*fmt == '.') { fmt++; while (*fmt >= '0' && *fmt <= '9') { dec = dec * 10 + (*fmt - '0'); fmt++; } }
        while (*fmt == 'l') { lng++; fmt++; }
        (void)left;
        switch (*fmt) {
        case 'd': case 'i':
            if (lng >= 2) sk_int(s, va_arg(ap, long long), width, zero ? '0' : ' ');
            else sk_int(s, (long long)va_arg(ap, int), width, zero ? '0' : ' ');
            break;
        case 'u':
            if (lng >= 2) sk_uint(s, va_arg(ap, unsigned long long), 10, 0, width, zero ? '0' : ' ');
            else sk_uint(s, (unsigned long long)va_arg(ap, unsigned int), 10, 0, width, zero ? '0' : ' ');
            break;
        case 'x': case 'X':
            if (lng >= 2) sk_uint(s, va_arg(ap, unsigned long long), 16, *fmt == 'X', width, zero ? '0' : ' ');
            else sk_uint(s, (unsigned long long)va_arg(ap, unsigned int), 16, *fmt == 'X', width, zero ? '0' : ' ');
            break;
        case 'p':
            sk_str(s, "0x");
            sk_uint(s, (unsigned long long)(uintptr_t)va_arg(ap, void*), 16, 0, 8, '0');
            break;
        case 'c': sk_put(s, (char)va_arg(ap, int)); break;
        case 's': { const char* p = va_arg(ap, const char*); sk_str(s, p ? p : "(null)"); break; }
        case 'f': {
            double d = va_arg(ap, double);
            long long ip = (long long)d;
            long long fp, lim = 1;
            int k, nd = 0;
            char digs[12];
            for (k = 0; k < dec && k < 9; k++) lim *= 10;
            fp = (long long)((d - (double)ip) * (double)lim + (d < 0 ? -0.5 : 0.5));
            if (fp < 0) fp = -fp;
            if (ip == 0 && d < 0) sk_put(s, '-');
            sk_int(s, ip, width, zero ? '0' : ' ');
            if (dec > 0) {
                sk_put(s, '.');
                for (k = 0; k < dec; k++) { digs[nd++] = (char)('0' + (int)(fp % 10)); fp /= 10; }
                while (nd < dec) digs[nd++] = '0';
                for (k = nd - 1; k >= 0; k--) sk_put(s, digs[k]);
            }
            break;
        }
        case '%': sk_put(s, '%'); break;
        case 0: return;
        default: sk_put(s, '%'); sk_put(s, *fmt); break;
        }
        fmt++;
    }
}

int rr_printf(const char* fmt, ...)
{
    Sink s = { 0, 0, 0 };
    va_list ap;
    va_start(ap, fmt);
    rr_vformat(&s, fmt, ap);
    va_end(ap);
    return (int)s.len;
}

int rr_snprintf(char* buf, size_t n, const char* fmt, ...)
{
    Sink s = { buf, n, 0 };
    va_list ap;
    if (n == 0) return 0;
    va_start(ap, fmt);
    rr_vformat(&s, fmt, ap);
    va_end(ap);
    buf[(s.len < n) ? s.len : (n - 1u)] = 0;
    return (int)s.len;
}

/* 游戏/渲染层的调用点直接用这两个名字 */
int printf(const char* fmt, ...) __attribute__((alias("rr_printf")));
int snprintf(char* buf, size_t n, const char* fmt, ...) __attribute__((alias("rr_snprintf")));

/* ---------------- DDR 竞技场（大对象） ---------------- */
static uint32_t g_arena = RR_ARENA_BASE;

void* rr_arena_alloc(uint32_t bytes, uint32_t align)
{
    uint32_t a = (g_arena + (align ? align - 1u : 0u)) & ~(align ? align - 1u : 0u);
    if (a + bytes > DMA_HI) return 0;
    g_arena = a + bytes;
    return (void*)(uintptr_t)a;
}

/* ---------------- 引擎模型 API → 真引擎 ---------------- */
Blit2 blit2;

uint8_t* blit2_ddr(void) { return (uint8_t*)(uintptr_t)DDR_BASE; }

static uint32_t g_cell_alloc = RR_ALLOC_BASE;

uint32_t blit2_alloc(uint32_t nbytes)
{
    uint32_t a = (g_cell_alloc + 3u) & ~3u;
    if (a + nbytes > RR_ARENA_BASE) return 0;       /* 别闯进竞技场 */
    g_cell_alloc = a + nbytes;
    return a;
}

/* 三缓冲：FB2 在 0x480000（scanout 只接受这三个基址；邻居固件也是这么用的）。
 * 画完的帧用"扫描输出不忙就换页"的方式 present —— 不等 vsync 也不撕裂。 */
#define FB2_BASE 0x00480000u
uint32_t blit2_fb(int which)
{
    if (which == 2) return FB2_BASE;
    return which ? FB1_BASE : FB0_BASE;
}
int blit2_sc_pending(void) { return (int)((blit2_hal_read(SCANOUT_APB_BASE + SC_STATUS) >> 1) & 1u); }

/* UART0 非阻塞读一个字节（寄存器布局照 board/firmware/boot.c：
 * +0 = 数据，+4 的 [31:24] = RX 非空、[23:16] = TX 可写）。返回 -1 表示没有数据。 */
/* 原始字节流写出（截图用）。115200 波特下 1.2 MB 约 107 s。 */

void rr_uart_write(const uint8_t* p, uint32_t n)

{

    uint32_t i;

    while(log_rd!=log_wr) rr_log_poll();
    for (i = 0; i < n; i++) uart_putc_blocking((char)p[i]);

}



/* 板载 4 个按键：GPIO0 数据寄存器，低有效（1 = 按下）。

 * 约定照邻居 board/firmware/ecs.c：KEY1=上 KEY2=左 KEY3=下 KEY4=右。 */

uint32_t rr_keys(void)

{

    return (~RR_REG(0xf8015000u)) & 0xfu;

}



int rr_uart_getc(void)
{
    if (((RR_REG(RR_UART + 4u) >> 24) & 0xffu) == 0u) return -1;
    return (int)(RR_REG(RR_UART) & 0xffu);
}

#ifdef RR_USB_HW
static unsigned pad_available, pad_initialized, pad_last_a, pad_previous;
static unsigned pad_poll_cycles_max, pad_poll_cycles_sum, pad_poll_samples;
static inline uint32_t pad_cycles(void) {
    return blit2_hal_tick();
}
int rr_gamepad_poll(int *dx, int *dy)
{
    unsigned state, count, confirm=0, elapsed;
    uint32_t started;
    *dx=0; *dy=0;
    if(!pad_initialized) {
        pad_available=RR_REG(0xf81002fcu)==0x50414432u;
        pad_initialized=1;
        rr_printf("[pad] autonomous hardware %s\n",pad_available ? "ready" : "missing");
        if(pad_available) pad_last_a=RR_REG(0xf8100280u)>>16;
    }
    if(!pad_available) return 0;
    started=pad_cycles();
    /* One atomic snapshot: no USB polling, enumeration or transfer waits here. */
    state=RR_REG(0xf8100280u);
    count=state>>16;
    if(state&1u) {
        *dx=(int)((state>>2)&1u)-(int)((state>>1)&1u);
        *dy=(int)((state>>4)&1u)-(int)((state>>3)&1u);
        confirm=count!=pad_last_a;
    }
    pad_last_a=count;
    elapsed=pad_cycles()-started;
    if(elapsed>pad_poll_cycles_max) pad_poll_cycles_max=elapsed;
    pad_poll_cycles_sum+=elapsed; pad_poll_samples++;
    if((state&63u)!=pad_previous || confirm) {
        rr_printf("[pad] valid=%u dx=%d dy=%d confirm=%u A=%u\n",
                  state&1u,*dx,*dy,confirm,(state>>5)&1u);
        pad_previous=state&63u;
    }
    return (int)confirm;
}
void rr_gamepad_stats(void)
{
    if(pad_available && pad_poll_samples) {
        rr_printf("[pad] reports=%u errors=%u poll_cycles avg=%u max=%u samples=%u\n",
            (unsigned)RR_REG(0xf8100284u),(unsigned)RR_REG(0xf8100288u),
            pad_poll_cycles_sum/pad_poll_samples,pad_poll_cycles_max,pad_poll_samples);
        pad_poll_cycles_max=0; pad_poll_cycles_sum=0; pad_poll_samples=0;
    }
}
#endif

/* ---------------- 双描述符环 + 异步提交（CPU 与引擎并行） ----------------
 * 一帧从『建命令 -> 等引擎画完』变成：
 *   建第 N 帧命令（此时引擎还在画第 N-1 帧）-> 等引擎空闲 -> 敲门铃 -> present 第 N-1 帧
 * 于是 CPU 的建命令时间被藏进引擎的执行时间里，不再空等。
 * RTL 前提（blit_dma_v2.v 已具备）：门铃时锁存 qf_base/qf_count；busy 期间允许
 * 改写 0x6c/0x70。两个环交替，写同一环前必须确认它的上一批（N-2 帧）已画完。 */
#define RR_RING_SIZE  2048u          /* 每环 2048 条描述符（160 KB） */
static uint32_t g_ring_base[2] = { RR_DESC_BASE, RR_DESC_BASE + RR_RING_SIZE * 80u };
/* RTL 能力位（0xa4）：bit3 = 门铃队列（忙时也能提交）→ 提交前不必自旋等引擎空闲。
 * 旧位流没有这一位，软件必须回退到 ring_wait_idle()，否则批会被丢掉。 */
static uint32_t blit2_caps;
static int      g_ring_cur;
uint32_t blit2_ext_features;
uint32_t blit2_ring_bg_params(void)
{
    return RR_DESC_BASE + 2u*RR_RING_SIZE*80u + (uint32_t)g_ring_cur*128u;
}
static uint32_t g_done_expect;       /* 已提交批次的 desc_done 累计目标 */

void blit2_ring_select(int ring)
{
    g_ring_cur = ring & 1;
    blit2_hal_write(BLIT2_APB_BASE + BL2_DESC_BASE, g_ring_base[g_ring_cur]);
}

uint32_t blit2_ring_size(void) { return RR_RING_SIZE; }
uint32_t blit2_ring_done(void) { return blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE); }
uint32_t blit2_ring_expect(void) { return g_done_expect; }

/* 等待循环里的看门狗：每 2 s 打一行状态，用来定位"卡在哪一步"。 */
static void wd_line(const char* tag, uint32_t t0, uint32_t extra)
{
    rr_printf("[rr] STUCK in %s: %u ms  status=%x done=%x expect=%x extra=%x\n",
              tag, (unsigned)((blit2_hal_tick() - t0) / 100000u),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + BL2_STATUS),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE),
              (unsigned)g_done_expect, (unsigned)extra);
    rr_printf("[rr]  db ok=%x q=%x drop=%x over=%x batch=%x pend=%x desc_idx=%x\n",
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + 0xb8u),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + 0xbcu),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + 0xc0u),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + 0xc4u),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + 0xc8u),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + 0xccu),
              (unsigned)blit2_hal_read(BLIT2_APB_BASE + 0x78u));
}

/* 等引擎把已提交的批次全部画完（下次写同一环、以及 present 前调用）。
 * 这里是**死等**：慢阶段（碎片爆发时引擎可能 ~1 s/帧）CPU 合法地等好几秒，不能当错误；
 * 超时后更不能返回去复用引擎正在读的环（会踩踏画面）。只记一次 slow 警告，供上层打印。 */
uint32_t blit2_slow_ms;            /* 最近一次 ring_wait 的等待时长（ms），用于观察慢帧 */
void blit2_ring_wait(uint32_t target)
{
    uint32_t t0 = blit2_hal_tick();
    uint32_t next = t0;
    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) {
        if ((uint32_t)(blit2_hal_tick() - next) > 200000000u) { next = blit2_hal_tick(); wd_line("ring_wait", t0, target); }
        /* 3 s 还等不到就把这一批当丢弃：宁可少一帧，也不能让 CPU 永远卡在这里。
         * 引擎真卡住的话后面每批都会走到这里，日志会连续报出来。 */
        if ((uint32_t)(blit2_hal_tick() - t0) > 250000000u) {   /* 2.5 s：重帧合法等待约 1 s */
            wd_line("ring_wait_giveup", t0, target);
            g_done_expect = blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE);
            break;
        }
    }
    blit2_slow_ms = (uint32_t)((blit2_hal_tick() - t0) / 100000u);
    blit2.est_cycles = (uint64_t)blit2_hal_read(BLIT2_APB_BASE + BL2_CYCLES);
    blit2.last_error = blit2_hal_read(BLIT2_APB_BASE + BL2_ERRCODE);
}

/* 带看门狗的 wait_idle（blit2.c 里的那个是共享的，不动它） */
static void ring_wait_idle(void)
{
    uint32_t t0 = blit2_hal_tick(), next = t0;
    while (blit2_hal_read(BLIT2_APB_BASE + BL2_STATUS) & 1u) {
        if ((uint32_t)(blit2_hal_tick() - next) > 200000000u) { next = blit2_hal_tick(); wd_line("submit_idle", t0, 0); }
    }
}

/* 敲门铃（不等待）。门铃只在引擎空闲时被接受，所以先等 idle。 */
void blit2_ring_submit(void)
{
    uint32_t n = blit2.desc_count;
    if (n == 0u) return;
    if (n > RR_RING_SIZE) { blit2.last_error = 0xbad; return; }
    blit2_hal_barrier();                      /* 描述符先落到 DDR */
    if (blit2_caps & 8u) {
        /* 新 RTL：门铃可排队 —— 不等引擎画完，只确认"没有第二个排队批"（环纪律保证
         * 同一时刻最多 1 个 pending；若真命中就等它被取走，带看门狗）。 */
        uint32_t t0 = blit2_hal_tick();
        while (blit2_hal_read(BLIT2_APB_BASE + BL2_STATUS) & 0x10u) {
            if ((uint32_t)(blit2_hal_tick() - t0) > 200000000u) break;   /* 2s 兜底 */
        }
    } else {
        ring_wait_idle();                     /* 旧 RTL：门铃需要 !busy（带看门狗） */
    }
    g_done_expect += n;
    blit2_hal_write(BLIT2_APB_BASE + BL2_DESC_COUNT, n);
    blit2_hal_write(BLIT2_APB_BASE + BL2_CONTROL, 4u);   /* bit2 queue_go */
}

void blit2_desc_write(int idx, const uint32_t d[20])
{
    uint32_t* p = (uint32_t*)(uintptr_t)(g_ring_base[g_ring_cur] + (uint32_t)idx * 80u);
    int i;
    for (i = 0; i < 20; i++) p[i] = d[i];
}

void blit2_stats_reset(void) { }

int blit2_selftest(void)
{
    uint32_t id = blit2_hal_read(BLIT2_APB_BASE + BL2_ID);
    return (id == 0x424c5432u) ? 0 : 1;
}

/* 门铃 + 等完（板端唯一与模型不同的地方：真引擎是异步的） */
int blit2_queue_run(void)
{
    uint32_t n = blit2.desc_count;
    uint32_t t0, target;
    if (n == 0u || n > 4096u) return 0;
    blit2_hal_barrier();                       /* 描述符必须先落到 DDR */
    blit2_wait_idle();
    target = blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) + n;
    blit2_hal_write(BLIT2_APB_BASE + BL2_DESC_COUNT, n);
    blit2_hal_write(BLIT2_APB_BASE + BL2_CONTROL, 4u);      /* bit2 queue_go */
    t0 = blit2_hal_tick();
    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) {
        if ((uint32_t)(blit2_hal_tick() - t0) > 200000000u) { blit2.last_error = 0xdead; return -1; }
    }
    blit2.desc_done += n;
    blit2.est_cycles = (uint64_t)blit2_hal_read(BLIT2_APB_BASE + BL2_CYCLES);
    blit2.last_error = blit2_hal_read(BLIT2_APB_BASE + BL2_ERRCODE);
    if (blit2.last_error) return -1;
    return (int)n;
}

/* ---------------- 资源 ---------------- */
int rr_assets_load(void)
{
    /* 图集：blob 本身就是"按 DDR 顺序打包好的像素"，一次 memcpy 到落点，
     * cell 表里存的是相对偏移 —— 板端只把基址加上去，不再逐 cell 拷贝。 */
    uint8_t* dst = (uint8_t*)(uintptr_t)RR_ATLAS_BASE;
    uint32_t i;
    for (i = 0; i < RR_ATLAS_BLOB_SIZE; i++) dst[i] = _binary_firmware_assets_atlas_blob_bin_start[i];
    d2_init_mem(g_rr_atlas, RR_ATLAS_CELLS, RR_ATLAS_BASE);
    /* 弹幕：原地解析（blob 在 Flash/rodata 里，4 字节对齐，parser 直接指过去） */
    for (i = 0; i < RR_BARRAGE_COUNT; i++) {
        const uint8_t* p = _binary_firmware_assets_barrage_blob_bin_start + g_rr_barrage[i].off;
        if (foe_load_barrage_mem(p, (int)g_rr_barrage[i].len) < 0) {
            rr_printf("[rr] barrage %s load failed\n", g_rr_barrage[i].name);
            return -1;
        }
    }
    rr_printf("[rr] assets: atlas %u cells %u KiB, barrage %u files %u KiB\n",
              (unsigned)RR_ATLAS_CELLS, (unsigned)(RR_ATLAS_BLOB_SIZE / 1024u),
              (unsigned)RR_BARRAGE_COUNT, (unsigned)(RR_BARRAGE_BLOB_SIZE / 1024u));
    return 0;
}

int rr_barrage_count(void) { return RR_BARRAGE_COUNT; }

void blit2_init(void)
{
    uint32_t i;
    blit2.desc_base = RR_DESC_BASE;
    blit2.desc_count = 0;
    blit2.desc_done = 0;
    blit2.desc_idx = 0;
    blit2.est_cycles = 0;
    blit2.last_error = 0;
    blit2_drv_init(RR_DESC_BASE);
    blit2_ext_features=0;
    if(blit2_hal_read(BLIT2_APB_BASE+0xa0u)==0x52525034u) {
#ifndef RR_EXT_FEATURES
#define RR_EXT_FEATURES 7
#endif
        blit2_caps = blit2_hal_read(BLIT2_APB_BASE+0xa4u);
        blit2_ext_features=RR_EXT_FEATURES & blit2_caps;
        blit2_hal_write(BLIT2_APB_BASE+0xa8u,blit2_ext_features);
        rr_printf("[rr] hw %x ext %u caps %x id %x st %x\n",blit2_hal_read(BLIT2_APB_BASE+0xacu),blit2_ext_features,blit2_caps,blit2_hal_read(BLIT2_APB_BASE+0x98u),blit2_hal_read(BLIT2_APB_BASE+0x04u));
    }
    if ((blit2_hal_read(BLIT2_APB_BASE + 0x98u) & ~3u) == 0x52525030u)
#ifdef RR_NO_RENDER_OPT
        blit2_hal_write(BLIT2_APB_BASE + 0x94u, 0u);
#else
#ifndef RR_RENDER_FEATURES
#define RR_RENDER_FEATURES 7
#endif
        blit2_hal_write(BLIT2_APB_BASE + 0x94u, RR_RENDER_FEATURES);
#endif
    if (blit2_hal_read(BLIT2_APB_BASE + 0x98u) == 0x52525032u ||
        blit2_hal_read(BLIT2_APB_BASE + 0x98u) == 0x52525033u) {
#ifndef RR_BURST_CAP
#define RR_BURST_CAP 128
#endif
        blit2_hal_write(BLIT2_APB_BASE + 0x9cu, RR_BURST_CAP);
    }
    rr_printf("[rr] renderer capability %x features %u burst %u\n",
        blit2_hal_read(BLIT2_APB_BASE + 0x98u),
        blit2_hal_read(BLIT2_APB_BASE + 0x94u),
        blit2_hal_read(BLIT2_APB_BASE + 0x9cu));
    (void)i;
}

#ifdef RR_BOARD
/* start_app.S 的入口（call main）→ 游戏主循环 */
int main(int argc, char** argv);
int main(int argc, char** argv)
{
    (void)argc; (void)argv;
    return rr_game_main();
}
#endif

#ifdef RR_BOARD
/* boss_sim.c / shell_sim.c 里有"按路径加载弹幕"的代码路径（外壳与演示模式用）。
 * 板端不读文件：从路径取基名（去掉目录与扩展名），在预烘表里查，然后原地解析。 */
int foe_load_barrage(const char* path);
int foe_load_barrage(const char* path)
{
    const char* base = path;
    const char* p;
    uint32_t i;
    for (p = path; *p; p++) if (*p == '/') base = p + 1;
    for (i = 0; i < RR_BARRAGE_COUNT; i++) {
        const char* nm = g_rr_barrage[i].name;
        uint32_t j = 0, k = 0, m;
        while (nm[j] && nm[j] != '.') j++;          /* 表里是 .xml */
        while (base[k] && base[k] != '.') k++;      /* 路径是 .bml */
        if (j != k) continue;
        for (m = 0; m < j; m++) if (nm[m] != base[m]) break;
        if (m == j) {
            const uint8_t* d = _binary_firmware_assets_barrage_blob_bin_start
                             + g_rr_barrage[i].off;
            return foe_load_barrage_mem(d, (int)g_rr_barrage[i].len);
        }
    }
    rr_printf("[rr] barrage not in blob: %s\n", base);
    return -1;
}
#endif
