"""真实player_destroy与PERF缩放函数旧新对拍。"""
from pathlib import Path
import subprocess
import tempfile
import importlib.util
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('remaining',ROOT/'scripts/perf/check_remaining_integer.py')
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)

def main():
    p='game_center/firmware/rrootage/player_sim.c'
    old=subprocess.check_output([m.GIT,'show','7a68f14:'+p],cwd=ROOT).decode('utf-8')
    new=(ROOT/p).read_text(encoding='utf-8')
    gf='stream/scripts/gen_foe_soa.py'
    go=subprocess.check_output([m.GIT,'show','7a68f14:'+gf],cwd=ROOT).decode('utf-8')
    gn=(ROOT/gf).read_text(encoding='utf-8')
    code=r'''
#define RR_BOARD 1
#define RR_HOST_TEST 1
#include "player_sim.h"
#include "rr_wide.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
Ship ship;int bonusScore,bomb,bombUsed,shipUsed,lives,gameOver;
#define GRZ_WIDTH_ 5000
static fix_t fx,fy;
static void frag_add_ship(fix_t x,fix_t y){fx=x;fy=y;}
void foe_clear_zako(void){}
'''+m.fun(new,'player_reset_state')+'\n'+m.fun(old,'player_destroy').replace('player_destroy','old_destroy')+'\n'+m.fun(new,'player_destroy').replace('player_destroy','new_destroy')
    code+=r'''
typedef struct{int w,h;unsigned addr;float nominal;int inv_nom;} D2Cell;
static D2Cell cell={16,16,4096,0.4f,163839};
static const D2Cell* sp_cell(int t,int c){(void)t;(void)c;return &cell;}
'''+m.fun(go,'sp_scale_fix').replace('sp_scale_fix','old_scale')+'\n'+m.fun(gn,'sp_scale_fix').replace('sp_scale_fix','new_scale')
    boss=(ROOT/'game_center/firmware/rrootage/boss_sim.c').read_text(encoding='utf-8')
    bf=boss[boss.index('static int64_t boss_frag_origin'):]
    bf=bf[:bf.index('\n}\n')+3]
    code+='\n'+bf
    code+=r'''
int main(void){
 for(int v=-200000;v<=200000;v++)if(boss_frag_origin(v)!=(int64_t)(v*(float)FIELD_SCREEN_RATIO))return 5;
 puts("PASS boss debris origin: 400001 integer-emulated binary32 products exact");
 int maxq=0,ns=0,mi=0,ms=0;
 for(int x=-200000;x<=200000;x+=17){
  Ship ref;int a[3],b[3];int64_t ox,oy;
  memset(&ship,0,sizeof(ship));ship.x=x;ship.y=-x/2;lives=2;shipUsed=gameOver=0;
  old_destroy();ref=ship;ox=fx;oy=fy;a[0]=lives;a[1]=shipUsed;a[2]=gameOver;
  memset(&ship,0,sizeof(ship));ship.x=x;ship.y=-x/2;lives=2;shipUsed=gameOver=0;
  new_destroy();b[0]=lives;b[1]=shipUsed;b[2]=gameOver;
  if(memcmp(&ref,&ship,sizeof(ship))||memcmp(a,b,sizeof(a)))return 1;
  int64_t dx=llabs(ox-fx),dy=llabs(oy-fy);if(dx>maxq)maxq=dx;if(dy>maxq)maxq=dy;ns++;
 }
 printf("PASS player_destroy real functions: %d cases, state exact, max Q48 coordinate delta=%d\n",ns,maxq);
 if(maxq>1)return 2;
 for(int sz=100;sz<=800;sz++){
  int a,b,c,d;int ra=old_scale(sz/1000.0f,0,0,&a,&b),rb=new_scale(sz,0,0,&c,&d);
  if(ra!=rb)return 3;if(ra!=1)continue;
  if(abs(a-c)>ms)ms=abs(a-c);if(abs(b-d)>mi)mi=abs(b-d);
 }
 printf("PASS PERF actual scale: 701 sizes, max scale Q16 delta=%d inverse delta=%d\n",ms,mi);
 return ms>2||mi>64;
}
'''
    with tempfile.TemporaryDirectory(prefix='rr_player_perf_') as tmp:
        c=Path(tmp)/'check.c';exe=Path(tmp)/'check.exe';c.write_text(code,encoding='utf-8')
        subprocess.run([str(m.ZIG),'cc','-O2','-std=c11','-I'+str(ROOT/'game_center/firmware/rrootage'),str(c),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
if __name__=='__main__':main()
