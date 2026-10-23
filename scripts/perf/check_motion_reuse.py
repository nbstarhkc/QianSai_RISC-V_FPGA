"""Compare extracted actual stream motion/sync against 8f25713, with invalidation control."""
from pathlib import Path
import subprocess, tempfile, re
ROOT=Path(__file__).resolve().parents[2]
ZIG=Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'
new=(ROOT/'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8')
old=subprocess.check_output(['D:/Download/Git/cmd/git.exe','show','8f25713:stream/firmware/foe_sim_soa.c'],cwd=ROOT).decode('utf-8')
def motion(t):
    a=t.index('        h[i].cnt++;'); b=t.index('\n        { uint32_t t_ms',a)
    return t[a:b]
def sync(t):
    a=t.index('static inline void foe_to_hot('); b=t.index('static inline void hot_to_foe',a)
    return t[a:b]
def rename(t):
    return re.sub(r'\b(h|ds|foes|foe_to_hot)\b',lambda m:'ref_'+m[0],t)
types=new[new.index('typedef struct {'):new.index('void d2_shape_q')]
# Type names shared, arrays separate.
preamble=r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define FOE_MAX 1
#define FIX_ONE ((int64_t)1<<48)
typedef int64_t fix_t;
typedef struct { int x,y,d,spd,vx,vy,xReverse,px,py,mx,my,cnt,cntTotal,slowMvCnt,color,bshape,spc; fix_t speedRank,bsize; } Foe;
static Foe foes[1],ref_foes[1];
static int g_foe_pipe;
static int sctbl_get(int d){return (d%1024)-512;}
static int get_deg(int x,int y){return ((unsigned)x*31u+(unsigned)y*17u)&1023u;}
'''
main=r'''
static uint32_t rng=191875;
static uint32_t rnd(void){rng=rng*1664525u+1013904223u;return rng;}
int main(void){
 for(int trial=0;trial<20000;trial++){
  memset(h,0,sizeof h);memset(ref_h,0,sizeof ref_h);memset(ds,0,sizeof ds);memset(ref_ds,0,sizeof ref_ds);
  for(int step=0;step<50;step++){
   int i=0;g_foe_pipe=(trial%23==0);
   if(step==0 || step%7==0){
    Foe *f=&foes[0];
    f->x=(int)(rnd()%180001)-90000;f->y=(int)(rnd()%180001)-90000;f->px=f->x;f->py=f->y;
    f->d=rnd()%1024;f->spd=(int)(rnd()%4097)-2048;f->vx=(int)(rnd()%2001)-1000;f->vy=(int)(rnd()%2001)-1000;
    f->xReverse=(trial&1)?-1:1;f->speedRank=(trial%5==0)?0:(trial%5==1)?FIX_ONE:FIX_ONE/7*(trial%17-8);
    ref_foes[0]=*f;foe_to_hot(0);ref_foe_to_hot(0);
   }
   STEP_NEW
   STEP_OLD
   h[0].pad_=ref_h[0].pad_=0; /* compare semantic fields, then restore valid */
   assert(!memcmp(h,ref_h,sizeof h));assert(!memcmp(ds,ref_ds,sizeof ds));
   h[0].pad_=1;
  }
 }
 puts("PASS 1000000 steps spawn/reuse/BML-sync/rank/negative/pipe; state and draw exact");
}
'''.replace('STEP_NEW',motion(new)).replace('STEP_OLD',rename(motion(old)))
with tempfile.TemporaryDirectory(prefix='rr-motion-') as tmp:
    p=Path(tmp); c=p/'motion.c'; exe=p/'motion.exe'
    body=preamble+types+'\nstatic FoeHot ref_h[1]; static DrawSpr ref_ds[1];\n'+sync(new)+rename(sync(old))+main
    c.write_text(body,encoding='utf-8')
    subprocess.run([str(ZIG),'cc','-O2','-UNDEBUG',str(c),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    c.write_text(body.replace('p->pad_=0;', '/* missing invalidation */'),encoding='utf-8')
    subprocess.run([str(ZIG),'cc','-O2','-UNDEBUG',str(c),'-o',str(exe)],check=True)
    bad=subprocess.run([str(exe)],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    assert bad.returncode, 'negative control unexpectedly passed'
    print('PASS negative control rejects missing authoritative-sync invalidation')
