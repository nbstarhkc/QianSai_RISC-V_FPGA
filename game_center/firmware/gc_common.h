/* Shared services for the boot game center (launcher + ported games).
   Everything here runs on the main-branch RTL through firmware/hw.c, so the
   games reuse the proven boot path, DDR command ring, cache flush and present
   protocol that the Kit game uses. */
#ifndef GC_COMMON_H
#define GC_COMMON_H
#include <stdint.h>

#ifdef DEMO_ONLY
#define GC_NGAMES 1
enum { GC_KIT=0 };
#else
#define GC_NGAMES 5
enum { GC_KIT=0, GC_SHMUP=1, GC_QB=2, GC_ECS=3, GC_RROOTAGE=4 };
#endif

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
/* 渲染后端切换（SURVIVOR 的软件/硬件对比）：手柄 X。以前 X 和 B 合并成
   GC_B，现在拆开单独走 rise，游戏内按一下就切 sw_mode。 */
#define GC_X     128u

/* Analogue stick dead zone in raw 16-bit units (~18%): the hardware's own
   hysteresis covers the digital bits, this one keeps a resting stick from
   creeping in the games that consume the vector. */
#define GC_STICK_DEADZONE 6000
/* The same threshold in the units the wire now sends for the left stick - its
   top byte (Q8) - so 6000/256 is about 24. */
#define GC_STICK_DEADZONE8 24

/* Raw event for one polled frame. */
typedef struct {
  uint8_t pad;        /* held bits */
  uint8_t rise;       /* newly pressed bits since the previous poll */
  char    ch;         /* first printable key of this frame, 0 if none */
  uint8_t back;       /* Q / ESC: leave the current game */
  uint8_t grab;       /* P: host asked for a frame dump */
  uint8_t hold;       /* %: host wants a JTAG grab; drain the engine and idle */
  uint8_t quit;       /* board-level quit request (unused, reserved) */
  /* Analogue triggers, 0..255, straight from the wire. rRootage fires on RT,
     because a trigger is where a shmup player's finger already is. */
  uint8_t rt, lt;
  /* Analogue left stick in Q8 screen space: x right positive, y down positive,
     magnitude <= 256. Zero when the stick is centred, the gamepad is absent or
     the player is using the keyboard. Games that want 360-degree movement use
     these; the direction bits above stay for menus and digital titles. */
  int16_t ax, ay;
  /* Conditioned pad motion in the same Q8 units (gc_motion_*): the pad's own
     six-axis fused onto its right stick, then shaped by the hub's motion page.
     A second, independent input source - it is not derived from the stick, and
     it reads zero whenever the pad's motion map is switched off. */
  int16_t mx, my;
} GcInput;

/* FPGA USB gamepad snapshot in the same bit language as GcInput. One call per
   rendered frame; it owns the edge state, so do not call it twice per frame. */
typedef struct {
  uint8_t pad;        /* held: GC_LEFT/RIGHT/UP/DOWN/A/B */
  uint8_t rise;       /* newly pressed this frame */
  uint8_t back;       /* Start/Back rising edge: the Q/ESC action */
  int16_t ax, ay;     /* analogue stick, Q8 screen space, see GcInput */
  uint8_t rt, lt;     /* analogue triggers, 0..255 */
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
/* Raw right stick, signed 16-bit, no dead zone. With a Flydigi pad this is the
   motion channel: the pad fuses its own six-axis and maps it onto the right
   stick, which is the only place motion can reach an Xbox-protocol receiver. */
int16_t  gc_gamepad_rx(void);
int16_t  gc_gamepad_ry(void);
uint32_t gc_gamepad_reports(void);
uint32_t gc_gamepad_errors(void);

/* Motion conditioning, shaped once per frame in gc_gamepad() so every consumer
   sees the same vector. All integer; the board has no spare cycle for floats in
   a per-frame path. Every setting is per axis, because the pad's own mapping
   couples them: tilting left/right also reports a forward/back component, so a
   shared dead zone or gain cannot separate an intended sideways tilt from the
   leakage. Defaults are deliberately transparent (no dead zone, unity gain,
   linear, no invert): the pad's map already rests at exactly zero, so the
   conditioned output equals the raw stream until a player dials something in.
   gc_motion_shape() is pure and lives here so a test can run the exact
   arithmetic the board runs, not a copy of it. */
#define GC_MOTION_DZ_MAX    8000u
#define GC_MOTION_DZ_STEP   100u
#define GC_MOTION_GAIN_MIN  64u     /* 0.25x, Q8 */
#define GC_MOTION_GAIN_MAX  1024u   /* 4.00x */
#define GC_MOTION_GAIN_STEP 16u     /* 1/16x per press */
#define GC_MOTION_EXPO_MAX  6u
#define GC_MOTION_DZ_DEFAULT    0u
#define GC_MOTION_GAIN_DEFAULT  256u
#define GC_MOTION_EXPO_DEFAULT  0u
#define GC_MOTION_AXES 2

/* raw (int16 counts) -> invert -> dead zone -> gain -> expo mix -> clamp -> Q8,
   the same units GcInput's ax/ay use. */
static inline int32_t gc_motion_shape(int32_t raw,int32_t dz,int32_t gain,int32_t expo,int32_t invert){
  if(invert) raw=-raw;
  int32_t v=raw<0?-raw:raw;
  if(v<=dz) return 0;
  /* Re-scale instead of cutting: the output leaves zero at the zone's edge
     rather than jumping by the zone's width the moment it is crossed. */
  v=(v-dz)*32767/(32767-dz);
  if(v>32767)v=32767;
  v=v*gain>>8;
  if(v>32767)v=32767;
  if(expo){
    int32_t v3=((v*v)>>15)*v>>15;
    v+=((v3-v)*expo)/8;
  }
  v>>=7;
  if(v>256)v=256;
  return raw<0?-v:v;
}

/* Rumble. The receiver takes the classic 360 output report: eight bytes whose
   fourth and fifth carry the two motors. This is the only host-to-device path
   the SoC has, and the endpoint/pid/payload sit in one place so a wrong guess
   costs an application reflash rather than a bitstream rebuild. A pulse is
   frame-timed (gc_rumble_poll runs inside gc_poll) and stops explicitly, because
   the pad latches whatever the last report said. */
/* Level for the launcher's test key. Nothing on this board asks for more:
   the player wanted a low, continuous feel. */
#define  GC_RUMBLE_TEST 50u
void     gc_rumble(uint8_t left,uint8_t right);
void     gc_rumble_stop(void);    /* immediate silence, repeated until it lands */
void     gc_rumble_poll(void);
uint8_t  gc_rumble_ok(void);      /* completed host->device packets */
uint8_t  gc_rumble_fail(void);    /* NAKs and errors */

int16_t  gc_motion_x(void);
int16_t  gc_motion_y(void);
void     gc_motion_defaults(void);

/* The settings page edits one cell at a time, so it goes through this instead of
   naming the fields: a row per quantity, an axis per column. */
enum { GC_MOT_ROW_DZ=0, GC_MOT_ROW_GAIN=1, GC_MOT_ROW_EXPO=2, GC_MOT_ROW_INV=3,
       GC_MOT_ROWS=4 };
#define GC_MOT_AXIS_X 0
#define GC_MOT_AXIS_Y 1
unsigned    gc_motion_value(int row,int axis);
void        gc_motion_adjust(int row,int axis,int dir);
unsigned    gc_motion_row_max(int row);      /* scale for the bar; 0 for a flag */
const char *gc_motion_row_name(int row);

/* Persistence: the tail bytes the kit save record carries, so no new sector and
   no new record format is needed. Layout is two 6-byte axis blocks followed by a
   layout byte and a marker, so a record written before this page existed (all
   zeros) is rejected rather than read as "no dead zone at minimum gain". */
#define GC_MOTION_TAIL 14
void     gc_motion_encode(uint8_t out[GC_MOTION_TAIL]);
int      gc_motion_decode(const uint8_t in[GC_MOTION_TAIL]);  /* 0 when unset */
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
