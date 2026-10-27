/* Shared definitions for the BLOB SURVIVORS firmware.
   Split: hw.c (engine driver / UART / frame dump), render.c (font, drawing),
   game.c (simulation, weapons, draft, input), main.c (boot + main loop). */
#ifndef GAME_H
#define GAME_H
#include <stdint.h>
#include "soc.h"
#include "memory.h"
#include "display.h"    /* effective framebuffer / output resolution */
#include "trig.h"       /* generated sin/cos table (no libm, RV32IM has no FPU) */
#include "kit/runtime.h"
#include "affine.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define B(o) REG(IO_APB_SLAVE_0_INPUT+(o))            /* blit engine */
#define V(o) REG(IO_APB_SLAVE_0_INPUT+0x100u+(o))     /* video scanout */
#define KVEC(o) REG(IO_APB_SLAVE_0_INPUT+0x300u+(o))  /* survivor math accel */
#define FPIPE(o) REG(IO_APB_SLAVE_0_INPUT+0x500u+(o)) /* foe mover */
#define U(o) REG(SYSTEM_UART_0_IO_CTRL+(o))
#define M(o) REG(MAILBOX_BASE+(o))                     /* debug mailbox */

#define FB0 DISPLAY_FB0
#define FB1 DISPLAY_FB1
#define FB2 DISPLAY_FB2
/* Effective framebuffer: ARGB8888 at DISPLAY_W x DISPLAY_H, stride 2560 B.
   640x480 is presented as a native 640x480@60 HDMI raster; the old 640x360
   layout remains selectable through display.h + the matching RTL parameters. */
#define STRIDE DISPLAY_STRIDE
#define W DISPLAY_W
#define H DISPLAY_H
#define BGCOL 0xff0e1218u
#define EDGECOL 0xff2a6ea8u
#define HUDCOL 0xff8fe0c0u
#define WARNCOL 0xffff6060u
#define XPCOL 0xff70f0d0u

#define OP_FILL  1u
#define OP_COPY  2u
#define OP_BLEND 3u
#define KEY_MAGENTA 0x00ff00ffu

#define TILES 0x00300000u
#define HUD_H 38u
#define PHASE_FRAMES 60u
#define FRAME_CYCLES 1666667u
#define MAX_ENEMY KE_MAX
#define MAX_BULLET KP_MAX
#define MAX_XP KD_MAX
extern uint32_t score,level,kills,xp,xp_need,health,game_over,menu_open;
extern int32_t player_x,player_y,cam_x,cam_y;
extern uint32_t god_mode,sw_mode,auto_dodge_on,burst_cap,rx_count;
extern uint32_t load_avg,load_peak,eng_mark,work_peak;
extern uint32_t cost_bg,cost_enemy,cost_copy,calls_bg,calls_enemy,calls_copy;
extern uint32_t cpu_terrain,cpu_sort,cpu_shadow,cpu_body,cpu_projfx,cpu_fence;
extern uint32_t sort_cull,sort_p0,sort_p1,cull_e,cull_d;
extern uint32_t make_ticks,submit_ticks;
extern uint32_t vid_fast;
extern uint32_t sort_kc;
extern uint32_t prof_cmd;
extern uint32_t hud_glyphs;
extern uint32_t hud_skiptext;
extern uint32_t stage_eng[8];
extern uint32_t eng_cycles;
extern volatile uint32_t grab_req;
/* --- hw.c --- */
uint32_t tick(void);
void barrier(void);
void sync_cache(void);
void uart_service(void);
void uart_drain(void);
int telemetry_begin(void);
void telemetry_end(void);
void putc_(char c);
void puts_(const char *s);
void hex(uint32_t v);
void report(const char *s,uint32_t v);
void fail(uint32_t code);
void send_frame(void);
void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
          uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags);
/* Compact fill list: one CPU call writes a batch of FILL descriptors into the
 * DDR command ring. Entries are 8 B: x,y (u16), w,h (u8), pad. `base` is the
 * panel's top-left pixel (fb + y0*stride + x0*4); dst = base + y*stride + x*4. */
typedef struct { uint16_t x, y; uint8_t w, h, pad[2]; } BlitRect;
void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t c);
uint32_t present(uint32_t fb);
void present_wait(void);
extern uint32_t triple_buffer;
extern uint32_t affine_present,affine_uncached,row_pipeline;
extern uint32_t background_pipeline;
extern uint32_t read_pipe2;
extern uint32_t no_midfence;          /* 1: keep the ordered queue full across world phase boundaries */
extern uint32_t write_pipe2;          /* 1: two outstanding non-fill write bursts (WRP2) */
extern uint32_t dual_sample;          /* 1: affine sampler issues two pixels per clock */
extern uint32_t blit_cmds; /* per-frame command count */
extern uint32_t ring_sw_slots; /* diagnostics: software ring back-pressure limit */
extern uint32_t ring_publish;  /* diagnostics: commands per tail publish */
extern uint32_t ring_flushes,ring_stalls; /* diagnostics: cache publishes, blocked slot waits */
extern uint32_t ring_flush_ticks;         /* diagnostics: CLINT ticks inside those publishes */
extern uint32_t logic_rebase;
void kit_benchmark(void);
void blit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add);
/* Same operation with the mapped fields passed as scalars (no Affine struct). */
void blit_affine_scalars(uint32_t src,uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,
                         int32_t u,int32_t v,int32_t du,int32_t dv,int32_t ru,int32_t rv,
                         uint32_t twth,uint32_t tint,uint32_t add);
void blit_textures_changed(void);
void blit_fence(void);
void blit_sample(void);
void blit_queue_init(void);
void blit_batch_begin(void);
void blit_batch_end(void);
void ring_toggle(void);          /* runtime A/B: DDR command ring vs per-cmd APB */

/* --- render.c --- */
extern uint32_t gpu_text,lightning_slices,gem_cache;
void text_gpu_init(void);
void draw_text(uint32_t fb,uint32_t x,uint32_t y,const char *s,uint32_t color);
void draw_num(uint32_t fb,uint32_t x,uint32_t y,uint32_t v,uint32_t color);
void draw_world(uint32_t fb,int software);
void draw_hud(uint32_t fb,uint32_t hw_fps,uint32_t sw_fps,uint32_t mode,uint32_t elems);
uint32_t audit_full(uint32_t fb,uint32_t *orphan,uint32_t *wrong,uint32_t *ox,uint32_t *oy,
                    uint32_t *worst_col,uint32_t *worst_n);

void kit_upload(void);
void reset_game(void);
void step_game(void);
void auto_dodge(void);
void handle_input(void);
uint32_t live_count(void);
uint32_t count_enemies(void);
uint32_t count_bullets(void);
uint32_t count_drops(void);

/* --- render.c: game-center UI hooks (raw ASCII, no localize) --- */
void draw_text_raw(uint32_t fb,uint32_t x,uint32_t y,const char *s,uint32_t color);
void ui_geom_begin(uint32_t fb);
void ui_text_begin(void);
void ui_end(void);
void ui_set_software(unsigned on);
void ui_rect(uint32_t fb,int x,int y,int w,int h,uint32_t color);
void ui_label(uint32_t fb,int x,int y,const char *s,uint32_t color);
void ui_num(uint32_t fb,int x,int y,uint32_t v,uint32_t color);
void ui_visual(uint32_t fb,unsigned id,int32_t x,int32_t y,unsigned scale,uint32_t tint);
void draw_text_scaled(uint32_t fb,int x,int y,unsigned scale,const char *s,uint32_t color);
void draw_text_big(uint32_t fb,int x,int y,unsigned scale,const char *s,uint32_t color);
void ui_image(uint32_t fb,uint32_t src,int x,int y,int w,int h,uint32_t ss);

/* --- main.c: the Kit game driven by the game center launcher --- */
void gc_run_kit(uint32_t *fb);
void reset_game_input(void);
/* --- game_center/firmware/gc_common.c: cooperative JTAG capture hold ---
   The Kit reads keys through kit_input(), so its handler raises the request and
   gc_run_kit() performs the hold; the hub and the other games call
   gc_hold_for_capture() directly from gc_poll(). */
extern uint32_t gc_hold_request;
void gc_hold_for_capture(uint32_t fb);
/* --- game_center/firmware: ported games + launcher --- */
int  gc_run_hub(uint32_t *fb);
/* System benchmark: launcher START x3 or keyboard '6'. */
void gc_run_bench(uint32_t *fb);
void gc_run_solid_barrage(uint32_t *fb);
void gc_run_presentation(uint32_t *fb);
/* Optional edge sampler during a slow CPU frame; never changes render state. */
extern void (*render_input_service)(void);
void gc_run_shmup(uint32_t *fb);
void gc_run_qb(uint32_t *fb);
void gc_run_ecs(uint32_t *fb);
void gc_run_rrootage(uint32_t *fb);
void gc_uart_report(const char *tag,const char *game);
extern uint32_t kit_return_hub;
#endif
