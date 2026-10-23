"""Extract actual scan block/foe_cmd_live; preserve bench output, skip normal work."""
from pathlib import Path
import subprocess,tempfile,re
R=Path(__file__).resolve().parents[2]
s=(R/'game_center/firmware/rrootage/rr_loop.inc').read_text(encoding='utf-8')
a=s.index('                int nimpl=0;');b=s.index('\n            }\n            SECU(3);',a)
block=s[a:b]
f=(R/'game_center/firmware/rrootage/foe_sim.c').read_text(encoding='utf-8');a=f.index('int foe_cmd_live(');b=f.index('\nvoid foe_clear_zako',a);fn=f[a:b]
prefix=r'''
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#define FOE_MAX 1024
#define CMD_MAX_IMPL 4
#define ACTIVE_BULLET 2
typedef struct{int end;} Impl;
typedef struct{int count;Impl impls[4];} Cmd;
typedef struct{int spc;} Foe;
static Cmd g_cmd[1024];static Foe foes[1024];static unsigned char foe_live_flag[1024],g_cmd_used[1024];
static int calls,on,out,steps;static uint32_t ft0,ft1;static int nf;
static int bml_impl_is_end(const Impl *p){calls++;return p->end;}
static int rr_bench_active(void){return on;}
static void rr_bench_step(uint32_t t,int n,int im){(void)t;(void)n;out=im;steps++;}
'''
main=r'''
int main(void){
 for(int j=0;j<1000;j++){
  for(int i=0;i<1024;i++){
   foe_live_flag[i]=(i+j)%3!=0;foes[i].spc=(i+j)%4;g_cmd_used[i]=(i+j)%5!=0;
   g_cmd[i].count=(i+j)%6;for(int k=0;k<4;k++)g_cmd[i].impls[k].end=(i+k+j)%2;
  }
  on=1;calls=steps=0;ref();int expected=out;assert(steps==1);
  calls=steps=0;actual();assert(steps==1&&out==expected);
  on=0;calls=steps=0;actual();assert(calls==0&&steps==0);
 }
 puts("PASS 1000 pool states bench output exact, normal zero impl reads; read-only source");
}
'''
with tempfile.TemporaryDirectory(prefix='rr-scan-') as td:
 p=Path(td);c=p/'scan.c';e=p/'scan.exe';body=prefix+fn+'\nstatic void ref(void){\n#define RR_SCAN_BASELINE\n'+block+'\n#undef RR_SCAN_BASELINE\n}\nstatic void actual(void){'+block+'}\n'+main
 c.write_text(body,encoding='utf-8');zig=Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'
 def run(txt):
  c.write_text(txt,encoding='utf-8');subprocess.run([str(zig),'cc','-O2','-UNDEBUG',str(c),'-o',str(e)],check=True);return subprocess.run([str(e)],capture_output=True)
 ok=run(body);assert ok.returncode==0,ok.stderr;print(ok.stdout.decode().strip())
 bad=run(body.replace('if(rr_bench_active())\n#endif','if(!rr_bench_active())\n#endif'));assert bad.returncode,'negative condition accepted';print('PASS inverted bench condition rejected')
