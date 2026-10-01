/* rRootage platform contract for the shared main engine. Game coordinates
 * stay 640x480; the adapter maps them uniformly to 480x360 at screen x=80. */
#ifndef RR_BOARD_H
#define RR_BOARD_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#define BLIT2_SIM_H
#define DDR_BASE 0x00100000u
#define FB0_BASE 0x00100000u
#define FB1_BASE 0x00200000u
#define FB_W 640
#define FB_H 480
#define FB_STRIDE 2560u
#define FB_BYTES (FB_STRIDE*FB_H)
#define DMA_LO 0x00100000u
#define DMA_HI 0x00800000u
#define RR_ATLAS_BASE 0x00300000u
#define RR_ALLOC_BASE 0x00340000u
#define RR_CELL_END 0x003A0000u
typedef struct { uint32_t desc_base,desc_count,desc_done,desc_idx; uint64_t est_cycles; uint32_t last_error; } Blit2;
extern Blit2 blit2;
enum {BL2_SOLID=1,BL2_COPY=2,BL2_KEY=3,BL2_ALPHA=4,BL2_ADD=5,BL2_MOD=6,BL2_AFFINE=7,BL2_BG3=8};
enum {AF_BLEND=3,AF_ADD=4,AF_MOD=5,AF_MAX=6};
uint8_t* blit2_ddr(void);
void blit2_init(void);
/* unified SoC: the GPU front end appends descriptors to the same DDR ring, so
   software needs the ring base and must advance the producer tail for it. */
uint32_t blit2_tail(void);
void blit2_advance(uint32_t n);
uint32_t blit2_ring_base(void);
extern void (*blit_pre_submit_hook)(void);   /* runs just before the frame publish */
uint32_t blit2_alloc(uint32_t bytes);
void* rr_arena_alloc(uint32_t bytes,uint32_t align);
uint32_t blit2_fb(int which);
void blit2_desc_write(int idx,const uint32_t d[20]);
/* Adapter fast path: raw (640x480) affine record -> mapped ring descriptor,
   all in registers (no 20-word descriptor array, no Affine round trip).
   Returns 1 when the primitive was accepted, 0 when it was dropped. */
int rr_submit_affine(uint32_t src,uint32_t dst,uint32_t w,uint32_t h,uint32_t ss,
                     int32_t ia,int32_t ib,int32_t ic,int32_t id,
                     int32_t u0,int32_t v0,uint32_t tw,uint32_t th,
                     uint32_t tint,uint32_t add);
int blit2_queue_run(void);
uint32_t blit2_ring_bg_params(void);
extern uint32_t blit2_ext_features;
/* Runtime diagnostics for the game-center build: 'n' on the UART flips
   rr_diag_nopush, which computes the whole frame but drops every descriptor at
   the adapter boundary. The difference against a normal frame isolates
   descriptor submission + engine back-pressure from the geometry math. */
extern int rr_diag_nopush;
extern uint32_t g_nopush_cmds;
extern int rr_diag_prof;
extern uint32_t g_t_submit;
extern int rr_diag_nosplit;
/* Diagnostic ('i' key): run each bullet's geometry TWICE with identical
   arguments. The second pass re-reads the same Foe fields and tables, so they
   are cache-warm; the delta between the passes is the pure compute part of
   d2_shape and the remainder of the first pass is memory stall. Only meaningful
   with rr_diag_nopush on, which suppresses the duplicate descriptor. */
extern int rr_diag_draw2;
/* 0 = real submission, 1 = geometry/matrix adaptation only, 2 = + descriptor
   stores into a scratch ring (no engine, no APB doorbell, no cache publish). */
extern int rr_diag_stage;
/* Paired A/B: -1 off, else index into the mode-pair table. When enabled the
   firmware switches the diagnostic mode every rendered frame and accumulates
   the section times per parity, so both halves sample the same fight. */
extern int rr_diag_ab;
extern int rr_diag_mode;
void rr_diag_key(char c);
uint32_t blit2_hal_tick(void);
int rr_assets_load(void);
int rr_barrage_count(void);
int rr_game_main(void);
void d2_init_mem(const void* cells,int n,uint32_t addr);
int rr_printf(const char*,...);
int rr_snprintf(char*,size_t,const char*,...);
int rr_fprintf(FILE*,const char*,...);
_Noreturn void rr_exit(int);
#define RR_TRACE(...) rr_printf(__VA_ARGS__)
#define getenv(key) ((char*)0)
#undef stderr
#define stderr ((FILE*)0)
#define fprintf rr_fprintf
#define printf rr_printf
#define snprintf rr_snprintf
#define exit rr_exit
typedef struct { unsigned pad,rise; int back,rebase; char ch; } RrInput;
RrInput rr_poll(void);
void rr_frame_begin(void);
void rr_frame_end(void);
void rr_telemetry(unsigned frame,unsigned logic,int status,int stage,int mode,
                  int x,int y,int shield,int laser,int bullets);
#endif



