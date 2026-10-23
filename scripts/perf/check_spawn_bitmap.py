"""Compare actual old/new allocation functions, cursor order and slot reuse."""
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[2]
ZIG=Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'

def function(text,name,prefix):
    start=text.index(prefix+name+'(')
    end=text.index('{',start)+1
    depth=1
    while depth:
        depth+=(text[end]=='{')-(text[end]=='}')
        end+=1
    return text[start:end]

old=subprocess.check_output(['git','show','39ea537:game_center/firmware/rrootage/foe_sim.c'],cwd=ROOT,text=True,encoding='utf-8')
new=(ROOT/'game_center/firmware/rrootage/foe_sim.c').read_text(encoding='utf-8')
old_alloc=function(old,'foe_get_next','Foe* ').replace('foe_get_next','old_alloc').replace('foeIdx','old_idx')
new_alloc=function(new,'foe_get_next','Foe* ').replace('foe_get_next','new_alloc')
helpers=function(new,'foe_free_set','static void ')+'\n'+function(new,'foe_high_bit','static unsigned ')
mark=function(new,'foe_mark','static inline void ')
init=function(new,'foe_init','void ')
helpers+='\n'+mark+'\n'+init
pre=r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FOE_MAX 1024
#define NOT_EXIST 0
static uint8_t g_cmd_used[FOE_MAX];
typedef struct { int spc; } Foe;
static Foe foes[FOE_MAX];
static uint8_t foe_live_flag[FOE_MAX];
static int foeIdx=FOE_MAX,old_idx=FOE_MAX;
static uint32_t foe_free_bits[FOE_MAX/32],foe_free_words;
static int foe_index_of(Foe *p){return (int)(p-foes);}
'''
post=r'''
static uint32_t seed=191875;
static uint32_t rng(void){seed=1664525u*seed+1013904223u;return seed;}
static unsigned long cases;
static void check(void){
 Foe *a=old_alloc(),*b=new_alloc();
 if(a!=b||old_idx!=foeIdx){printf("FAIL case=%lu cursor=%d/%d slot=%d/%d\n",cases,old_idx,foeIdx,a?(int)(a-foes):-1,b?(int)(b-foes):-1);exit(1);}
 cases++;
}
static void set_slot(int i,int available){foe_mark(&foes[i],available?NOT_EXIST:1);}
int main(void){
 foe_init();old_idx=FOE_MAX;check();
 for(int i=0;i<FOE_MAX;i++)set_slot(i,0);
 for(int c=0;c<=FOE_MAX;c++){old_idx=foeIdx=c;check();check();}
 for(int hole=0;hole<FOE_MAX;hole++){
  set_slot(hole,1);
  for(int c=0;c<=FOE_MAX;c++){old_idx=foeIdx=c;check();}
  set_slot(hole,0);
 }
 for(int i=0;i<FOE_MAX;i++)set_slot(i,1);
 old_idx=foeIdx=FOE_MAX;
 for(unsigned n=0;n<300000;n++){
  unsigned op=rng()%5u, i=rng()%FOE_MAX;
  if(op<2)set_slot((int)i,op==0);
  check();
  if(op==2&&foeIdx>=0&&!foe_live_flag[foeIdx])set_slot(foeIdx,0);
  if(op==3){set_slot((int)i,1);check();}
  if(op==4)check();
 }
 printf("PASS %lu allocator calls: all cursors/holes, full pool, immediate recycle, unreserved returns\n",cases);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as temp:
    p=Path(temp); c=p/'check.c'; exe=p/'check.exe'
    for negative in (False,True):
        h=helpers.replace('foe_free_words |= 1u << word;','foe_free_words |= 1u;',1) if negative else helpers
        c.write_text(pre+h+'\n'+old_alloc+'\n'+new_alloc+post,encoding='utf-8')
        subprocess.run([str(ZIG),'cc','-O2','-UNDEBUG',str(c),'-o',str(exe)],check=True)
        result=subprocess.run([str(exe)],capture_output=True,text=True)
        print(result.stdout.strip())
        assert (result.returncode!=0)==negative
    print('PASS negative summary-bit mutation rejected')
