"""Compile the actual dense-list functions and compare every mutation to 1e0e954."""
from pathlib import Path
import subprocess
import tempfile
import re

ROOT = Path(__file__).resolve().parents[2]
ZIG = Path.home() / 'tool/zig-windows-x86_64-0.13.0/zig.exe'
source = (ROOT/'game_center/firmware/rrootage/foe_sim.c').read_text(encoding='utf-8')
actual = source[source.index('static int16_t foe_live_idx'):source.index('\n#endif\nstatic inline void foe_mark')]
git = 'D:/Download/Git/cmd/git.exe'
old = subprocess.check_output([git, 'show', '1e0e954:stream/firmware/foe_sim_soa.c'], cwd=ROOT).decode('utf-8')
old = old[old.index('static int16_t foe_live_idx'):old.index('/* 热结构')]
old = re.sub(r'\b(foe_live_idx|foe_n_live|foe_live_push|foe_live_drop)\b', lambda m: 'ref_'+m[0], old)
main = r'''
static uint8_t live[FOE_MAX];
static uint32_t rng=123456789, events;
static uint32_t rnd(void){rng=rng*1664525u+1013904223u;return rng;}
static void check(void){
 assert(foe_n_live==ref_foe_n_live);
 assert(!memcmp(foe_live_idx,ref_foe_live_idx,foe_n_live*sizeof(int16_t)));
 for(int k=0;k<foe_n_live;k++)assert(foe_live_pos[foe_live_idx[k]]==k);
 events++;
}
static void push(int i){if(!live[i]){live[i]=1;foe_live_push(i);ref_foe_live_push(i);}check();}
static void drop(int i){live[i]=0;foe_live_drop(i);ref_foe_live_drop(i);check();}
int main(void){
 for(int run=0;run<30;run++){
  memset(live,0,sizeof live);foe_n_live=ref_foe_n_live=0;check();
  for(int i=FOE_MAX-1;i>=0;i--)push(i);
  for(int i=0;i<FOE_MAX;i++)drop(i);
  for(int i=0;i<FOE_MAX;i++)drop(i);
  for(int i=0;i<10000;i++){int idx=rnd()%FOE_MAX;if(rnd()&0x10000)push(idx);else drop(idx);}
 }
 printf("PASS events=%u seed=123456789 full/reset/reuse/duplicate/random; dense order exact\n",events);
}
'''
with tempfile.TemporaryDirectory(prefix='rr-live-') as tmp:
    p=Path(tmp)
    c=p/'live.c'
    c.write_text('#include <stdint.h>\n#include <string.h>\n#include <assert.h>\n#include <stdio.h>\n#define FOE_MAX 1024\n'+actual+'\n'+old+'\n'+main,encoding='utf-8')
    exe=p/'live.exe'
    subprocess.run([str(ZIG),'cc','-O2','-UNDEBUG','-std=c11',str(c),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    # Negative control: deliberately omit the swap-last reverse-index update.
    c.write_text(c.read_text().replace('foe_live_pos[tail] = (uint16_t)k;', ';'),encoding='utf-8')
    subprocess.run([str(ZIG),'cc','-O2','-UNDEBUG','-std=c11',str(c),'-o',str(exe)],check=True)
    bad=subprocess.run([str(exe)],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    assert bad.returncode, 'negative control unexpectedly passed'
    print('PASS negative control rejected missing swap-last reverse-index update')
