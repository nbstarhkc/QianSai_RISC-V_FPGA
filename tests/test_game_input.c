#include <assert.h>
#include <stdio.h>
#include "../firmware/game.h"
#include "../firmware/kit/demo.h"
#include "../game_center/firmware/gc_common.h"

static const char *uart_bytes;
static unsigned uart_length;
static uint32_t uart_read(unsigned offset){
 if(offset==4)return uart_length?1u<<24:0;
 assert(offset==0 && uart_length);
 uart_length--;
 return (unsigned char)*uart_bytes++;
}
static uint32_t gpio=~0u,apb[256];
static volatile uint32_t *input_register(uint32_t address){
 if(address==SYSTEM_GPIO_0_IO_CTRL)return &gpio;
 assert(address>=IO_APB_SLAVE_0_INPUT && address<IO_APB_SLAVE_0_INPUT+sizeof(apb));
 return &apb[(address-IO_APB_SLAVE_0_INPUT)/4];
}
/* Exercise the real UART dispatcher with read-to-pop FIFO semantics. */
#undef U
#define U(offset) uart_read(offset)
#undef REG
#define REG(address) (*input_register(address))
#include "../firmware/game.c"

/* The Kit folds the shared gamepad snapshot into its own mask/edge path; this
   stub drives it directly so the merge is covered without the USB registers. */
static uint8_t pad_bits,pad_rise,pad_back;
static int16_t pad_ax,pad_ay;
GcPad gc_gamepad(void){ GcPad p={pad_bits,pad_rise,pad_back,pad_ax,pad_ay,0,0}; pad_rise=pad_back=0; return p; }
void gc_gamepad_reset(void){ pad_bits=pad_rise=pad_back=pad_ax=pad_ay=0; }

uint32_t affine_uncached,row_pipeline,background_pipeline,read_pipe2,write_pipe2;
uint32_t no_midfence,vid_fast,sort_kc,prof_cmd,hud_skiptext,triple_buffer;
uint32_t gpu_text,lightning_slices,gem_cache,tile_enabled;
uint32_t g_sp_kit,g_sp_full,bg_eager,diag_skip_ground;
void report(const char *s,uint32_t v){ (void)s; (void)v; }
volatile uint32_t grab_req;
void blit_fence(void){}
void present_wait(void){}
void ring_toggle(void){}
void kit_benchmark(void){}
int kit_save_poll(void){return 0;}

static void send_bytes(const char *keys,unsigned n){uart_bytes=keys;uart_length=n;handle_input();assert(!uart_length);}
static void send(const char *keys){unsigned n=0;while(keys[n])n++;send_bytes(keys,n);}

int main(void){
 kit_init(12345);identity_fast=1;
 assert(kg.scene==K_MAIN);
 send("F");assert(kg.scene==K_CHARACTER);assert(identity_fast==1);
 send("f");assert(kg.scene==K_STAGE);assert(identity_fast==1);
 send("F");assert(kg.scene==K_RUN);assert(identity_fast==1);
 send("Q");assert(kg.scene==K_PAUSE);
 send("F");assert(kg.scene==K_RUN);
 kg.scene=K_DRAFT;kg.offer_count=3;kg.offers[0]=1;kg.selection=0;
 unsigned level=kg.active_level[1];
 send("F");assert(kg.scene==K_RUN);assert(kg.active_level[1]==level+1);
 send("!");assert(identity_fast==0);assert(kg.scene==K_RUN);
 send("!");assert(identity_fast==1);
 reset_game_input();kit_init(12345);
 send_bytes("*\x10",2);assert(kg.scene==K_CHARACTER);
 for(int i=0;i<60;i++){send_bytes("*\x10",2);assert(kg.scene==K_CHARACTER);}
 send_bytes("*\0",2);send_bytes("*\x10",2);assert(kg.scene==K_STAGE);
 send_bytes("*\0",2);send_bytes("*\x10",2);assert(kg.scene==K_RUN);
 send_bytes("*\x02",2);assert(mask==2);
 int32_t before=kg.x;
 for(int i=0;i<30;i++){send("");step_game();assert(mask==2);}
 assert(kg.x>before);
  send_bytes("*\0",2);assert(!mask);
  send("*");reset_game_input();send("Q");assert(kg.scene==K_PAUSE);
  send_bytes("*\x04",2);assert(mask==4);reset_game_input();assert(!mask&&!pending_pulse&&!input_escape);
  /* Gamepad: A confirms menus, Start/Back is the Q action, held directions
     move the character, and a fresh link must not synthesise a press. */
  reset_game_input();kit_init(12345);
  pad_bits=0;pad_rise=0;pad_back=0;handle_input();assert(kg.scene==K_MAIN);
  pad_rise=GC_A;handle_input();assert(kg.scene==K_CHARACTER);
  pad_rise=GC_A;handle_input();assert(kg.scene==K_STAGE);
  pad_rise=GC_A;handle_input();assert(kg.scene==K_RUN);
  pad_back=1;handle_input();assert(kg.scene==K_PAUSE);
  pad_back=1;handle_input();assert(kg.scene==K_RUN);
  pad_bits=GC_RIGHT;before=kg.x;
  for(int i=0;i<30;i++){pad_rise=0;handle_input();step_game();}
  assert(kg.x>before);
  /* Releasing the stick must clear the held mask; it used to latch forever
     because the gamepad bits were ORed into the 100 ms controller latch. */
  pad_bits=0;handle_input();assert(mask==0);
  step_game();assert(kg.keys==0);
  pad_rise=GC_DOWN;handle_input();assert(kg.scene==K_RUN);   /* direction never pauses */
  pad_rise=GC_A;handle_input();assert(kg.scene==K_RUN);      /* A does not pause either */
  /* Start/Back must hand the display back to the launcher from the Kit main
     menu (the Q handler), and resume from the pause menu. */
  reset_game_input();kit_init(12345);kit_return_hub=0;
  assert(kg.scene==K_MAIN);
  pad_back=1;handle_input();assert(kit_return_hub==1);
  kit_return_hub=0;
  send("F");send("f");send("F");assert(kg.scene==K_RUN);
  pad_back=1;handle_input();assert(kg.scene==K_PAUSE);
  pad_back=1;handle_input();assert(kg.scene==K_RUN);
  pad_back=1;handle_input();assert(kg.scene==K_PAUSE);
  pad_rise=GC_DOWN;handle_input();assert(kg.selection==1);
  pad_rise=GC_A;handle_input();assert(kg.scene==K_QUIT);
  pad_rise=GC_DOWN;handle_input();assert(kg.selection==1);
  pad_rise=GC_A;handle_input();assert(kg.scene==K_MAIN);
  pad_back=1;handle_input();assert(kit_return_hub==1);
  reset_game_input();
  /* 360-degree stick: a 45-degree push must move diagonally, its per-axis step
     must stay below a straight push (no 8-way diagonal bonus), and a partial
     deflection must walk proportionally slower. */
  reset_game_input();kit_init(12345);kit_return_hub=0;
  send("F");send("f");send("F");assert(kg.scene==K_RUN);
  pad_ax=181;pad_ay=181;handle_input();
  int32_t bx=kg.x,by=kg.y;step_game();
  int32_t d45x=kg.x-bx,d45y=kg.y-by;
  assert(d45x>0&&d45y>0);
  pad_ax=0;pad_ay=256;handle_input();
  bx=kg.x;by=kg.y;step_game();
  int32_t dstraight=kg.y-by;
  assert(dstraight>d45y);
  pad_ay=64;handle_input();
  bx=kg.x;by=kg.y;step_game();
  int32_t dquarter=kg.y-by;
  assert(dquarter>0&&dquarter<dstraight/2);
  pad_ax=0;pad_ay=0;handle_input();assert(kg.analog_x==0&&kg.analog_y==0);
  puts("Analogue stick: 360-degree vector, unit speed, partial deflection PASS");
  send("0:");assert(kit_demo_mode==7&&kit_storm_n==64);
  send(">");assert(kit_storm_n==65);send("<");assert(kit_storm_n==64);
  send("|");assert(kit_trial_frozen);send(",");assert(kit_trial_active);
  for(unsigned i=0;i<70;i++)kit_trial_tick(1000000,0,700000,0);
  assert(!kit_trial_active);
  puts("Gamepad input: A confirm, Start/Back pause, held stick movement PASS");
  puts("UART input: F/f confirm, pause/resume, reward and ! diagnostic PASS");
 puts("Kit integration: held actions only once, continuous movement/release and reentry reset PASS");
 return 0;
}
