"""Actual PERF update/spawn/record oracle; no board IO. Trig/cell lookup are shared
fixtures, real scale and word math used. Not a full pixel/game oracle."""
from pathlib import Path
import subprocess,tempfile,re
from check_drawspr_refresh import function
ROOT=Path(__file__).resolve().parents[2]
ZIG=Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'
t=(ROOT/'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8')
old=subprocess.check_output(['D:/Download/Git/cmd/git.exe','-C',str(ROOT),'show','HEAD:stream/firmware/foe_sim_soa.c'],text=True,encoding='utf-8')
prefix='''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define FOE_MAX 1024
#define SP_K_Q32 11258999
#define FIELD_WIDTH_8 655360
#define FIELD_HEIGHT_8 491520
typedef struct { int w,h; uint32_t addr; int32_t inv_nom; } D2Cell;
static D2Cell cells[4]={{16,16,0x300000,65536},{16,16,0x301000,65000},{16,16,0x302000,70000},{16,16,0x303000,60000}};
static const D2Cell* sp_cell(int t,int c){return &cells[c&3];}
static struct { int x,y; } ship;
static int get_deg(int x,int y){return (x/1000+y/1000)&1023;}
static int sctbl_get(int a){a&=1023;return a<512?a-256:768-a;}
static uint32_t sink[8192];static int used;
static void sp_frame_setup(void){}
static void sp_emit_words(const uint32_t*w){memcpy(sink+used,w,16);used+=4;}
static void sp_flush(void){}
'''
helpers=function(t,'sp_scale_fix')+'\n'+function(t,'sp_make_words_fx')
def scene(text,p):
 s=text[text.index('/* ---- PERF element scene:'):]
 names=set(re.findall(r'\b(?:el|el_\w+|elem_\w+|Elem)\b',s))
 for name in sorted(names,key=len,reverse=True):s=re.sub(r'\b'+name+r'\b',p+name,s)
 return s
body=prefix+helpers+scene(old,'a_')+scene(t,'b_')
if 'el_ids' in t:body='#define CHECK_STABLE_IDS 1\n'+body
if '#define RR_PERF_DRAW_FAST 1' in t:body='#define RR_PERF_DRAW_FAST 1\n'+body
main='''
int main(void){unsigned cases=0; uint32_t ref[8192];
for(int pat=0;pat<4;pat++){
 a_elem_reset();b_elem_reset();a_elem_set_pattern(pat);b_elem_set_pattern(pat);
 for(int tick=0;tick<2500;tick++){
  if(tick%71==0){int d=(tick&1)?50:-50;a_elem_add_size(d);b_elem_add_size(d);}
  if(tick%127==0){a_elem_set_target(tick%2049);b_elem_set_target(tick%2049);}
  if(tick==1300){a_elem_reset();b_elem_reset();cells[0].inv_nom+=17;}
  a_elem_step(tick*19%10000,tick*31%20000);b_elem_step(tick*19%10000,tick*31%20000);
  if(a_el_n!=b_el_n)return 2;
#ifdef CHECK_STABLE_IDS
  for(int k=0;k<a_el_n;k++)if(memcmp(&a_el[k],&b_el[b_el_ids[k]],sizeof(a_Elem)))return 2;
#else
  if(memcmp(a_el,b_el,a_el_n*sizeof(a_Elem)))return 2;
#endif
  used=0;a_elem_draw();int n=used;memcpy(ref,sink,n*4);used=0;b_elem_draw();
  if(n!=used||memcmp(ref,sink,n*4))return 3;cases++;
 }
}
printf("PASS %u actual update/spawn/ordered-record frames, four patterns, resize/re-entry/cell reload\\n",cases);return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='rr-elem-') as d:
 p=Path(d);src=p/'check.c';exe=p/'check.exe'
 for negative in (False,True):
  s=body.replace('*sc=el_scale[ci]','*sc=el_scale[ci]')
  if negative:s=s.replace('*sc=b_el_scale[ci];','*sc=b_el_scale[ci]+1;')
  src.write_text(s+main)
  subprocess.run([str(ZIG),'cc','-O2','-UNDEBUG',str(src),'-o',str(exe)],check=True)
  r=subprocess.run([str(exe)])
  assert (r.returncode!=0)==negative
 print('PASS wrong-scale negative control rejected')
