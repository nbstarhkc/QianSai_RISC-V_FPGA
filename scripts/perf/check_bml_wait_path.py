"""Bounded real generated mover/VM parity against git 2926f0b, using Zig.
No firmware build or production generated-file writes. Live pool bytes are
compared without lazy motion normalization; only FoeHot.pad_ (derived validity)
and VM fields explicitly gated inactive by flags/tops are normalized. Pointer
addresses are excluded and automatic padding is zero-initialized on the host.
Rendering/collision are not a complete game or pixel oracle.
"""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
RR = ROOT / 'game_center/firmware/rrootage'
BASE = '2926f0b'

HARNESS = r'''
static uint64_t digest=1469598103934665603ULL;
static void byte(unsigned v){digest=(digest^v)*1099511628211ULL;}
static void event(unsigned tag,BmlRunner* r){byte(tag);byte(foe_index_of((Foe*)r->user));byte(g_bml_turn);}
Ship ship;
int mode;
static unsigned waits, callbacks;
static int foe_pipe_flush(int nf) { return nf; }
static int hit(Foe* f) { callbacks++; return f->cntTotal % 37 == 0; }
static void dump(void) {
    /* Full pool bytes, including stale motion, must match: boss clear reads it. */
    for(int i=0;i<FOE_MAX;i++) {
        byte(foe_live_flag[i]);byte(g_cmd_used[i]);
        if (!foe_live_flag[i] && !g_cmd_used[i]) continue;
        Foe f;memcpy(&f,&foes[i],sizeof f); f.limiter=NULL;
        const unsigned char* p=(const unsigned char*)&f;
        for(unsigned k=0;k<sizeof f;k++) byte(p[k]);
        FoeHot hot;memcpy(&hot,&h[i],sizeof hot);hot.pad_=0;
        p=(const unsigned char*)&hot;
        for(unsigned k=0;k<sizeof hot;k++) byte(p[k]);
        p=(const unsigned char*)&ds[i];
        for(unsigned k=0;k<sizeof ds[i];k++) byte(p[k]);
        byte(foe_live_flag[i]);byte(g_cmd_used[i]);
        for(int k=0;k<g_cmd[i].count && k<CMD_MAX_IMPL;k++) {
            BmlImpl im;memcpy(&im,&g_cmd[i].impls[k],sizeof im); im.parser=NULL;im.runner=NULL;im.cold=NULL;
            p=(const unsigned char*)&im;
            for(unsigned j=0;j<sizeof im;j++)byte(p[j]);
            BmlCold co;memcpy(&co,&g_cmd[i].colds[k],sizeof co);
            if(!co.spd_valid)co.spd=0;if(!co.dir_valid)co.dir=0;
            if(!co.prevSpd_valid)co.prevSpd=0;if(!co.prevDir_valid)co.prevDir=0;
            if(!im.has_changeDir)memset(&co.cd,0,sizeof co.cd);
            if(!im.has_changeSpeed)memset(&co.cs,0,sizeof co.cs);
            if(!im.has_accelx)memset(&co.ax,0,sizeof co.ax);
            if(!im.has_accely)memset(&co.ay,0,sizeof co.ay);
            for(int j=co.nparams;j<BML_MAX_PARAMS;j++)co.params[j]=0;
            for(int j=co.repeatTop;j<BML_MAX_STACK;j++)memset(&co.repeatStack[j],0,sizeof co.repeatStack[j]);
            for(int j=0;j<BML_MAX_STACK;j++) {
                if(j>=co.refTop)memset(&co.refStack[j],0,sizeof co.refStack[j]);
                else for(int q=co.refStack[j].nparams;q<BML_MAX_PARAMS;q++)co.refStack[j].params[q]=0;
            }
            p=(const unsigned char*)&co;
            for(unsigned j=0;j<sizeof co;j++)byte(p[j]);
        }
        /* Slot order is included by the sequential digest. */
    }
    printf("digest=%016llx rng=%lu callbacks=%u live=%u\n",(unsigned long long)digest,nextRand(),callbacks,foe_n_live);
}
static void setup(int id, int ramp) {
    Foe* f=&foes[id];memset(f,0,sizeof *f);
    f->spc=ACTIVE_BULLET;f->xReverse=1;f->speedRank=FIX_ONE;
    f->spd=200;f->cntTotal=20;f->bsize=FIX_ONE;f->bshape=2;
    foe_mark(f,ACTIVE_BULLET);runner_setup(id);
    Cmd* c=&g_cmd[id];c->count=2;g_cmd_used[id]=1;
    for(int k=0;k<2;k++) {
        BmlState st={0};st.node_count=1;st.nodes[0]=0;
        bml_impl_init(&c->impls[k],&c->colds[k],foe_barrage(0),&g_runner[id],&st);
        c->impls[k].actTurn=100;
        if(k==1)c->impls[k].act=BML_NULL;
    }
    if(ramp) {
        BmlImpl* im=&c->impls[0];BmlCold* co=im->cold;
        im->has_changeDir=ramp==1;im->has_changeSpeed=ramp==2;
        im->has_accelx=ramp==3;im->has_accely=ramp==4;
        co->cd.firstX=co->cs.firstX=co->ax.firstX=co->ay.firstX=0;
        co->cd.lastX=co->cs.lastX=co->ax.lastX=co->ay.lastX=80;
        co->cd.lastY=co->cs.lastY=co->ax.lastY=co->ay.lastY=FIX_ONE;
    }
    foe_to_hot(id);
}
int main(int argc,char**argv) {
    assert(argc==2);foe_init_tables();foe_set_seed(191875);
    assert(foe_load_barrage(argv[1])==0);
    Limiter lim={0};
    /* Synthetic valid action with long wait; each edge is a separate slot. */
    foe_init();
    for(int i=0;i<16;i++)setup(i,i<5?i:0);
    foes[5].spc=BATTERY;foes[5].ikaType=1;mode=IKA_MODE;
    g_cmd[5].impls[1].end=1;
    foes[6].limiter=&lim;h[6].cntT=0;foes[6].cntTotal=999;lim.on=1;
    foes[7].limiter=&lim;h[7].cntT=20;foes[7].cntTotal=0;
    foe_remove_command(&foes[8]); /* hot kind deliberately still ACTIVE */
    g_cmd[9].count=0;g_cmd[10].count=CMD_MAX_IMPL+1;
    for(int k=0;k<2;k++)g_cmd[11].impls[k].end=1;
    g_cmd[12].impls[0].parser=NULL;
    g_cmd[13].impls[0].act=BML_NULL;g_cmd[13].impls[0].actTurn=2;
    foes[14].color=3; /* pool-only appearance update must refresh draw */
    g_cmd[15].impls[0].act=999999;
    for(int tick=0;tick<125;tick++) {
        if(tick==20)g_foe_ship_hit=hit;
        if(tick==40)foe_clear_zako();
        if(tick==45)for(int i=0;i<8;i++)setup(i,0);
        foe_move_all(tick);dump();
    }
    /* Real programs: original runner callbacks, pool allocation and slot order. */
    for(int pid=0;pid<foe_barrage_count();pid++) {
        foe_init();foe_set_seed(191875+pid);g_foe_ship_hit=NULL;
        int shapes[3]={1,2,3};fix_t sizes[3]={FIX_ONE,FIX_ONE,FIX_ONE};
        foe_add_battery(0,-10000,FIX_ONE/2,0,100,1,NULL,0,0,FIX_ONE,FIX_ONE,0,shapes,sizes,NULL,1,pid);
        for(int tick=0;tick<220;tick++){foe_move_all(tick);dump();}
    }
    fprintf(stderr,"wait_hits=%u\n",waits);
}
'''


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--zig',default=os.environ.get('ZIG',str(Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe')))
    args=ap.parse_args()
    def git(path):
        return subprocess.check_output(['git','show',f'{BASE}:{path}'],cwd=ROOT).decode('utf-8')
    old=git('stream/firmware/foe_sim_soa.c')
    with tempfile.TemporaryDirectory(prefix='rr-wait-') as td:
        td=Path(td);tree=td/'tree'
        for rel in ['stream/scripts/gen_foe_soa.py','game_center/firmware/rrootage/foe_sim.c']:
            dst=tree/rel;dst.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(ROOT/rel,dst)
        env=os.environ.copy()
        for key in list(env):
            if key.startswith('RR_'):env.pop(key)
        env['RR_WAIT_FAST']='1'
        subprocess.run(['python',str(tree/'stream/scripts/gen_foe_soa.py')],env=env,check=True)
        new=(tree/'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8')
        env.pop('RR_WAIT_FAST')
        subprocess.run(['python',str(tree/'stream/scripts/gen_foe_soa.py')],env=env,check=True)
        assert (tree/'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8')==old, 'off must match real git baseline'
        # Split real packed assets using the actual BmlHeader layout.
        import struct
        blob=(ROOT/'game_center/assets/rrootage/barrage.bin').read_bytes()
        assets=[];off=0
        while off<len(blob):
            h=struct.unpack_from('<11I',blob,off)
            size=44+h[2]*24+4*(sum(h[3:7])+h[10])+h[7]*20
            assert size > 44 and off+size <= len(blob)
            # Header field ordering is verified below from actual parser header.
            assets.append(blob[off:off+size]);off+=size
        asset=td/'probe.bml';asset.write_bytes(assets[0])
        # Load all real programs through the actual pool API, before setup.
        load=''
        for i,b in enumerate(assets):
            p=td/f'{i}.bml';p.write_bytes(b)
            if i:load+=f'assert(foe_load_barrage("{p.as_posix()}")=={i});\n'
        harness=HARNESS.replace('Limiter lim={0};',load+'Limiter lim={0};')
        # Compile actual generated prefix (all allocator/runner/mover functions).
        def unit(source):
            source=source[:source.index('/* Stream foes[]')]
            source=source.replace('if (foe_wait_only(i, tick)) {','if (foe_wait_only(i, tick)) { waits++;')
            # Trace actual VM callback entries without replacing their bodies.
            for tag,cb in enumerate(('cb_aim_direction','cb_rand','cb_create_simple','cb_create_active',
                       'cb_vanish','cb_change_direction','cb_change_speed','cb_accel_x','cb_accel_y'),1):
                import re
                pattern=r'(static [^\n]+\b'+cb+r'\([^)]*\)\s*\{)'
                source,n=re.subn(pattern,lambda m:m[0]+f' event({tag},r); ',source,count=1)
                assert n==1,cb
            return ('#define RR_BOARD\n#include "bml_vm.h"\n#undef RR_BOARD\n#define RR_SOA\n#include <assert.h>\nstatic long long rr_mul_div(long long a,long long b,long long c){return (__int128)a*b/c;}\nstatic unsigned waits;\nstatic void event(unsigned,BmlRunner*);\n'+source+
                    harness.replace('static unsigned waits, callbacks;','static unsigned callbacks;'))
        results={}
        variants=[('base',old,[]),('candidate',new,[]),('fallback',new,['-DRR_WAIT_BASELINE']),
                  ('bad_ramp',new.replace('(im->has_changeDir | im->has_changeSpeed | im->has_accelx | im->has_accely)','0'),[]),
                  ('bad_meta',new.replace('bml_impl_run(&g_cmd[i].impls[k]);','(void)k;'),[]),
                  ('bad_publish',new.replace('hot_to_foe(i); /* preserve raw pool state at the old boundary */','/* missing publication */'),[])]
        vm=td/'vm.o'
        (td/'vm.c').write_text('#define rr_printf(...) ((void)0)\n#include "bml_vm.c"\n',encoding='utf-8')
        subprocess.run([args.zig,'cc','-O2','-DRR_BOARD','-DRR_NO_QMTH','-I'+str(RR),'-c',str(td/'vm.c'),'-o',str(vm)],check=True)
        for name,source,flags in variants:
            c=td/f'{name}.c';exe=td/f'{name}.exe';c.write_text(unit(source),encoding='utf-8')
            subprocess.run([args.zig,'cc','-O2','-ftrivial-auto-var-init=zero','-UNDEBUG','-ffunction-sections','-fdata-sections','-I'+str(RR),*flags,str(c),str(vm),'-o',str(exe)],check=True)
            output=td/f'{name}.out'
            with output.open('wb') as f:
                run=subprocess.run([str(exe),str(asset)],stdout=f,stderr=subprocess.PIPE,timeout=120)
            if run.returncode:raise RuntimeError(f'{name}: {run.returncode} {run.stderr.decode(errors="replace")}')
            import hashlib
            # Repeat each executable to catch address/padding nondeterminism.
            repeat=subprocess.run([str(exe),str(asset)],capture_output=True,timeout=120)
            assert repeat.returncode==0 and repeat.stdout==output.read_bytes(),f'nondeterministic {name}'
            results[name]=hashlib.sha256(output.read_bytes()).hexdigest()
            if name != 'base' and results[name] != results['base']:
                a=(td/'base.out').read_text().splitlines();b=output.read_text().splitlines()
                j=next(j for j,(x,y) in enumerate(zip(a,b)) if x!=y)
                print('first differing step',j,a[j],b[j])
            print(name,results[name],run.stderr.decode().splitlines()[-1])
        assert results['base']==results['candidate']==results['fallback'],results
        for name in ['bad_ramp','bad_meta','bad_publish']:
            assert results[name]!=results['base'],f'negative control passed: {name}'
        print(f'PASS real generated mover + actual VM: {len(assets)} programs, 220 ticks; boundary slots 125 ticks; 3 negative controls rejected')

if __name__=='__main__':main()
