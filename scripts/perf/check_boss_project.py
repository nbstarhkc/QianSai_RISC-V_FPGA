"""Host-only ordered submission check for RR_BOSS_PROJECT_FAST (no firmware build).

Extracts production projection/line/triangle and Boss draw functions. Unchanged
star/core draws are ordered markers, not rasterized; compares every affine
submission attempt, its synthetic acceptance result, and renderer counters.
Generators run with write_text intercepted: generated files are never written.
"""
from pathlib import Path
import contextlib
import io
import re
import runpy
import subprocess
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
ZIG = Path.home() / 'tool/zig-windows-x86_64-0.13.0/zig.exe'


def function(text, name):
    match = re.search(r'^(?:static (?:inline )?)?(?:void|int32_t) ' + name + r'\(', text, re.M)
    if not match:
        raise AssertionError('function missing: ' + name)
    brace = text.index('{', match.start())
    depth, end = 1, brace + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[match.start():end]


def generated(script, target):
    outputs = {}
    def capture(path, text, *args, **kwargs):
        assert path.resolve() == target.resolve(), 'unexpected generator output'
        outputs[str(target)] = text
        return len(text)
    with patch.object(Path, 'write_text', capture), contextlib.redirect_stdout(io.StringIO()):
        runpy.run_path(str(script), run_name='__main__')
    return outputs[str(target)]


PRE = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FB_STRIDE 2560
#define FB_W 640
#define FB_H 480
#define D2_PX_FIX 2531485
#define AF_ADD 1
#define LINE_SPLIT_MAX 16
#define RR_LEGACY_LINEMATH 1
#define FIELD_SCREEN_RATIO 10000
#define BOSS_PATTERN_CHANGE_CNT 100
#define CREATING 0
#define ATTACKING 1
#define CHANGE 2
#define LAST_ATTACK 3
#define DESTROIED 4
static int g_probe_skip;
typedef struct {uint32_t addr; int w,h,ax,ay;} D2Cell;
typedef struct {int32_t qx[2][2],qy[2][2],qz[2][2]; int wingNum; int64_t size;} BossWing;
typedef struct {int32_t qfp[5][3],qfex[3][3]; BossWing wing[5],eWing[3]; int posNum,epNum,diffuse;} BossTree;
static struct {int state,stateCnt,x,y,batteryGroupNum,cnt,r,g,b;} boss;
static struct {BossTree tree[10]; int diffuse;} bossShape;
static int g_rr_skip_boss,g_rr_skip_hud;
static D2Cell lc={4096,3,40,1,20},tc={8192,40,40,0,0};
static const D2Cell *g_line_c=&lc,*g_tri_c=&tc;
static uint32_t g_fb=0x100000;
static int32_t g_inv_dpx=1697;
static int g_cli0,g_cli1=640,g_cmds,g_n_ec,g_n_sq,g_n_line;
static int g_line_call,g_line_nocell,g_line_cull,g_line_short,rr_diag_nosplit;
static unsigned g_seg_rej,g_seg_in,g_seg_ok;
static struct {int cmds,cmds_affine; long px_bbox;} d2_stats;
static uint32_t seq[8192][20]; static unsigned count,attempt;
static unsigned long long ratios;
static int mul16(int32_t a,int32_t b){return (int32_t)(((int64_t)a*b)>>16);}
static int32_t d2_div_d(int64_t n,int32_t d){return (int32_t)(n/d);}
static uint32_t d2_isqrt64(uint64_t n){
 uint64_t r=0,b=(uint64_t)1<<62;
 while(b>n)b>>=2;
 while(b){if(n>=r+b){n-=r+b;r=(r>>1)+b;}else r>>=1;b>>=2;}
 return (uint32_t)r;
}
static uint32_t* record(unsigned type){
 if(count==8192)abort(); uint32_t *p=seq[count++]; memset(p,0,80);p[0]=type;return p;
}
static int rr_submit_affine(uint32_t src,uint32_t dst,uint32_t w,uint32_t h,uint32_t stride,
 int32_t ia,int32_t ib,int32_t ic,int32_t id,int32_t u,int32_t v,uint32_t tw,uint32_t th,uint32_t tint,uint32_t add){
 uint32_t *p=record(1); int ok=(++attempt%7)!=0;
 uint32_t args[]={src,dst,w,h,stride,(uint32_t)ia,(uint32_t)ib,(uint32_t)ic,(uint32_t)id,(uint32_t)u,(uint32_t)v,tw,th,tint,add,(uint32_t)ok};
 memcpy(p+1,args,sizeof(args));return ok;
}
static int rr_submit_affine_xy(uint32_t src,int x,int y,uint32_t w,uint32_t h,
 int32_t ia,int32_t ib,int32_t ic,int32_t id,int32_t u,int32_t v,uint32_t tw,uint32_t th,uint32_t tint,uint32_t add){
 return rr_submit_affine(src,g_fb+(uint32_t)y*FB_STRIDE+(uint32_t)x*4,w,h,FB_STRIDE,ia,ib,ic,id,u,v,tw,th,tint,add);
}
static void d2_star_q(int f,int32_t x,int32_t y,int32_t z,int a,int32_t size){
 uint32_t *p=record(2);p[1]=f;p[2]=x;p[3]=y;p[4]=z;p[5]=a;p[6]=size;
}
static void d2_core_q(int32_t x,int32_t y,int cnt,int r,int g,int b){
 uint32_t *p=record(3);p[1]=x;p[2]=y;p[3]=cnt;p[4]=r;p[5]=g;p[6]=b;
}
static uint32_t seed=20261023;
static uint32_t rng(void){seed=seed*1664525u+1013904223u;return seed;}
static int32_t rndq(int range){return (int32_t)(rng()%(unsigned)(2*range+1))-range;}
'''

POST = r'''
int main(void){
 unsigned long long total=0,totalratios=0; unsigned maxcount=0;
 static const int sizes[]={0,65,66,32768,65536,131072};
 for(int test=0;test<6000;test++){
  memset(&bossShape,0,sizeof(bossShape));
  boss.state=test%6;boss.stateCnt=(test/6)%100;
  boss.x=rndq(160000);boss.y=rndq(100000);boss.cnt=test;
  boss.r=240;boss.g=240;boss.b=120;
  boss.batteryGroupNum=2*(1+(test%5));bossShape.diffuse=test%2?100:0;
  for(int t=0;t<boss.batteryGroupNum;t++){
   BossTree *bt=&bossShape.tree[t];bt->posNum=3+(rng()%3);bt->epNum=1+rng()%3;bt->diffuse=test%3?80:0;
   for(int j=0;j<5;j++){
    bt->qfp[j][0]=rndq(4*65536);bt->qfp[j][1]=rndq(4*65536);
    bt->qfp[j][2]=test%4?rndq(2*65536):0;
   }
   for(int j=0;j<3;j++){
    bt->qfex[j][0]=rndq(6*65536);bt->qfex[j][1]=rndq(6*65536);bt->qfex[j][2]=0;
   }
   for(int j=0;j<8;j++){
    BossWing *w=j<5?&bt->wing[j]:&bt->eWing[j-5];w->wingNum=j<5?2:1;
    w->size=(int64_t)sizes[(test+j)%6]*4294967296LL;
    for(int i=0;i<2;i++)for(int k=0;k<2;k++){
     w->qx[i][k]=rndq(2*65536);w->qy[i][k]=rndq(2*65536);w->qz[i][k]=rndq(65536);
    }
   }
  }
  /* Deterministic visible nondegenerate first complete-state case. */
  if(test==1){boss.x=boss.y=0;boss.batteryGroupNum=2;
   BossTree *bt=&bossShape.tree[0];bt->qfp[0][0]=0;bt->qfp[0][1]=0;bt->qfp[0][2]=0;
   bt->qfp[1][0]=65536;bt->qfp[1][1]=0;bt->qfp[1][2]=0;
   BossWing *w=&bt->wing[0];w->size=281474976710656LL;
   w->qx[0][0]=w->qx[0][1]=0;w->qy[0][0]=w->qy[0][1]=65536;w->qz[0][0]=w->qz[0][1]=0;
  }
  g_cli0=test%3?0:128;g_cli1=test%3?640:512;
  rr_diag_nosplit=test%2;g_line_c=test%17?&lc:NULL;g_tri_c=test%19?&tc:NULL;
  g_fb=0x100000+(test%3)*0x100000;g_rr_skip_boss=test%23==0;
  count=attempt=0;ratios=0;g_n_sq=g_n_line=g_line_call=g_line_nocell=g_line_cull=g_line_short=g_n_ec=g_cmds=0;
  memset(&d2_stats,0,sizeof(d2_stats));
  draw_boss_engine();
  uint32_t stats[]={count,attempt,g_n_sq,g_n_line,g_line_call,g_line_nocell,g_line_cull,g_line_short,g_n_ec,g_cmds,d2_stats.cmds,d2_stats.cmds_affine,(uint32_t)d2_stats.px_bbox};
  if(fwrite(stats,sizeof(stats),1,stdout)!=1 || fwrite(seq,80,count,stdout)!=count)return 2;
  total+=attempt;totalratios+=ratios;if(count>maxcount)maxcount=count;
 }
 fprintf(stderr,"PASS 6000 Boss sequences attempts=%llu max_events=%u ratio_calls=%llu\n",total,maxcount,totalratios);
 return 0;
}
'''


def harness(draw, frame, header):
    decl = header[header.index('typedef struct { int32_t sx1'):header.index('#endif', header.index('typedef struct { int32_t sx1'))]
    names = ['w2s_ratio_q16', 'w2sx_q16', 'w2sy_q16', 'emit_seg_i', 'emit_line_fx',
             'd2_line_q', 'd2_line_part_q', 'emit_tri_i', 'd2_square_q']
    funcs = '\n'.join(function(draw, name) for name in names)
    # Instrument source ratio entries only, without changing the arithmetic.
    funcs = funcs.replace('w2s_ratio_q16(int32_t zq)\n{', 'w2s_ratio_q16(int32_t zq)\n{\n    ratios++;')
    fast = '\n#if defined(RR_BOSS_PROJECT_FAST) && RR_BOSS_PROJECT_FAST\n' + decl
    fast += function(draw, 'd2_boss_edge_q') + '\n' + function(draw, 'd2_boss_square_q') + '\n#endif\n'
    wings = function(frame, 'qmul16') + '\n' + function(frame, 'draw_wing_engine') + '\n' + function(frame, 'draw_ewing_engine')
    wings += '\n#if defined(RR_BOSS_PROJECT_FAST) && RR_BOSS_PROJECT_FAST\n' + function(frame, 'draw_boss_edge_engine') + '\n#endif\n'
    return PRE + funcs + fast + wings + function(frame, 'draw_boss_engine') + POST


def main():
    src = ROOT/'game_center/firmware/rrootage'
    draw = (src/'draw2_sim.c').read_text(encoding='utf-8')
    frame = (src/'frame_sim.c').read_text(encoding='utf-8')
    header = (src/'draw2_sim.h').read_text(encoding='utf-8')
    gd = generated(ROOT/'stream/scripts/gen_draw2_soa.py', ROOT/'stream/firmware/draw2_sim_soa.c')
    gf = generated(ROOT/'stream/scripts/gen_frame_soa.py', ROOT/'stream/firmware/frame_sim_soa.c')
    with tempfile.TemporaryDirectory(prefix='rr_boss_project_') as temp:
        temp = Path(temp)
        def run(text, flag, label):
            c, exe = temp/(label+'.c'), temp/(label+'.exe')
            c.write_text(text, encoding='utf-8')
            flags = [] if flag is None else ['-DRR_BOSS_PROJECT_FAST='+str(flag)]
            subprocess.run([str(ZIG),'cc','-O2','-std=c11','-fwrapv','-UNDEBUG',
                            *flags,str(c),'-o',str(exe)],check=True)
            result = subprocess.run([str(exe)],capture_output=True,check=True)
            print(label + ': ' + result.stderr.decode().strip())
            return result.stdout
        reference = None
        for label, d, f in [('source',draw,frame),('generated',gd,gf)]:
            text = harness(d,f,header)
            baseline = run(text,0,label+'_off')
            assert run(text,None,label+'_undefined') == baseline, 'default must be off'
            fast = run(text,1,label+'_on')
            assert baseline == fast, label + ': ordered sequence mismatch'
            if reference is None:
                reference = baseline
            assert reference == baseline, 'source/generated mismatch'
            print('PASS '+label+' full ordered affine attempts, acceptance, markers and counters')
        text = harness(draw,frame,header)
        wrong = text.replace('vx[0] = edge->sx2; vy[0] = edge->sy2;',
                             'vx[0] = edge->sx1; vy[0] = edge->sy1;')
        pixel = text.replace('vx[0] = edge->sx2; vy[0] = edge->sy2;',
                             'vx[0] = edge->sx2 + 65536; vy[0] = edge->sy2;')
        assert wrong != text and pixel != text
        for label, broken in [('wrong_endpoint',wrong),('offset_1px',pixel)]:
            result = run(broken,1,label)
            assert result != reference, 'negative control escaped: '+label
            first = next(i for i,(a,b) in enumerate(zip(reference,result)) if a!=b)
            print('PASS negative control '+label+': first differing byte '+str(first))
    print('PASS generators checked in memory; no generated file or firmware build written')


if __name__ == '__main__':
    main()
