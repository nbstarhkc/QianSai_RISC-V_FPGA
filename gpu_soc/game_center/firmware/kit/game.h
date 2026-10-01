/* Shared definitions for the BLOB SURVIVORS firmware.
   Split: hw.c (engine driver / UART / frame dump), render.c (font, drawing),
   game.c (simulation, weapons, draft, input), main.c (boot + main loop). */
#ifndef GAME_H
#define GAME_H
#include <stdint.h>
#include "soc.h"
#include "memory.h"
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

#define FB0 0x00100000u
#define FB1 0x00200000u
#define FB2 0x00400000u
/* 640x360 ARGB8888. The scanout doubles this to a true 1280x720@60 TMDS signal
   (742.5 Mbps - the rate the official HDMI reference design runs at), so 32x32
   sprites appear as 64x64. The frame is 921600 B (0xE1000), so the framebuffers
   sit 1 MiB apart. */
#define STRIDE 2560u
#define W 640
#define H 360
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
/* unified SoC ring accessors (see hw.c): the GPU front end shares this ring */
uint32_t blit2_tail(void);
void blit2_advance(uint32_t n);
uint32_t blit2_ring_base(void);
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
/* Frame-level protocol. blit_batch_end() remains the blocking compatibility
   primitive; frame_submit returns a completion ticket for cross-frame overlap. */
uint32_t blit_frame_submit(void);
extern void (*blit_pre_submit_hook)(void);   /* called just before the frame publish */
uint32_t blit_frame_ticket(void);
void blit_frame_wait(uint32_t ticket);
uint32_t present_after(uint32_t fb,uint32_t ticket);
uint32_t frame_pipeline_submit(uint32_t rendered_fb);
void frame_pipeline_begin(void);
void frame_pipeline_finish(void);
void frame_pipeline_reset(void);
void frame_pipeline_stats_reset(void);
extern uint32_t frame_defer_flip;   /* 1: confirm the flip at frame start, not submit */
extern uint32_t frame_pipe_bad_target;  /* must stay 0: returned a scanning buffer */
extern uint32_t frame_pipe_unconfirmed; /* must stay 0: submit without begin() confirm */
void ring_toggle(void);          /* runtime A/B: DDR command ring vs per-cmd APB */
extern uint32_t frame_sched_publish_ticks,frame_sched_wait_ticks;
extern uint32_t frame_sched_frames,frame_sched_stalls;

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
void gc_run_shmup(uint32_t *fb);
void gc_run_qb(uint32_t *fb);
void gc_run_ecs(uint32_t *fb);
void gc_run_rrootage(uint32_t *fb);
void gc_uart_report(const char *tag,const char *game);
extern uint32_t kit_return_hub;
#endif
