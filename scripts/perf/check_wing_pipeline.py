"""编译源代码及生成代码的真实翼板函数，对拍提交参数并检查端点缓存。"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ZIG = Path.home() / 'tool/zig-windows-x86_64-0.13.0/zig.exe'


def function(text, name):
    start = text.index('static void ' + name + '(')
    brace = text.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]


PRE = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef struct { uint32_t addr; int w,h,ax,ay; } D2Cell;
#define FB_STRIDE 2560
#define FB_W 640
#define FB_H 480
#define AF_ADD 1
#define RR_LEGACY_LINEMATH 1
static int g_cli0=0,g_cli1=640,g_n_ec,g_cmds;
static uint32_t g_fb;
static struct { int cmds,cmds_affine; long px_bbox; } d2_stats;
static int32_t captured[20];
static int mul16(int32_t a,int32_t b){return (int32_t)(((int64_t)a*b)>>16);}
static int rr_submit_affine(uint32_t src,uint32_t dst,uint32_t w,uint32_t h,uint32_t stride,
 int32_t ia,int32_t ib,int32_t ic,int32_t id,int32_t u,int32_t v,uint32_t tw,uint32_t th,uint32_t tint,uint32_t add){
 int32_t q[]={1,(int32_t)src,(int32_t)dst,(int32_t)w,(int32_t)h,(int32_t)stride,ia,ib,ic,id,u,v,(int32_t)tw,(int32_t)th,(int32_t)tint,(int32_t)add};
 memcpy(captured,q,sizeof(q));return 1;
}
static int rr_submit_affine_xy(uint32_t src,int x,int y,uint32_t w,uint32_t h,
 int32_t ia,int32_t ib,int32_t ic,int32_t id,int32_t u,int32_t v,uint32_t tw,uint32_t th,uint32_t tint,uint32_t add){
 return rr_submit_affine(src,g_fb+y*FB_STRIDE+x*4,w,h,FB_STRIDE,ia,ib,ic,id,u,v,tw,th,tint,add);
}
'''
POST = r'''
static uint32_t seed=20261023;
static uint32_t rng(void){seed=seed*1664525u+1013904223u;return seed;}
int main(void){
 D2Cell c={4096,64,64,0,0}; int32_t ref[20];int nonempty=0;
 for(int i=0;i<100002;i++){
  int32_t a,b,d,e;
  if(i==0){a=e=65536;b=d=0;}
  else if(i==1){a=49152;b=65536;d=-32768;e=81920;}
  else {a=(int32_t)(rng()%262145)-131072;b=(int32_t)(rng()%262145)-131072;d=(int32_t)(rng()%262145)-131072;e=(int32_t)(rng()%262145)-131072;}
  memset(captured,0,sizeof(captured));source_tri(&c,320<<16,240<<16,a,d,b,e,64);memcpy(ref,captured,sizeof(ref));
  memset(captured,0,sizeof(captured));generated_tri(&c,320<<16,240<<16,a,d,b,e,64);
  if(memcmp(ref,captured,sizeof(ref))){printf("FAIL descriptor %d\n",i);return 1;}
  if(i<2 && !captured[0]){printf("FAIL known nondegenerate %d\n",i);return 1;}
  nonempty+=captured[0]!=0;
 }
 printf("PASS triangle descriptors: 100002 cases, submitted=%d\n",nonempty);
 return 0;
}
'''


def main():
    src = (ROOT/'game_center/firmware/rrootage/draw2_sim.c').read_text(encoding='utf-8')
    gen = (ROOT/'stream/firmware/draw2_sim_soa.c').read_text(encoding='utf-8')
    boss = (ROOT/'game_center/firmware/rrootage/boss_sim.c').read_text(encoding='utf-8')
    # 执行实际端点循环中的整数赋值，使用非零初值避免清零掩盖漏填。
    block = boss[boss.index('        for (m = 0; m < bn; m++) {'):]
    block = block[:block.index('\n        }')]
    assignments = '\n'.join(line for line in block.splitlines() if '->qfex[' in line)
    assert len(assignments.splitlines()) == 6, '端点整数镜像必须完整填写左右三轴'
    endpoint = r'''
struct Tree {int64_t ex[8],ey[8],ez[8];int32_t qfex[8][3];};
static void check_endpoints(void){
 struct Tree l,r;struct Tree *left=&l,*right=&r;memset(&l,0x5a,sizeof(l));memset(&r,0xa5,sizeof(r));
 for(int k=0;k<10000;k++){
  for(int m=0;m<8;m++){l.ex[m]=((int64_t)(int32_t)rng())*32768;l.ey[m]=-l.ex[m]/3;l.ez[m]=l.ex[m]/7;}
  for(int m=0;m<8;m++){
''' + assignments + r'''
  }
  for(int m=0;m<8;m++){
   int64_t values[]={l.ex[m],l.ey[m],l.ez[m]};
   for(int j=0;j<3;j++){int32_t q=(int32_t)(values[j]>>32);if(l.qfex[m][j]!=q || r.qfex[m][j]!=(j==0?-q:q)){puts("FAIL endpoint");exit(1);}}
  }
 }
 puts("PASS endpoint mirrors: 80000 endpoints, both sides");
}
'''
    text = PRE + function(src,'emit_tri_i').replace('emit_tri_i(', 'source_tri(',1) + '\n' + function(gen,'emit_tri_i').replace('emit_tri_i(', 'generated_tri(',1)
    post = POST.replace('int main(void){', endpoint + '\nint main(void){check_endpoints();')
    with tempfile.TemporaryDirectory(prefix='rr_wing_') as temp:
        c = Path(temp)/'wing.c'; exe=Path(temp)/'wing.exe'
        c.write_text(text+post,encoding='utf-8')
        subprocess.run([str(ZIG),'cc','-O2','-std=c11',str(c),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
        broken = function(gen,'emit_tri_i').replace('(int64_t)axf *','(int32_t)axf *').replace('(int64_t)bxf *','(int32_t)bxf *')
        negative = PRE + function(src,'emit_tri_i').replace('emit_tri_i(', 'source_tri(',1) + '\n' + broken.replace('emit_tri_i(', 'generated_tri(',1) + post
        c.write_text(negative,encoding='utf-8')
        subprocess.run([str(ZIG),'cc','-O2','-std=c11',str(c),'-o',str(exe)],check=True)
        result = subprocess.run([str(exe)],capture_output=True,text=True)
        assert result.returncode != 0 and 'FAIL descriptor 0' in result.stdout, result.stdout
        print('PASS negative control: old 32-bit determinant rejected at identity matrix')

if __name__ == '__main__':
    main()
