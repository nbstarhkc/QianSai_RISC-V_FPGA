#include <assert.h>
#include <stdio.h>
#include "../firmware/game.h"

static const char *uart_bytes;
static uint32_t uart_read(unsigned offset){
 if(offset==4)return *uart_bytes?1u<<24:0;
 assert(offset==0 && *uart_bytes);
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

uint32_t affine_uncached,row_pipeline,background_pipeline,read_pipe2,write_pipe2;
uint32_t no_midfence,vid_fast,sort_kc,prof_cmd,hud_skiptext,triple_buffer;
uint32_t gpu_text,lightning_slices,gem_cache,tile_enabled;
volatile uint32_t grab_req;
void blit_fence(void){}
void present_wait(void){}
void ring_toggle(void){}
void kit_benchmark(void){}
int kit_save_poll(void){return 0;}

static void send(const char *keys){uart_bytes=keys;handle_input();assert(!*uart_bytes);}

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
 puts("UART input: F/f confirm, pause/resume, reward and ! diagnostic PASS");
 return 0;
}
