"""编译实际旧/新渲染函数，核验标题、翼板、自机和矩形提交及采样差异。"""
from pathlib import Path
import importlib.util
import subprocess
import tempfile
import re

ROOT = Path(__file__).resolve().parents[2]
GIT = 'D:/Download/Git/cmd/git.exe'
ZIG = Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'
spec = importlib.util.spec_from_file_location('wing', ROOT/'scripts/perf/check_wing_pipeline.py')
wing = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wing)

def fun(s, name):
    m = re.search(r'^(?:static )?(?:inline )?(?:void|int|float|int32_t) '+name+r'\(', s, re.M)
    assert m, name
    a=s.index('{',m.start()); b=a+1; n=1
    while n:
        n+=(s[b]=='{')-(s[b]=='}');b+=1
    return s[m.start():b]

def main():
    path='game_center/firmware/rrootage/draw2_sim.c'
    old=subprocess.check_output([GIT,'show','7a68f14:'+path],cwd=ROOT).decode('utf-8')
    new=(ROOT/path).read_text(encoding='utf-8')
    pre=wing.PRE.replace('int cmds,cmds_affine;', 'int cmds,cmds_affine,cmds_rect;')+'''
#define D2_PX 38.6274f
#define D2_PX_FIX ((int32_t)(D2_PX*65536.0f))
#define D2_F2FIX(v) ((uint32_t)(int32_t)((v)*65536.0f))
static int g_b_det,g_b_clip,g_b_nan,g_b_big,g_n_sq,g_inv_dpx=1697;
static D2Cell cell={4096,64,19,32,9};
static const D2Cell *g_tri_c=&cell;
static const D2Cell *d2_cell(const char* n){(void)n;return &cell;}
static void push_cmd(uint32_t* d){(void)d;}
#define BL2_SOLID 1
static inline float d2_fabsf(float x){return x<0?-x:x;}
static inline int d2_floorf_i(float x){int i=(int)x;return i-(x<i);}
static inline int d2_ceilf_i(float x){int i=(int)x;return i+(x>i);}
'''
    code=pre+fun(old,'emit_cell')+'\n'+fun(old,'d2_title_logo').replace('d2_title_logo','old_title')+'\n'+fun(new,'d2_title_logo').replace('d2_title_logo','new_title')
    for name in ['w2sx','w2sy']:
        code+='\n'+fun(old,name)
    for name in ['w2s_ratio_q16','w2sx_q16','w2sy_q16','emit_tri_i']:
        code+='\n'+fun(new,name)
    code+='\n'+fun(old,'d2_square_f').replace('d2_square_f','old_square')+'\n'+fun(new,'d2_square_q').replace('d2_square_q','new_square')
    code+=r'''
static uint32_t seed=20261023;
static uint32_t rnd(void){seed=seed*1664525u+1013904223u;return seed;}
static int sample(const int32_t *d,int x,int y){
 if(!d[0])return -1;
 int bx=(d[2]%2560)/4,by=d[2]/2560;
 if(x<bx || y<by || x>=bx+d[3] || y>=by+d[4])return -1;
 int u=(int)(((int64_t)d[10]+(int64_t)d[6]*(x-bx)+(int64_t)d[7]*(y-by))>>16);
 int v=(int)(((int64_t)d[11]+(int64_t)d[8]*(x-bx)+(int64_t)d[9]*(y-by))>>16);
 return u<0||u>=d[12]||v<0||v>=d[13]?-1:v*d[12]+u;
}
int main(void){
 int32_t ref[20];long mism=0,total=0;int maxmat=0;
 /* 实际标题位置与缩放动画位置；真实矩阵经像素中心采样。 */
 for(int k=0;k<101;k++){
  int dx=k?40+k:120,dy=k?20+k%40:36;
  memset(captured,0,sizeof(captured));old_title(350,78,350+dx,78+dy);memcpy(ref,captured,sizeof(ref));
  memset(captured,0,sizeof(captured));new_title(350,78,350+dx,78+dy);
  for(int j=6;j<=11;j++){int z=abs(ref[j]-captured[j]);if(z>maxmat)maxmat=z;}
  for(int y=40;y<180;y++)for(int x=300;x<510;x++){int a=sample(ref,x,y),b=sample(captured,x,y);mism+=a!=b;total++;}
 }
 printf("title real functions: 101 rectangles, sample differences %ld/%ld maxQ16=%d\n",mism,total,maxmat);
 if(mism>total/100 || maxmat>8)return 1;
 /* 全角度自机phase等价。 */
 for(int d=0;d<65536;d++)if(((int)(((float)d/256.0f)/11.25f))%4!=(d/2880)%4)return 2;
 puts("PASS ship phase: 65536 states exact");
 int maxdiff=0,nonempty=0; long wm=0,wt=0;
 cell.w=cell.h=64;cell.ax=cell.ay=0;
 for(int k=0;k<10000;k++){
  int32_t x=(int32_t)(rnd()%262145)-131072,y=(int32_t)(rnd()%262145)-131072;
  int32_t z=(int32_t)(rnd()%65537)-32768,w=6554+rnd()%131073;
  memset(captured,0,sizeof(captured));old_square(x/65536.0f,y/65536.0f,z/65536.0f,(x+w)/65536.0f,y/65536.0f,z/65536.0f,(x+w)/65536.0f,(y+w)/65536.0f,z/65536.0f,x/65536.0f,(y+w)/65536.0f,z/65536.0f);memcpy(ref,captured,sizeof(ref));
  memset(captured,0,sizeof(captured));new_square(x,y,z,x+w,y,z,x+w,y+w,z,x,y+w,z);
  if(!ref[0]||!captured[0])return 3;nonempty++;
  for(int j=6;j<=9;j++){int e=abs(ref[j]-captured[j]);if(e>maxdiff)maxdiff=e;}
  int bx=(ref[2]%2560)/4,by=ref[2]/2560;
  for(int py=by;py<by+ref[4];py++)for(int px=bx;px<bx+ref[3];px++){wm+=sample(ref,px,py)!=sample(captured,px,py);wt++;}
 }
 printf("PASS wings real projection+triangle: %d submitted, max inverse Q16 difference=%d\n",nonempty,maxdiff);
 printf("wing nearest texel differences %ld/%ld\n",wm,wt);
 if(wm>wt/20)return 4;
 return 0;
}
'''
    with tempfile.TemporaryDirectory(prefix='rr_remaining_') as tmp:
        c=Path(tmp)/'check.c';exe=Path(tmp)/'check.exe';c.write_text(code,encoding='utf-8')
        subprocess.run([str(ZIG),'cc','-O2','-std=c11',str(c),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)

if __name__=='__main__':main()
