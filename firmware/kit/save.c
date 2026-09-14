/* Append-only save journal. Erase the next sector only when entering it; the
   preceding valid record remains in the other sector during erase/program.
   FPGA configuration and application partitions are never addressed here. */
#include "../game.h"
#include "save.h"
#define SPI(o) REG(SYSTEM_SPI_0_IO_CTRL+(o))
#define SAVE_BASE 0x007fe000u
#define SAVE_RECORDS 128u
#define SAVE_BYTES 64u
static uint32_t last_sequence;
static int last_slot=-1,flash_ok;
static KSave saved;
static int command(uint32_t c){uint32_t t=tick();while(!(SPI(4)&65535u))if(tick()-t>10000000u)return 0;SPI(0)=c;return 1;}
static int response(void){uint32_t t=tick();while(!(SPI(4)>>16))if(tick()-t>10000000u)return -1;return (int)(SPI(0)&255u);}
static int select_(void){return command(0x880);}
static int deselect(void){int ok=command(0x800);uint32_t t=tick();while(tick()-t<2000u){}return ok;}
static int address(uint32_t cmd,uint32_t a){return select_()&&command(0x100|cmd)&&command(0x100|((a>>16)&255))&&command(0x100|((a>>8)&255))&&command(0x100|(a&255));}
static int read_record(unsigned slot,uint8_t *b){
 if(slot>=SAVE_RECORDS||!address(3,SAVE_BASE+slot*SAVE_BYTES))return 0;
 for(unsigned i=0;i<SAVE_BYTES;i++){if(!command(0x200)){deselect();return 0;}int v=response();if(v<0){deselect();return 0;}b[i]=(uint8_t)v;}return deselect();
}
static uint32_t crc(const uint8_t *p,unsigned n){uint32_t c=~0u;while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return ~c;}
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void set32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static int valid(const uint8_t *b){if(get32(b)!=0x31564153u||get32(b+4)!=1u||get32(b+60)!=crc(b,60))return 0;
 if((b[16]&1u)==0||(b[16]&~7u))return 0;
 for(unsigned i=0;i<14;i++)if(b[17+i]>kit_powers[i].max_level)return 0;
 return 1;
}
static int changed(void){if(saved.gold!=ksave.gold||saved.unlocked!=ksave.unlocked)return 1;for(unsigned i=0;i<14;i++)if(saved.level[i]!=ksave.level[i])return 1;return 0;}
int kit_save_load(void){
 SPI(8)=0;SPI(0x20)=4;SPI(0x24)=5;SPI(0x28)=2;SPI(0x2c)=7;
 deselect();select_();command(0x1ab);deselect();select_();command(0x19f);
 unsigned id=0;for(unsigned i=0;i<3;i++){command(0x200);int v=response();if(v<0){deselect();return -1;}id=(id<<8)|(unsigned)v;}deselect();
 if(id!=0xef6017u)return -1;
 flash_ok=1;last_slot=-1;last_sequence=0;
 uint8_t b[SAVE_BYTES];
 for(unsigned slot=0;slot<SAVE_RECORDS;slot++){
  if(!read_record(slot,b))return -1;
  if(!valid(b))continue;
  uint32_t seq=get32(b+8);
  if(last_slot<0||(int32_t)(seq-last_sequence)>0){last_slot=(int)slot;last_sequence=seq;ksave.gold=get32(b+12);ksave.unlocked=b[16];for(unsigned i=0;i<14;i++)ksave.level[i]=b[17+i];}
 }
 saved=ksave;return last_slot>=0;
}
static int ready(void){uint32_t t=tick();for(;;){if(!select_()||!command(0x105)||!command(0x200))return 0;int v=response();deselect();if(v<0)return 0;if(!(v&1))return 1;if(tick()-t>200000000u)return 0;}}
static int write_enable(void){return select_()&&command(0x106)&&deselect();}
int kit_save_poll(void){
 if(!changed())return 0;
 if(!flash_ok)return -1;
 /* Commit only menus/results, so sector erasure never pauses live combat. */
 if(kg.scene==K_RUN)return 0;
 unsigned slot=(unsigned)(last_slot+1)%SAVE_RECORDS;uint32_t a=SAVE_BASE+slot*SAVE_BYTES;
 if(slot%64u==0){if(!ready()||!write_enable()||!address(0x20,a)||!deselect()||!ready())return -1;}
 uint8_t b[SAVE_BYTES]={0},readback[SAVE_BYTES];set32(b,0x31564153u);set32(b+4,1);set32(b+8,last_sequence+1);set32(b+12,ksave.gold);b[16]=ksave.unlocked;
 for(unsigned i=0;i<14;i++)b[17+i]=ksave.level[i];
 set32(b+60,crc(b,60));
 if(!write_enable()||!address(2,a))return -1;
 for(unsigned i=0;i<SAVE_BYTES;i++)if(!command(0x100|b[i])){deselect();return -1;}
 if(!deselect()||!ready()||!read_record(slot,readback))return -1;
 for(unsigned i=0;i<SAVE_BYTES;i++)if(b[i]!=readback[i])return -1;
 saved=ksave;last_slot=(int)slot;last_sequence++;return 1;
}
