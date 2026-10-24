/* Game-center shared services: unified input, pacing, math and frame dump.
   All of it talks to the main-branch RTL through firmware/hw.c (via game.h),
   so ordering, cache flushing and DDR bounds are handled by the proven driver
   instead of a second, divergent HAL. */
#include "game.h"
#include "gc_common.h"
#include "usb_gamepad.h"

static uint8_t gc_prev_pad GC_DDR;
static uint8_t gc_escape GC_DDR;
static uint8_t gc_held_pad GC_DDR;
static uint32_t gc_uart_count GC_DDR;
/* FPGA USB gamepad: the autonomous host keeps its own 16-bit A-press counter,
   so a short press that starts and ends between polls still fires once. */
static uint16_t gc_pad_acnt GC_DDR;
static uint8_t  gc_pad_xcnt GC_DDR;
static uint8_t  gc_pad_seen GC_DDR;
static uint16_t gc_pad_prev_btn GC_DDR;
static uint8_t  gc_pad_prev_pad GC_DDR;
static uint32_t gc_pad_reports GC_DDR;
static uint32_t gc_pad_errors GC_DDR;
static int16_t  gc_pad_ax GC_DDR, gc_pad_ay GC_DDR;
/* Right stick, kept raw: it is the motion channel on a Flydigi pad (the pad
   fuses its six-axis and drives this axis), so a dead zone here would hide a
   configured-but-quiet motion map from the host. */
static int16_t  gc_pad_rx GC_DDR, gc_pad_ry GC_DDR;
static uint8_t  gc_pad_rt GC_DDR, gc_pad_lt GC_DDR;
/* Conditioned motion vector and the settings behind it, one set per axis. They
   live in the high DDR scratch region like every other game-center global, and
   are what the hub's motion page edits. */
static int16_t  gc_mot_x GC_DDR, gc_mot_y GC_DDR;
static uint16_t gc_mot_dz[GC_MOTION_AXES] GC_DDR, gc_mot_gain[GC_MOTION_AXES] GC_DDR;
static uint8_t  gc_mot_expo[GC_MOTION_AXES] GC_DDR, gc_mot_inv[GC_MOTION_AXES] GC_DDR;

/* --- rumble ---------------------------------------------------------------- */
#define GC_RUMBLE_FRAMES 7u       /* re-armed by every hit, so a burst buzzes */
/* The stop is repeated rather than sent once: a single output packet that comes
   back NAK and is retired leaves the motors latched at the last level, which is
   exactly how a short test buzz turned into "it will not stop". */
#define GC_RUMBLE_RELEASE 24u
/* A hit saturates here and the launcher's test key uses GC_RUMBLE_TEST: the
   player asked for a low, continuous feel, and nothing may ask for more. */
#define GC_RUMBLE_MAX     120u
static uint8_t  gc_rum_l GC_DDR, gc_rum_r GC_DDR;
static uint16_t gc_rum_frames GC_DDR, gc_rum_release GC_DDR;

/* {type, length, request, left, right, 0, 0, 0} - the same shape the receiver's
   own input reports use, so the length field sits where the wire expects it. */
/* Which endpoint and PID this receiver accepts is not documented. The wired 360
   pad uses an OUT token on endpoint 2 with DATA0; a different guess is an
   application reflash, not a bitstream rebuild. */
#define GC_RUMBLE_PID   0xe1u
/* The receiver's configuration descriptor (read on the PC through the hub, the
   same way USBView does) shows one FF/5D/01 interface with an IN endpoint at
   0x81 and an OUT endpoint at 0x05 - not the wired pad's endpoint 2, which is
   why the first sweep found nothing. */
#define GC_RUMBLE_EP    5u
#define GC_RUMBLE_DATA1 0u
static void gc_rumble_send(uint8_t left,uint8_t right) {
  /* Command first, then the level: the level write is what arms the transfer. */
  usb_gamepad_write(USB_GAMEPAD_RUMBLE_CMD,
      USB_GAMEPAD_RUMBLE_CMD_PACK(GC_RUMBLE_PID,GC_RUMBLE_EP,GC_RUMBLE_DATA1));
  usb_gamepad_write(USB_GAMEPAD_RUMBLE,USB_GAMEPAD_RUMBLE_LEVEL(right,left));
}
/* Present means the controller ID still answers; VALID means the last poll
   actually completed. An unplugged/re-enumerating receiver keeps the ID but
   clears VALID, and queueing a level then leaves it pending for the next link
   (the pad buzzes once on reconnect). */
static int gc_rumble_link_ok(void) {
  return usb_gamepad_present() && (usb_gamepad_state()&USB_GAMEPAD_VALID);
}
void gc_rumble(uint8_t left,uint8_t right) {
  if(!gc_rumble_link_ok()) return;
  if(left>GC_RUMBLE_MAX) left=GC_RUMBLE_MAX;
  if(right>GC_RUMBLE_MAX) right=GC_RUMBLE_MAX;
  gc_rum_l=left; gc_rum_r=right; gc_rum_frames=GC_RUMBLE_FRAMES;
  gc_rumble_send(left,right);
}
/* Immediate silence: for the panic key, and for anything that must not leave the
   pad buzzing. */
void gc_rumble_stop(void) {
  if(!gc_rumble_link_ok()) return;
  gc_rum_frames=0; gc_rum_l=0; gc_rum_r=0; gc_rum_release=GC_RUMBLE_RELEASE;
}
void gc_rumble_poll(void) {
  if(!gc_rumble_link_ok()) { gc_rum_frames=0; gc_rum_release=0; return; }
  if(gc_rum_frames) {
    gc_rum_frames--;
    gc_rumble_send(gc_rum_l,gc_rum_r);
    if(!gc_rum_frames) gc_rum_release=GC_RUMBLE_RELEASE;
  } else if(gc_rum_release) {
    gc_rum_release--;
    gc_rumble_send(0,0);          /* keep saying it until one gets through */
  }
}
uint8_t gc_rumble_ok(void)   { return USB_GAMEPAD_OUT_OK(usb_gamepad_read(USB_GAMEPAD_RIGHT_AXIS)); }
uint8_t gc_rumble_fail(void) { return USB_GAMEPAD_OUT_FAIL(usb_gamepad_read(USB_GAMEPAD_RIGHT_AXIS)); }

void gc_motion_defaults(void) {
  for(int a=0;a<GC_MOTION_AXES;a++) {
    gc_mot_dz[a]=GC_MOTION_DZ_DEFAULT; gc_mot_gain[a]=GC_MOTION_GAIN_DEFAULT;
    gc_mot_expo[a]=GC_MOTION_EXPO_DEFAULT; gc_mot_inv[a]=0;
  }
}
unsigned gc_motion_value(int row,int axis) {
  if(axis<0||axis>=GC_MOTION_AXES) return 0;
  switch(row) {
    case GC_MOT_ROW_DZ:   return gc_mot_dz[axis];
    case GC_MOT_ROW_GAIN: return gc_mot_gain[axis];
    case GC_MOT_ROW_EXPO: return gc_mot_expo[axis];
    case GC_MOT_ROW_INV:  return gc_mot_inv[axis];
    default: return 0;
  }
}
void gc_motion_adjust(int row,int axis,int dir) {
  if(axis<0||axis>=GC_MOTION_AXES) return;
  /* Values wrap at both ends. A dead zone that has been dialled to 8000 would
     otherwise take eighty presses to clear, and the wrap needs no extra key -
     which is what frees A to switch columns instead. */
  int lo,hi,step;
  switch(row) {
    case GC_MOT_ROW_DZ:   lo=0; hi=(int)GC_MOTION_DZ_MAX;   step=(int)GC_MOTION_DZ_STEP;   break;
    case GC_MOT_ROW_GAIN: lo=(int)GC_MOTION_GAIN_MIN; hi=(int)GC_MOTION_GAIN_MAX; step=(int)GC_MOTION_GAIN_STEP; break;
    case GC_MOT_ROW_EXPO: lo=0; hi=(int)GC_MOTION_EXPO_MAX; step=1; break;
    default: gc_mot_inv[axis]^=1u; return;
  }
  int v=(int)((row==GC_MOT_ROW_DZ)?gc_mot_dz[axis]:(row==GC_MOT_ROW_GAIN)?gc_mot_gain[axis]:gc_mot_expo[axis]);
  v+=dir*step;
  int span=hi-lo+step;                 /* wrap by one step past the far end */
  while(v<lo)v+=span;
  while(v>hi)v-=span;
  if(row==GC_MOT_ROW_DZ) gc_mot_dz[axis]=(uint16_t)v;
  else if(row==GC_MOT_ROW_GAIN) gc_mot_gain[axis]=(uint16_t)v;
  else gc_mot_expo[axis]=(uint8_t)v;
}
unsigned gc_motion_row_max(int row) {
  switch(row) {
    case GC_MOT_ROW_DZ:   return GC_MOTION_DZ_MAX;
    case GC_MOT_ROW_GAIN: return GC_MOTION_GAIN_MAX;
    case GC_MOT_ROW_EXPO: return GC_MOTION_EXPO_MAX;
    default: return 0;                 /* INVERT is a flag, not a scale */
  }
}
const char *gc_motion_row_name(int row) {
  static const char *const names[GC_MOT_ROWS]={"DEAD ZONE","SENSITIVITY","EXPO CURVE","INVERT"};
  return (row>=0&&row<GC_MOT_ROWS)?names[row]:"";
}
int16_t gc_motion_x(void) { return gc_mot_x; }
int16_t gc_motion_y(void) { return gc_mot_y; }

/* The kit save record's unused tail: two 6-byte axis blocks, then a layout byte
   and a marker, so a record written before this page existed (all zeros) is
   rejected rather than read as a deliberate setting. */
#define GC_MOTION_TAIL_MARK   0x4du  /* 'M' */
#define GC_MOTION_TAIL_LAYOUT 2u     /* per-axis blocks; 1 was the single-axis one */
void gc_motion_encode(uint8_t out[GC_MOTION_TAIL]) {
  for(int a=0;a<GC_MOTION_AXES;a++) {
    uint8_t *p=&out[a*6];
    p[0]=(uint8_t)(gc_mot_dz[a]&255u);   p[1]=(uint8_t)(gc_mot_dz[a]>>8);
    p[2]=(uint8_t)(gc_mot_gain[a]&255u); p[3]=(uint8_t)(gc_mot_gain[a]>>8);
    p[4]=gc_mot_expo[a];                 p[5]=(uint8_t)(gc_mot_inv[a]?1u:0u);
  }
  out[12]=GC_MOTION_TAIL_LAYOUT;
  out[13]=GC_MOTION_TAIL_MARK;
}
int gc_motion_decode(const uint8_t in[GC_MOTION_TAIL]) {
  /* An unset tail and an out-of-range one both mean "this build cannot trust
     what is there", and both fall back to the transparent defaults. Returning
     with the fields still zero would be worse than useless: zeros read as "no
     dead zone at minimum gain", which is a setting no player would choose and
     which the boot log could not tell apart from a successful load. */
  int ok=(in[13]==GC_MOTION_TAIL_MARK)&&(in[12]==GC_MOTION_TAIL_LAYOUT);
  uint16_t dz[GC_MOTION_AXES],gain[GC_MOTION_AXES];
  uint8_t expo[GC_MOTION_AXES],inv[GC_MOTION_AXES];
  for(int a=0;a<GC_MOTION_AXES;a++) {
    const uint8_t *p=&in[a*6];
    dz[a]=(uint16_t)(p[0]|((uint16_t)p[1]<<8));
    gain[a]=(uint16_t)(p[2]|((uint16_t)p[3]<<8));
    expo[a]=p[4]; inv[a]=(uint8_t)(p[5]?1u:0u);
    if(gain[a]<GC_MOTION_GAIN_MIN||gain[a]>GC_MOTION_GAIN_MAX) ok=0;
    if(dz[a]>GC_MOTION_DZ_MAX||expo[a]>GC_MOTION_EXPO_MAX) ok=0;
  }
  if(!ok) { gc_motion_defaults(); return 0; }
  for(int a=0;a<GC_MOTION_AXES;a++) {
    gc_mot_dz[a]=dz[a]; gc_mot_gain[a]=gain[a];
    gc_mot_expo[a]=expo[a]; gc_mot_inv[a]=inv[a];
  }
  return 1;
}

/* One APB snapshot read per rendered frame. Maps the receiver onto the same
   bit language the keyboard uses:
     A            -> GC_A  (confirm / fire)
     B            -> GC_B  (secondary / pause / mode)
     X            -> GC_X  (SURVIVOR render-backend toggle)
     Start, Back  -> back  (the Q / ESC action, rising edge only)
   A missing or disconnected receiver reports nothing, which also clears held
   direction state in the caller. The A counter is dropped while the link is
   down because re-enumeration resets it in hardware, and a stale latch would
   turn that reset into a phantom confirmation. */
static void gc_pad_clear_axes(void) {
  gc_pad_ax=gc_pad_ay=gc_pad_rx=gc_pad_ry=0;
  gc_pad_rt=gc_pad_lt=0;
  gc_mot_x=gc_mot_y=0;
}
GcPad gc_gamepad(void) {
  GcPad out={0,0,0,0,0,0,0};
  if(!usb_gamepad_present()) { gc_pad_seen=0; gc_pad_prev_pad=0; gc_pad_clear_axes(); return out; }
  uint32_t state=usb_gamepad_state();
  uint16_t buttons=(uint16_t)usb_gamepad_read(USB_GAMEPAD_BUTTONS);
  uint32_t axes=usb_gamepad_read(USB_GAMEPAD_LEFT_AXIS);
  gc_pad_reports=USB_GAMEPAD_STATE_REPORTS(state);
  gc_pad_errors=USB_GAMEPAD_LINK_ERRORS(usb_gamepad_read(USB_GAMEPAD_TRIGGERS));
  if(!(state&USB_GAMEPAD_VALID)) { gc_pad_seen=0; gc_pad_prev_pad=0; gc_pad_clear_axes(); return out; }
  uint8_t had=gc_pad_seen;
  uint16_t count=USB_GAMEPAD_A_COUNT(state);
  uint8_t xcount=USB_GAMEPAD_X_COUNT(state);
  uint16_t rising=had ? (uint16_t)(buttons&~gc_pad_prev_btn) : 0;
  if(had&&count!=gc_pad_acnt) out.rise|=GC_A;   /* counter never skips a tap */
  /* X: same idea. The Kit can be rendering at 3-5 fps in software mode, so a
     tap sampled only through the held bits is routinely lost. */
  if(had&&xcount!=gc_pad_xcnt) out.rise|=GC_X;
  gc_pad_acnt=count; gc_pad_xcnt=xcount; gc_pad_prev_btn=buttons; gc_pad_seen=1;
  if(state&USB_GAMEPAD_LEFT)  out.pad|=GC_LEFT;
  if(state&USB_GAMEPAD_RIGHT) out.pad|=GC_RIGHT;
  if(state&USB_GAMEPAD_UP)    out.pad|=GC_UP;
  if(state&USB_GAMEPAD_DOWN)  out.pad|=GC_DOWN;
  if(state&USB_GAMEPAD_A_HELD) out.pad|=GC_A;
  if(buttons&USB_GAMEPAD_BTN_B) out.pad|=GC_B;
  if(buttons&USB_GAMEPAD_BTN_X) out.pad|=GC_X;   /* SURVIVOR 软/硬渲染切换 */
  if(buttons&USB_GAMEPAD_BTN_Y) out.pad|=GC_Y;   /* rRootage 演示模式切换 */
  /* Analogue left stick. The hardware already applies hysteresis for the
     digital direction bits; the vector needs its own dead zone so a resting
     stick cannot creep. LY is positive upwards, screen y grows downwards. */
  {
    /* The wire carries the top byte of each 16-bit axis: that is Q7 (+-128), not
       Q8. Shipping it unscaled halved every analogue speed downstream (the stick
       still moved and the dead zone still felt right, so only the feel showed
       it). Scale by two here so ax/ay stay in the Q8 units the consumers were
       written against. */
    int32_t lx=USB_GAMEPAD_LX8(axes), ly=USB_GAMEPAD_LY8(axes);
    if(lx>-GC_STICK_DEADZONE8&&lx<GC_STICK_DEADZONE8)lx=0;
    if(ly>-GC_STICK_DEADZONE8&&ly<GC_STICK_DEADZONE8)ly=0;
    out.ax=(int16_t)(lx*2);
    out.ay=(int16_t)(-ly*2);
    gc_pad_ax=out.ax; gc_pad_ay=out.ay;
    /* One more APB word per rendered frame. Raw counts stay available for the
       hub's readout and for diagnostics; the conditioned pair is what games and
       the settings page consume. */
    {
      /* RX shares its word with the transfer counters, so RY rides in the low
         half of the left-axis word instead (see the four-word map in
         rtl/usb_gamepad_host.v). Reading RY from the right-axis word - which is
         where it used to live - silently yields the counters, i.e. zero. */
      uint32_t raxes=usb_gamepad_read(USB_GAMEPAD_RIGHT_AXIS);
      gc_pad_rx=(int16_t)(raxes&0xffffu);
      gc_pad_ry=(int16_t)(axes&0xffffu);
      /* Triggers ride the same snapshot read: RT in the low byte, LT in the
         high one. A second APB word, so it can land one snapshot later than the
         axes - irrelevant for a trigger that is held for many frames. */
      gc_pad_rt=USB_GAMEPAD_RT(usb_gamepad_read(USB_GAMEPAD_TRIGGERS));
      gc_pad_lt=0;                    /* the board does not read the left trigger */
      out.rt=gc_pad_rt; out.lt=gc_pad_lt;
      /* Self-healing default: also covers a power-up where nothing has loaded a
         saved setting yet, and a save tail that failed its range check. */
      if(gc_mot_gain[0]<GC_MOTION_GAIN_MIN||gc_mot_gain[0]>GC_MOTION_GAIN_MAX||
         gc_mot_gain[1]<GC_MOTION_GAIN_MIN||gc_mot_gain[1]>GC_MOTION_GAIN_MAX) gc_motion_defaults();
      gc_mot_x=(int16_t)gc_motion_shape(gc_pad_rx,gc_mot_dz[0],gc_mot_gain[0],gc_mot_expo[0],gc_mot_inv[0]);
      gc_mot_y=(int16_t)gc_motion_shape(gc_pad_ry,gc_mot_dz[1],gc_mot_gain[1],gc_mot_expo[1],gc_mot_inv[1]);
    }
  }
  /* Direction/secondary edges come from the held bits, so menus can navigate
     with either the D-pad or the left stick. A fresh link latches without
     emitting an edge, otherwise reconnecting would look like a press. */
  if(had) out.rise|=(uint8_t)(out.pad&~gc_pad_prev_pad);
  gc_pad_prev_pad=out.pad;
  if(rising&(USB_GAMEPAD_BTN_START|USB_GAMEPAD_BTN_BACK)) out.back=1;
  return out;
}

uint32_t gc_gamepad_reports(void) { return gc_pad_reports; }
uint32_t gc_gamepad_errors(void)  { return gc_pad_errors; }
int16_t gc_gamepad_axis_x(void)   { return gc_pad_ax; }
int16_t gc_gamepad_axis_y(void)   { return gc_pad_ay; }
int16_t gc_gamepad_rx(void)       { return gc_pad_rx; }
int16_t gc_gamepad_ry(void)       { return gc_pad_ry; }

/* Forget the edge latches. Called whenever a screen takes over the input, so a
   button that was already held when the game started cannot fire immediately
   (launching with A held must not confirm the first menu it sees). */
void gc_gamepad_reset(void) { gc_pad_seen=0; gc_pad_prev_pad=0; }

void gc_reset_input(void) {
  gc_prev_pad=0; gc_escape=0; gc_held_pad=0;
  gc_uart_count=0;
  /* Latch the current A counter so a press from before this screen cannot
     fire a confirmation as soon as it appears. */
  gc_gamepad_reset();
  /* Drop anything that arrived before this screen took over the UART. */
  while((U(4)>>24)!=0u) (void)U(0);
}

/* One poll per rendered frame. Keyboard, PC controller packets and the FPGA
   gamepad are merged into the same bits, so every screen reacts identically.
   The on-board user keys are deliberately not read any more: input is the PC
   keyboard / Play.bat controller and the wireless gamepad only. */
GcInput gc_poll(void) {
  GcInput in;
  uint8_t pad=0; char ch=0;
  in.ch=0; in.back=0; in.grab=0; in.hold=0; in.quit=0; in.ax=0; in.ay=0; in.mx=0; in.my=0;
  in.rt=0; in.lt=0;

  while((U(4)>>24)!=0u) {
    char c=(char)(U(0)&255u);
    gc_uart_count++;
    if(gc_escape) {                    /* '*' + directions and A/B held bits */
      gc_held_pad=(uint8_t)c&63u;
      gc_escape=0; continue;
    }
    if(c=='*'){gc_escape=1;continue;}
    if(c>='A'&&c<='Z')c=(char)(c+'a'-'A');
    if(!ch&&c>=32&&c<127)ch=c;
    switch(c) {
      case 'a': pad|=GC_LEFT;  break;
      case 'd': pad|=GC_RIGHT; break;
      case 'w': pad|=GC_UP;    break;
      case 's': pad|=GC_DOWN;  break;
      case ' ': case 'f': case 'j': case '\r': case '\n': pad|=GC_A; break;
      case 'k': case 'x': pad|=GC_B; break;
      case 'q': case 0x1b: in.back=1; break;
      case 'p': in.grab=1; break;
      case '%': in.hold=1; break;
      default: break;
    }
  }
  pad|=gc_held_pad;
  GcPad gp=gc_gamepad();
  pad|=gp.pad;
  in.back|=(uint8_t)gp.back;
  in.ax=gp.ax; in.ay=gp.ay;
  /* Motion rides along with the pad snapshot: same poll, same fall-off rules,
     so a pad that stops reporting drops the vector to zero with everything
     else instead of leaving the ship drifting on a stale tilt. */
  in.mx=gc_mot_x; in.my=gc_mot_y;
  in.rt=gp.rt; in.lt=gp.lt;
  gc_rumble_poll();
  in.pad=pad;
  in.rise=(uint8_t)((pad&~gc_prev_pad)|gp.rise);
  gc_prev_pad=pad;
  in.ch=ch;
  return in;
}

uint32_t gc_scan(void) { return V(0x14); }

/* Wait for the next scanout frame counter change. The games also block inside
   present(), so this only exists for menus that redraw more than once a frame. */
void gc_frame_wait(void) {
  uint32_t start=gc_scan(), t=tick();
  while(gc_scan()==start) { if((uint32_t)(tick()-t)>100000000u) return; }
}

/* Exact integer square root (floor). */
uint32_t gc_isqrt(uint32_t n) {
  if(n<2u)return n;
  uint32_t x=n,y=(x>>1)+1u;
  while(y<x){x=y;y=(x+n/x)>>1;}
  return x;
}

static uint32_t gc_vec_present GC_DDR;
static uint32_t gc_vec_probed GC_DDR;

/* Hardware vector normalisation when the math accelerator answers "VEC1",
   software fallback otherwise. Same KVEC protocol the Kit runtime uses. */
void gc_vector(int32_t dx,int32_t dy,int32_t speed,int16_t *vx,int16_t *vy) {
  if(!gc_vec_probed){gc_vec_present=KVEC(0)==0x56454331u;gc_vec_probed=1;}
  if(!vx||!vy)return;
  int32_t x=dx,y=dy;
  while(x>32767||x<-32767||y>32767||y<-32767){x/=2;y/=2;}
  if(!speed||(!x&&!y)){*vx=0;*vy=0;return;}
  if(gc_vec_present) {
    KVEC(4)=((uint32_t)(uint16_t)y<<16)|(uint16_t)x;
    KVEC(0x0c)=(uint32_t)speed;
    uint32_t v=KVEC(0x14);
    *vx=(int16_t)(v&0xffffu); *vy=(int16_t)(v>>16);
    return;
  }
  uint32_t d=gc_isqrt((uint32_t)(x*x+y*y));
  if(!d){*vx=0;*vy=0;return;}
  *vx=(int16_t)(x*speed/(int32_t)d);
  *vy=(int16_t)(y*speed/(int32_t)d);
}

void gc_uart_report(const char *tag,const char *game) {
  puts_("\r\nGC "); puts_(tag); puts_(" "); puts_(game);
  puts_(" frames="); hex(gc_uart_count);
  puts_(" fb="); hex(V(0x10));
  /* Autonomous USB gamepad: a live report counter proves the receiver is
     enumerated and being polled; errors must stay at zero. pst carries the
     hardware FSM state and live direction/button bits, so a receiver that is
     absent or stuck re-enumerating is visible in the same log. */
  if(usb_gamepad_present()){
    puts_(" pad=");hex(gc_pad_reports);puts_("/");hex(gc_pad_errors);
    puts_(" pst=");hex(usb_gamepad_state());
    puts_(" ax=");hex((uint32_t)(uint16_t)gc_pad_ax);
    puts_(" ay=");hex((uint32_t)(uint16_t)gc_pad_ay);
    /* Raw right stick. A Flydigi pad drives this axis from its own six-axis
       fusion, so with the motion map configured these two move while the pad is
       tilted and the rest of the receiver protocol stays untouched. */
    puts_(" rt=");hex(gc_pad_rt);
    /* Host-to-device transfers: ok counts packets that left the port. */
    puts_(" rmb=");hex(gc_rumble_ok());puts_("/");hex(gc_rumble_fail());
    puts_(" rx=");hex((uint32_t)(uint16_t)gc_pad_rx);
    puts_(" ry=");hex((uint32_t)(uint16_t)gc_pad_ry);
    /* Motion settings and what the conditioning chain produced from the same
       snapshot, so a host can check the arithmetic against the raw pair without
       looking at the screen: dz,gain,expo,invert per axis, then the output. */
    puts_(" mo=");
    for(int a=0;a<GC_MOTION_AXES;a++) {
      if(a)puts_(";");
      hex(gc_mot_dz[a]);puts_(",");hex(gc_mot_gain[a]);puts_(",");
      hex(gc_mot_expo[a]);puts_(",");hex(gc_mot_inv[a]);
    }
    puts_("|");
    hex((uint32_t)(uint16_t)gc_mot_x);puts_(",");hex((uint32_t)(uint16_t)gc_mot_y);
  }
  puts_(" underflow="); hex(V(0x18));
  puts_(" axi="); hex(V(0x1c));
  puts_("\r\n");
}

/* Cooperative JTAG capture hold.

   scripts/capture_frame_jtag.py halts the CPU and reads 921,600 bytes of DDR
   over the debug bridge. Doing that mid-frame is a hazard: the blit engine is
   still issuing AXI traffic, the two masters contend for DDR, and a lost
   response wedges the engine until the ring-slot wait times out (fail(8)).

   So the host asks for a hold first ("GC hold" on UART), during which the frame
   is fully rendered and presented but no DMA is in flight and DDR is quiet. The
   host dumps the front buffer, resumes, and sends any key to release the board.
   The front buffer is not written while the hold lasts, so the dump is the
   presented frame. */
void gc_hold_for_capture(uint32_t fb) {
  (void)fb;
  blit_fence();
  present_wait();
  sync_cache();
  barrier();
  puts_("\r\nGC hold frames="); hex(gc_uart_count);
  puts_(" fb="); hex(V(0x10));
  puts_("\r\n");
  gc_reset_input();
  while((U(4)>>24)==0u) { }
  (void)U(0);
  gc_reset_input();
}

/* ---------------------------------------------------------------- gc_inflate
   Fixed/stored-only DEFLATE. The asset tables are compressed by
   game_center/scripts Python generators with zlib's Z_FIXED strategy, so a dynamic block
   never appears; if one does, the decode fails instead of writing garbage. */
#define GC_WIN 32768u
static uint8_t gc_win[GC_WIN] GC_DDR;

typedef struct { const uint8_t *start,*p,*end; uint32_t buf; unsigned cnt,error; } GcInflate;

static unsigned gz_bit(GcInflate *z) {
  if(!z->cnt) {
    if(z->p==z->end){z->error=1;return 0;}
    z->cnt=8; z->buf=*z->p++;
  }
  unsigned b=z->buf&1u; z->buf>>=1; z->cnt--; return b;
}
static unsigned gz_bits(GcInflate *z,unsigned n) {
  unsigned v=0;
  for(unsigned i=0;i<n;i++) v|=gz_bit(z)<<i;
  return v;
}
/* Stored blocks resume on a byte boundary; whole buffered bytes go back. */
static void gz_align(GcInflate *z) {
  unsigned drop=z->cnt&7u; z->buf>>=drop; z->cnt-=drop;
  unsigned whole=z->cnt>>3u;
  if((uint32_t)(z->p-z->start)<whole) whole=(unsigned)(z->p-z->start);
  z->p-=whole; z->cnt=0; z->buf=0;
}
static void gz_table(const uint8_t *lens,int n,uint16_t *count,uint16_t *symbol) {
  for(int i=0;i<16;i++) count[i]=0;
  for(int i=0;i<n;i++) count[lens[i]]++;
  count[0]=0;
  uint16_t offs[16];
  offs[0]=0;
  for(int l=1;l<16;l++) offs[l]=(uint16_t)(offs[l-1]+count[l-1]);
  for(int i=0;i<n;i++) if(lens[i]) symbol[offs[lens[i]]++]=i;
}
static int gz_symbol(GcInflate *z,const uint16_t *count,const uint16_t *symbol) {
  int code=0,first=0,index=0;
  for(int len=1;len<=15;len++) {
    code|=(int)gz_bit(z);
    int cnt=count[len];
    if(code-first<cnt) return symbol[index+(code-first)];
    index+=cnt; first=(first+cnt)<<1; code<<=1;
  }
  return -1;
}
int gc_inflate(const uint8_t *src,uint32_t nsrc,void *dst,uint32_t total,const uint32_t *pal) {
  static const uint16_t len_base[29]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
    35,43,51,59,67,83,99,115,131,163,195,227,258};
  static const uint8_t len_extra[29]={0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,
    4,4,4,4,5,5,5,5,0};
  static const uint16_t dist_base[30]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,
    193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
  static const uint8_t dist_extra[30]={0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,
    9,9,10,10,11,11,12,12,13,13};
  uint8_t lens[288];
  uint16_t count[16],symbol[288];
  uint8_t *bytes=pal?0:(uint8_t *)dst;
  volatile uint32_t *pixels=pal?(volatile uint32_t *)dst:0;
  GcInflate z;
  uint32_t n=0;
  z.start=z.p=src; z.end=src+nsrc; z.buf=0; z.cnt=0; z.error=0;
  for(int i=0;i<144;i++)lens[i]=8;
  for(int i=144;i<256;i++)lens[i]=9;
  for(int i=256;i<280;i++)lens[i]=7;
  for(int i=280;i<288;i++)lens[i]=8;
  gz_table(lens,288,count,symbol);
  for(;;) {
    unsigned last=gz_bits(&z,1);
    unsigned type=gz_bits(&z,2);
    if(type==1) {
      for(;;) {
        int sym=gz_symbol(&z,count,symbol);
        if(sym<0||z.error)return -1;
        if(sym<256) {
          if(n>=total)return -1;
          gc_win[n&(GC_WIN-1u)]=(uint8_t)sym;
          if(pal)pixels[n]=pal[sym]; else bytes[n]=(uint8_t)sym;
          n++;
        } else if(sym==256) break;
        else {
          sym-=257;
          if(sym>=29)return -1;
          unsigned len=len_base[sym]+gz_bits(&z,len_extra[sym]);
          /* Huffman codes are packed MSB first, unlike the extra-bit fields. */
          unsigned dsym=0;
          for(int b=0;b<5;b++) dsym=(dsym<<1)|gz_bit(&z);
          if(dsym>=30)return -1;
          unsigned dist=dist_base[dsym]+gz_bits(&z,dist_extra[dsym]);
          if(dist>n)return -1;
          for(unsigned k=0;k<len;k++) {
            if(n>=total)return -1;
            uint8_t b=gc_win[(n-dist)&(GC_WIN-1u)];
            gc_win[n&(GC_WIN-1u)]=b;
            if(pal)pixels[n]=pal[b]; else bytes[n]=b;
            n++;
          }
        }
      }
    } else if(type==0) {
      gz_align(&z);
      if(z.end-z.p<4)return -1;
      unsigned len=(unsigned)z.p[0]|((unsigned)z.p[1]<<8);
      unsigned nlen=(unsigned)z.p[2]|((unsigned)z.p[3]<<8);
      z.p+=4;
      if((len^nlen)!=0xffffu||(uint32_t)(z.end-z.p)<len)return -1;
      while(len--) {
        if(n>=total)return -1;
        uint8_t b=*z.p++;
        gc_win[n&(GC_WIN-1u)]=b;
        if(pal)pixels[n]=pal[b]; else bytes[n]=b;
        n++;
      }
    } else return -1;
    if(z.error)return -1;
    if(last)break;
  }
  return (int)n;
}

/* Stream the presented frame as RGB332 bands, byte-identical to hw.c's
   send_frame() format so scripts/dev.py --grab can decode it. The audit line
   is optional: the hub prints its own, the games dump without one. */
#define GC_GRAB_BAND 80u          /* exact divisor of the 480-line frame */
void gc_capture(uint32_t fb) {
  uint32_t nbands=(H+GC_GRAB_BAND-1u)/GC_GRAB_BAND;
  for(uint32_t b=0;b<nbands;b++) {
    uint32_t sum=0;
    uint32_t band_h=H-b*GC_GRAB_BAND;
    if(band_h>GC_GRAB_BAND)band_h=GC_GRAB_BAND;
    puts_("\r\nFRM2");
    putc_((char)(W&255u)); putc_((char)((W>>8)&255u));
    putc_((char)(H&255u)); putc_((char)((H>>8)&255u));
    putc_((char)b); putc_((char)nbands);
    putc_((char)(band_h&255u)); putc_((char)((band_h>>8)&255u));
    for(uint32_t by=0;by<band_h;by++) {
      uint32_t y=b*GC_GRAB_BAND+by;
      for(uint32_t x=0;x<W;x++) {
        uint32_t px=REG(fb+y*STRIDE+x*4u);
        uint8_t v=(uint8_t)(((px>>16)&0xE0u)|((px>>11)&0x1Cu)|((px>>6)&0x03u));
        sum+=v; putc_((char)v);
      }
    }
    hex(sum); puts_("\r\n");
  }
}

/* Full-screen "now loading" card, presented before a game starts so the switch
   is visible instead of an abrupt jump. */
void gc_loading_screen(uint32_t fb,const GcGame *g,uint32_t *back) {
  ui_geom_begin(fb);
  for(int y=0;y<H;y+=6) {
    unsigned t=(unsigned)y*40u/(unsigned)H;      /* subtle vertical gradient */
    uint32_t c=0xff000000u|((6u+t/2u)<<16)|((10u+t)<<8)|(14u+t*2u);
    ui_rect(fb,0,y,W,6,c);
  }
  ui_rect(fb,120,H/2-40,400,80,0xff0f172au);
  ui_rect(fb,120,H/2-40,400,2,g->accent);
  ui_rect(fb,120,H/2+38,400,2,g->accent);
  ui_text_begin();
  ui_label(fb,140,H/2-24,"NOW LOADING",0xffe2e8f0u);
  ui_label(fb,140,H/2-4,g->title,g->accent);
  ui_label(fb,140,H/2+16,"Q RETURNS TO THE GAME CENTER",0xff94a3b8u);
  ui_end();
  gc_uart_report("launch",g->title);
  *back=present(fb);
}
