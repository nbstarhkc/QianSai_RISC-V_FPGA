"""Real a6e17bf generated mover/VM parity for opt-in event sleep.
Reuses the bounded wait-path harness; no firmware build or generated tree writes.
Only unobservable deferred endTurn is materialized in the snapshot copy, never
in the executing scheduler. All pool bytes and effective VM state are hashed.
"""
from pathlib import Path
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import tempfile
from check_bml_wait_path import HARNESS

ROOT = Path(__file__).resolve().parents[2]
RR = ROOT / 'game_center/firmware/rrootage'
BASE = 'a6e17bf'


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--zig', default=os.environ.get('ZIG', str(Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe')))
    args = ap.parse_args()
    def git(path):
        return subprocess.check_output(['git', 'show', f'{BASE}:{path}'], cwd=ROOT).decode('utf-8')
    old = git('stream/firmware/foe_sim_soa.c')
    with tempfile.TemporaryDirectory(prefix='rr-event-') as tmp:
        td = Path(tmp)
        tree = td/'tree'
        for rel in ('stream/scripts/gen_foe_soa.py', 'game_center/firmware/rrootage/foe_sim.c'):
            dest = tree/rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT/rel, dest)
        env = {k:v for k,v in os.environ.items() if not k.startswith('RR_')}
        generator = tree/'stream/scripts/gen_foe_soa.py'
        subprocess.run(['python', str(generator)], env=env, check=True)
        assert (tree/'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8') == old, 'generation off differs from git'
        env['RR_EVENT_SLEEP'] = '1'
        subprocess.run(['python', str(generator)], env=env, check=True)
        new = (tree/'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8')
        assert 'foe_wait_only' not in new
        assets = []
        blob = (ROOT/'game_center/assets/rrootage/barrage.bin').read_bytes()
        off = 0
        while off < len(blob):
            h = struct.unpack_from('<11I', blob, off)
            size = 44+h[2]*24+4*(sum(h[3:7])+h[10])+h[7]*20
            assert size > 44 and off+size <= len(blob)
            assets.append(blob[off:off+size])
            off += size
        load = ''
        for i,b in enumerate(assets):
            path = td/f'{i}.bml'
            path.write_bytes(b)
            if i:
                load += f'assert(foe_load_barrage("{path.as_posix()}")=={i});\n'
        harness = HARNESS.replace('Limiter lim={0};', load+'Limiter lim={0};')
        # Observe the public command-liveness API every tick, including due ticks.
        harness = harness.replace('byte(foe_live_flag[i]);byte(g_cmd_used[i]);',
                                  'byte(foe_live_flag[i]);byte(g_cmd_used[i]);byte(foe_cmd_live(i));')
        # EndTurn is private sleep metadata; compare its effective value in a
        # snapshot, NOT by waking/mutating the actual candidate each frame.
        harness = harness.replace('im.parser=NULL;', '''
#ifdef EVENT_TEST
#ifndef RR_EVENT_SLEEP_BASELINE
            if(event_armed[i] && im.parser && !im.end) im.endTurn=event_last[i];
#endif
#endif
            im.parser=NULL;''')
        harness = harness.replace('if(tick==40)foe_clear_zako();', '''
        if(tick==30) { foe_remove_command(&foes[0]); setup(1,0); }
        if(tick==40)foe_clear_zako();''')
        # Early limiter pointer exists while off, switches on during waiting.
        harness = harness.replace('foes[7].limiter=&lim;', 'foes[4].limiter=&lim;h[4].cntT=0;\n    foes[7].limiter=&lim;')
        harness = harness.replace('for(int tick=0;tick<125;tick++) {', 'Limiter early={0};setup(16,0);foes[16].limiter=&early;h[16].cntT=0;\n    for(int tick=0;tick<125;tick++) {')
        harness = harness.replace('if(tick==20)g_foe_ship_hit=hit;', 'if(tick==4)early.on=1;\n        if(tick==2)lim.on=0; if(tick==4)lim.on=1;\n        if(tick==20)g_foe_ship_hit=hit;')
        # Add an uninterrupted sleep/due phase (the reused phase clears at 40).
        harness = harness.replace('/* Real programs:', '''
    foe_init();g_foe_ship_hit=NULL;
    for(int i=0;i<6;i++)setup(i,i<5?i:0);
    g_cmd[5].impls[1].actTurn=70;
    for(int tick=0;tick<150;tick++){foe_move_all(tick);dump();}
    /* Real programs:''')
        harness = harness.replace('fprintf(stderr,"wait_hits=%u\\n",waits);', 'fprintf(stderr,"wait_hits=%u vm_calls=%u\\n",waits,vmcalls);')
        harness = harness.replace('static unsigned waits, callbacks;', 'static unsigned callbacks;')
        def unit(source, candidate):
            source = source[:source.index('/* Stream foes[]')]
            source = source.replace('                event_last[i]=tick;', '                waits++; event_last[i]=tick;')
            source = source.replace('bml_impl_run(&c->impls[k]);', '(vmcalls++, bml_impl_run(&c->impls[k]));')
            for tag,cb in enumerate(('cb_aim_direction','cb_rand','cb_create_simple','cb_create_active',
                                    'cb_vanish','cb_change_direction','cb_change_speed','cb_accel_x','cb_accel_y'), 1):
                pattern = r'(static [^\n]+\b'+cb+r'\([^)]*\)\s*\{)'
                source,n = re.subn(pattern, lambda m:m[0]+f' event({tag},r); ', source, count=1)
                assert n == 1, cb
            return ('#define RR_BOARD\n#include "bml_vm.h"\n#undef RR_BOARD\n#define RR_SOA\n#include <assert.h>\n'
                    'static long long rr_mul_div(long long a,long long b,long long c){return (__int128)a*b/c;}\n'
                    'static unsigned waits,vmcalls;\nstatic void event(unsigned,BmlRunner*);\n'+
                    ('#define EVENT_TEST\n' if candidate else '')+source+harness)
        # Build the actual baseline VM, not a stub or local rewritten wait VM.
        vm_source = git('game_center/firmware/rrootage/bml_vm.c')
        assert vm_source == (RR/'bml_vm.c').read_text(encoding='utf-8')
        (td/'vm.c').write_text('#define rr_printf(...) ((void)0)\n'+vm_source, encoding='utf-8')
        vm = td/'vm.o'
        subprocess.run([args.zig,'cc','-O2','-DRR_BOARD','-DRR_NO_QMTH','-I'+str(RR),'-c',str(td/'vm.c'),'-o',str(vm)], check=True)
        variants = [('base',old,[]), ('candidate',new,[]), ('fallback',new,['-DRR_EVENT_SLEEP_BASELINE']),
                    ('bad_due',new.replace('tick<event_until[i]', 'tick<=event_until[i]'),[]),
                    ('bad_ramp',new.replace('(im->has_changeDir | im->has_changeSpeed | im->has_accelx | im->has_accely)', '0'),[]),
                    ('bad_publish',new.replace('hot_to_foe(i); /* retain the original raw pool publication */', '/* missing publication */'),[]),
                    ('bad_limiter',new.replace('h[i].cntT<8 || ', ''),[]),
                    ('bad_vanish',new.replace('        foe_event_wake(_mi);', ''),[]),
                    ('bad_reuse',new.replace('        foe_event_wake(_mi);', '').replace('    foe_event_wake(i);\n    Foe* fe=', '    Foe* fe='),[])]
        results = {}
        for name,source,flags in variants:
            c = td/f'{name}.c'
            exe = td/f'{name}.exe'
            c.write_text(unit(source, name!='base'), encoding='utf-8')
            subprocess.run([args.zig,'cc','-O2','-ftrivial-auto-var-init=zero','-UNDEBUG','-ffunction-sections','-fdata-sections','-I'+str(RR),*flags,str(c),str(vm),'-o',str(exe)], check=True)
            run = subprocess.run([str(exe),str(td/'0.bml')], capture_output=True, timeout=120)
            assert run.returncode == 0, (name,run.returncode,run.stderr.decode(errors='replace'))
            repeat = subprocess.run([str(exe),str(td/'0.bml')], capture_output=True, timeout=120)
            assert repeat.returncode == 0 and repeat.stdout == run.stdout, f'nondeterministic {name}'
            results[name] = hashlib.sha256(run.stdout).hexdigest()
            hits = int(re.search(rb'wait_hits=(\d+)',run.stderr)[1])
            calls = int(re.search(rb'vm_calls=(\d+)',run.stderr)[1])
            if name=='base': base_calls=calls
            if name=='candidate':
                assert hits>0, 'candidate never slept'
                assert calls<base_calls, 'sleep did not remove real VM calls'
            if name in ('base','fallback'): assert hits==0
            print(name,results[name],run.stderr.decode().splitlines()[-1])
        assert results['base']==results['candidate']==results['fallback'], results
        for name,_,_ in variants[3:]:
            assert results[name]!=results['base'], f'negative control escaped: {name}'
        print(f'PASS {len(assets)} real programs x 220 ticks + 275 boundary ticks; six negative controls rejected')

if __name__ == '__main__':
    main()
