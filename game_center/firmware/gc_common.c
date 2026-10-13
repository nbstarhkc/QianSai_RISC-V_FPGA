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
static uint8_t  gc_pad_seen GC_DDR;
static uint16_t gc_pad_prev_btn GC_DDR;
static uint8_t  gc_pad_prev_pad GC_DDR;
static uint32_t gc_pad_reports GC_DDR;
static uint32_t gc_pad_errors GC_DDR;
static int16_t  gc_pad_ax GC_DDR, gc_pad_ay GC_DDR;

/* One APB snapshot read per rendered frame. Maps the receiver onto the same
   bit language the keyboard uses:
     A            -> GC_A  (confirm / fire)
     B and X      -> GC_B  (secondary / pause / mode)
     Start, Back  -> back  (the Q / ESC action, rising edge only)
   A missing or disconnected receiver reports nothing, which also clears held
   direction state in the caller. The A counter is dropped while the link is
   down because re-enumeration resets it in hardware, and a stale latch would
   turn that reset into a phantom confirmation. */
GcPad gc_gamepad(void) {
  GcPad out={0,0,0,0,0};
  if(!usb_gamepad_present()) { gc_pad_seen=0; gc_pad_prev_pad=0; return out; }
  uint32_t state=usb_gamepad_state();
  uint16_t buttons=(uint16_t)usb_gamepad_read(USB_GAMEPAD_BUTTONS);
  uint32_t axes=usb_gamepad_read(USB_GAMEPAD_LEFT_AXIS);
  gc_pad_reports=usb_gamepad_read(USB_GAMEPAD_REPORTS);
  gc_pad_errors=usb_gamepad_read(USB_GAMEPAD_ERRORS);
  if(!(state&USB_GAMEPAD_VALID)) { gc_pad_seen=0; gc_pad_prev_pad=0; return out; }
  uint8_t had=gc_pad_seen;
  uint16_t count=USB_GAMEPAD_A_COUNT(state);
  uint16_t rising=had ? (uint16_t)(buttons&~gc_pad_prev_btn) : 0;
  if(had&&count!=gc_pad_acnt) out.rise|=GC_A;   /* counter never skips a tap */
  gc_pad_acnt=count; gc_pad_prev_btn=buttons; gc_pad_seen=1;
  if(state&USB_GAMEPAD_LEFT)  out.pad|=GC_LEFT;
  if(state&USB_GAMEPAD_RIGHT) out.pad|=GC_RIGHT;
  if(state&USB_GAMEPAD_UP)    out.pad|=GC_UP;
  if(state&USB_GAMEPAD_DOWN)  out.pad|=GC_DOWN;
  if(state&USB_GAMEPAD_A_HELD) out.pad|=GC_A;
  if(buttons&(USB_GAMEPAD_BTN_B|USB_GAMEPAD_BTN_X)) out.pad|=GC_B;
  /* Analogue left stick. The hardware already applies hysteresis for the
     digital direction bits; the vector needs its own dead zone so a resting
     stick cannot creep. LY is positive upwards, screen y grows downwards. */
  {
    int32_t lx=(int16_t)(axes&0xffffu), ly=(int16_t)(axes>>16);
    if(lx>-GC_STICK_DEADZONE&&lx<GC_STICK_DEADZONE)lx=0;
    if(ly>-GC_STICK_DEADZONE&&ly<GC_STICK_DEADZONE)ly=0;
    out.ax=(int16_t)(lx*256/32767);
    out.ay=(int16_t)(-ly*256/32767);
    gc_pad_ax=out.ax; gc_pad_ay=out.ay;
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
  in.ch=0; in.back=0; in.grab=0; in.hold=0; in.quit=0; in.ax=0; in.ay=0;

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
  }
  puts_(" sched_frames=");hex(frame_sched_frames);
  puts_(" sched_stalls=");hex(frame_sched_stalls);
  puts_(" sched_pub=");hex(frame_sched_publish_ticks/100u);
  puts_(" sched_wait=");hex(frame_sched_wait_ticks/100u);
  /* Both must stay 0. badtgt: handed back a buffer the scanout was scanning.
     unconf: submitted with a flip outstanding and no frame_pipeline_begin()
     in between, i.e. the caller drew into the returned buffer before the
     previous latch was confirmed (dirty-region games flicker only their
     overlays in that case, because the untouched background stays correct). */
  puts_(" badtgt=");hex(frame_pipe_bad_target);
  puts_(" unconf=");hex(frame_pipe_unconfirmed);
  puts_(" defer=");hex(frame_defer_flip);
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
  /* A frame may still be pending in the common three-buffer scheduler. Make
     that frame the displayed one before freezing DDR for the host capture. */
  frame_pipeline_finish();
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
#define GC_GRAB_BAND 72u
void gc_capture(uint32_t fb) {
  uint32_t nbands=H/GC_GRAB_BAND;
  for(uint32_t b=0;b<nbands;b++) {
    uint32_t sum=0;
    puts_("\r\nFRM2");
    putc_((char)(W&255u)); putc_((char)((W>>8)&255u));
    putc_((char)(H&255u)); putc_((char)((H>>8)&255u));
    putc_((char)b); putc_((char)nbands);
    putc_((char)(GC_GRAB_BAND&255u)); putc_((char)((GC_GRAB_BAND>>8)&255u));
    for(uint32_t by=0;by<GC_GRAB_BAND;by++) {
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
