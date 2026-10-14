/* Shared services for the boot game center (launcher + ported games).
   Everything here runs on the main-branch RTL through firmware/hw.c, so the
   games reuse the proven boot path, DDR command ring, cache flush and present
   protocol that the Kit game uses. */
#ifndef GC_COMMON_H
#define GC_COMMON_H
#include <stdint.h>

#define GC_NGAMES 5
enum { GC_KIT=0, GC_SHMUP=1, GC_QB=2, GC_ECS=3, GC_RROOTAGE=4 };

/* New globals must never land in the 64 KiB OCR hot region (a plain .bss goes
   to `hot`, where under 1 KiB is free), and they must not crowd the 5 MiB window
   the affine engine reads. They are CPU-only, so they live in the high DDR
   scratch region defined by link.ld (.gcram at 0x02000000). */
#define GC_DDR __attribute__((section(".gcram")))
#define GC_TEXT_DDR __attribute__((section(".text.ddr")))

/* '*' + one byte updates persistent held bits; zero releases them. Low four
   bits remain compatible with the original controller. A/B use bits 4/5.
   Ordinary ASCII keys are one-poll pulses; menus consume rise, games use pad. */
#define GC_LEFT  1u
#define GC_RIGHT 2u
#define GC_UP    4u
#define GC_DOWN  8u
#define GC_A     16u  /* confirm / fire */
#define GC_B     32u  /* secondary / skill */
/* 演示模式切换（rRootage 用）：手柄 Y。硬件掩码本来就有 BTN_Y(bit15)，
   以前没往游戏层传；走和其它键同一条 held/rise 通路，边沿自动生成。 */
#define GC_Y     64u

/* Analogue stick dead zone in raw 16-bit units (~18%): the hardware's own
   hysteresis covers the digital bits, this one keeps a resting stick from
   creeping in the games that consume the vector. */
#define GC_STICK_DEADZONE 6000

/* Raw event for one polled frame. */
typedef struct {
  uint8_t pad;        /* held bits */
  uint8_t rise;       /* newly pressed bits since the previous poll */
  char    ch;         /* first printable key of this frame, 0 if none */
  uint8_t back;       /* Q / ESC: leave the current game */
  uint8_t grab;       /* P: host asked for a frame dump */
  uint8_t hold;       /* %: host wants a JTAG grab; drain the engine and idle */
  uint8_t quit;       /* board-level quit request (unused, reserved) */
  /* Analogue left stick in Q8 screen space: x right positive, y down positive,
     magnitude <= 256. Zero when the stick is centred, the gamepad is absent or
     the player is using the keyboard. Games that want 360-degree movement use
     these; the direction bits above stay for menus and digital titles. */
  int16_t ax, ay;
} GcInput;

/* FPGA USB gamepad snapshot in the same bit language as GcInput. One call per
   rendered frame; it owns the edge state, so do not call it twice per frame. */
typedef struct {
  uint8_t pad;        /* held: GC_LEFT/RIGHT/UP/DOWN/A/B */
  uint8_t rise;       /* newly pressed this frame */
  uint8_t back;       /* Start/Back rising edge: the Q/ESC action */
  int16_t ax, ay;     /* analogue stick, Q8 screen space, see GcInput */
} GcPad;

/* One launcher entry. `name` is the short label used in the list, `title` the
   full name shown in the preview panel. */
typedef struct {
  const char *name;    /* <= 13 ASCII characters */
  const char *title;   /* full name */
  const char *tag;     /* short genre tag */
  const char *l1;      /* description line 1, <= 38 characters */
  const char *l2;      /* description line 2, <= 38 characters */
  const char *keys;    /* control summary, <= 38 characters */
  uint32_t    accent;  /* card colour */
  uint8_t     preview; /* index into the captured-screenshot tables (gc_previews.c) */
} GcGame;

extern const GcGame gc_games[GC_NGAMES];

void     gc_reset_input(void);
GcInput  gc_poll(void);
/* FPGA USB gamepad (autonomous USB host on the 0xF8100400 page). */
GcPad    gc_gamepad(void);
void     gc_gamepad_reset(void);
int16_t  gc_gamepad_axis_x(void);   /* last polled analogue vector, Q8 screen space */
int16_t  gc_gamepad_axis_y(void);
uint32_t gc_gamepad_reports(void);
uint32_t gc_gamepad_errors(void);
uint32_t gc_scan(void);
void     gc_frame_wait(void);
uint32_t gc_isqrt(uint32_t n);
void     gc_vector(int32_t dx,int32_t dy,int32_t speed,int16_t *vx,int16_t *vy);
void     gc_uart_report(const char *tag,const char *game);
void     gc_capture(uint32_t fb);
void     gc_hold_for_capture(uint32_t fb);
void     gc_loading_screen(uint32_t fb,const GcGame *g,uint32_t *back);

/* Minimal DEFLATE decoder for the embedded game art. Every asset table is
   compressed with zlib's FIXED Huffman strategy (raw deflate, wbits=-15) by
   game_center/scripts Python generators, so only stored and fixed blocks can
   appear; a dynamic block stops the decode instead of writing garbage. Output is either
   raw bytes (pal==0) or 32-bit ARGB expanded through a 256-entry palette.
   Returns the number of bytes produced, or -1 on a malformed stream. */
int      gc_inflate(const uint8_t *src,uint32_t nsrc,void *dst,uint32_t total,const uint32_t *pal);

/* Set by the Kit's key handler (its input path predates GcInput) and polled by
   gc_run_kit(); the ported games call gc_hold_for_capture() from gc_poll(). */
extern uint32_t gc_hold_request;

/* hw.c services re-declared for the ported games (game.h already has them for
   the firmware build; this keeps the game_center sources self-documenting). */
uint32_t gc_front_fb(void);

#endif
