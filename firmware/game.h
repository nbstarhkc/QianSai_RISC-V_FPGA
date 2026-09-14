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
#define U(o) REG(SYSTEM_UART_0_IO_CTRL+(o))
#define M(o) REG(MAILBOX_BASE+(o))                     /* debug mailbox */

#define FB0 0x00100000u
#define FB1 0x00200000u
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
void present(uint32_t fb);
extern uint32_t affine_present,affine_uncached;
void blit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add);
void blit_fence(void);
void blit_queue_init(void);
void blit_batch_begin(void);
void blit_batch_end(void);

/* --- render.c --- */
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
#endif
