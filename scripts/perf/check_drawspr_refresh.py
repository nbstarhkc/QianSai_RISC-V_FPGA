"""Extract real current/isolated-candidate DrawSpr code; no firmware build or board IO.

Uses git 39ea537 as the fixed actual old implementation. Only the two DrawSpr
motion generator replacements are transplanted into a temporary copy of that
revision, isolating concurrent allocator edits. No actual generated C is written.
Motion trigonometry and live-list bookkeeping are deterministic test doubles;
this is a publication/synchronization test, not a full game/renderer oracle.
"""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ZIG = Path.home() / 'tool/zig-windows-x86_64-0.13.0/zig.exe'
GENERATED = ROOT / 'stream/firmware/foe_sim_soa.c'
GENERATOR = ROOT / 'stream/scripts/gen_foe_soa.py'
SOURCE = ROOT / 'game_center/firmware/rrootage/foe_sim.c'


def function(text, name):
    match = re.search(r'^(?:static inline |static )?(?:void|int|Foe\*)\s*' + name + r'\([^;]*?\)\s*\{', text, re.M)
    if not match:
        raise AssertionError('missing function: ' + name)
    # Ignore comment/string braces when finding the end of the real function.
    tokens = re.finditer(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|[{}]', text[match.end()-1:], re.S)
    depth = 0
    for token in tokens:
        if token[0] == '{':
            depth += 1
        elif token[0] == '}':
            depth -= 1
            if depth == 0:
                return text[match.start():match.end()-1+token.end()]
    raise AssertionError('unclosed function: ' + name)


def motion(text):
    start = text.index('        h[i].cnt++;')
    return text[start:text.index('\n        { uint32_t t_ms', start)]


def once(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new, 1)


def main():
    baseline = GENERATED.read_bytes()
    def git_file(relative):
        return subprocess.check_output(['git', 'show', '39ea537:' + relative], cwd=ROOT).decode('utf-8')
    old = git_file('stream/firmware/foe_sim_soa.c')
    assert 'refresh_draw_static' not in motion(old), 'baseline already refreshed; preserve an actual old generated C first'
    with tempfile.TemporaryDirectory(prefix='rr-drawspr-') as directory:
        tmp = Path(directory)
        for relative in ('stream/scripts/gen_foe_soa.py', 'game_center/firmware/rrootage/foe_sim.c'):
            target = tmp / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            content = git_file(relative)
            if relative.endswith('gen_foe_soa.py'):
                current = GENERATOR.read_text(encoding='utf-8')
                for begin, end in (("rep('''            int mx0", "rep('''            if (fe->speedRank"),
                                   ("rep('''            fe->mx = mx", "rep('''        if (fe->spc != BATTERY)")):
                    content = once(content, content[content.index(begin):content.index(end, content.index(begin))],
                                   current[current.index(begin):current.index(end, current.index(begin))])
                begin = "if _os.environ.get('RR_DRAW_STATIC_BASELINE'):"
                end = "if _os.environ.get('RR_CPU_DETAIL'):"
                content = once(content, end, current[current.index(begin):current.index(end)] + end)
            target.write_text(content, encoding='utf-8')
        env = os.environ.copy()
        env.pop('RR_CPU_DETAIL', None)
        env.pop('RR_NO_RREV', None)
        env.pop('RR_DRAW_STATIC_BASELINE', None)
        subprocess.run([sys.executable, str(tmp / 'stream/scripts/gen_foe_soa.py')], env=env, check=True)
        new = (tmp / 'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8')
        # No unnoticed source drift: the candidate differs only in this motion block.
        assert once(new, motion(new), motion(old)) == old, 'candidate differs outside the authorized motion block'
        env['RR_DRAW_STATIC_BASELINE'] = '1'
        subprocess.run([sys.executable, str(tmp / 'stream/scripts/gen_foe_soa.py')], env=env, check=True)
        assert (tmp / 'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8') == old
        print('PASS RR_DRAW_STATIC_BASELINE restores git 39ea537 generated C exactly')
        start = old.index('typedef struct {\n    int x,y,d,spd')
        types = old[start:old.index('void d2_shape_q', start)]
        names = ('foe_to_hot', 'hot_to_foe', 'foe_mark', 'foe_init', 'foe_get_next',
                 'foe_remove_forced', 'foe_sync_appearance', 'copy_spawn', 'perf_spawn_one')
        functions_old = '\n'.join(function(old, name) for name in names)
        functions_new = '\n'.join(function(new, name) for name in names)
        assert functions_old == functions_new, 'sync/spawn code unexpectedly changed'
        declarations = '''
Foe foes[FOE_MAX];
uint8_t foe_live_flag[FOE_MAX];
static uint8_t g_cmd_used[FOE_MAX];
static int foeIdx, foe_n_live, g_pa_act, g_pa_size_q8=102;
static short g_pa_vx[FOE_MAX], g_pa_vy[FOE_MAX];
'''
        a = old.index('static const short perf_dirv[64]')
        declarations += old[a:old.index(';', a)+1]
        helpers = '''
int foe_index_of(const Foe* f){ return (int)(f-foes); }
static void foe_live_push(int i){ (void)i; foe_n_live++; }
static void foe_live_drop(int i){ (void)i; foe_n_live--; }
'''
        wrappers = '\nstatic void step(int i){\n' + motion(old) + '\n}\n'
        candidate_wrapper = '\nstatic void step(int i){\n' + motion(new) + '\n}\n'
        symbols = ('foes h ds foe_live_flag g_cmd_used foeIdx foe_n_live g_pa_act g_pa_size_q8 '
                   'g_pa_vx g_pa_vy perf_dirv foe_index_of foe_live_push foe_live_drop step ' + ' '.join(names)).split()
        pattern = re.compile(r'\b(' + '|'.join(symbols) + r')\b')

        def reference(text):
            return pattern.sub(lambda m: 'ref_' + m[0], text)

        preamble = '''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "foe_sim.h"
static int mode, g_foe_pipe;
#define IKA_MODE 2
static int sctbl_get(int d){ return (d%1024)-512; }
int get_deg(int x,int y){ return ((unsigned)x*31u+(unsigned)y*17u)&1023u; }
'''
        tests = r'''
static const char* event;
static unsigned checks;
static void check(void){
 checks++;
 if(memcmp(ds,ref_ds,sizeof ds)||memcmp(h,ref_h,sizeof h)||
    memcmp(foes,ref_foes,sizeof foes)||memcmp(foe_live_flag,ref_foe_live_flag,sizeof foe_live_flag)||
    memcmp(g_cmd_used,ref_g_cmd_used,sizeof g_cmd_used)||foeIdx!=ref_foeIdx||foe_n_live!=ref_foe_n_live){
  fprintf(stderr,"FAIL event=%s check=%u\n",event,checks);exit(2);
 }
}
static void step_pair(int i){step(i);ref_step(i);check();}
static void reset(void){foe_init();ref_foe_init();check();}
static void spawn(int i,int kind,int color){
 Foe *f=&foes[i];memset(f,0,sizeof *f);
 f->x=100;f->y=-200;f->xReverse=1;f->speedRank=FIX_ONE;f->spd=333;
 f->color=color;f->bshape=5;f->bsize=(fix_t)26214*4294967296LL;
 f->morphBulletShape[0]=3;f->morphBulletShape[1]=1;f->morphBulletShape[2]=5;
 f->morphBulletSize[0]=(fix_t)19661*4294967296LL;
 f->morphBulletSize[1]=(fix_t)26214*4294967296LL;
 f->morphBulletSize[2]=(fix_t)23593*4294967296LL;
 ref_foes[i]=*f;g_cmd_used[i]=ref_g_cmd_used[i]=(kind==ACTIVE_BULLET);
 foe_mark(f,kind);ref_foe_mark(&ref_foes[i],kind);check();
}
int main(void){
 assert(sizeof(DrawSpr)==20);
 event="reset";reset();
 event="birth snapshot before movement";spawn(2,ACTIVE_BULLET,7);
 event="active/morph mark then appearance, draw before first movement";
 foes[2].shapeType=ref_foes[2].shapeType=0;
 foe_sync_appearance(&foes[2]);ref_foe_sync_appearance(&ref_foes[2]);check();
 assert(ds[2].shape==5 && h[2].bshape==3);
 event="first movement publishes changed appearance";step_pair(2);assert(ds[2].shape==3);
 event="stable ordinary command-free movement";for(int j=0;j<100;j++)step_pair(2);
 event="BML ends command on this step then authoritative sync";
 hot_to_foe(2);ref_hot_to_foe(2);
 foes[2].color=ref_foes[2].color=257;foes[2].bshape=ref_foes[2].bshape=2;
 g_cmd_used[2]=ref_g_cmd_used[2]=0;
 foe_to_hot(2);ref_foe_to_hot(2);check();step_pair(2);assert(ds[2].col==1);
 event="battery IKA flip then BML sync";spawn(3,BATTERY,0);step_pair(3);
 hot_to_foe(3);ref_hot_to_foe(3);foes[3].color^=1;ref_foes[3].color^=1;
 h[3].col=(unsigned char)foes[3].color;ref_h[3].col=(unsigned char)ref_foes[3].color;
 foe_to_hot(3);ref_foe_to_hot(3);check();step_pair(3);
 event="copy_spawn IKA final color before mark";mode=IKA_MODE;
 foes[2].ikaType=ref_foes[2].ikaType=0;
 copy_spawn(&foes[4],&foes[2],19,300,3);ref_copy_spawn(&ref_foes[4],&ref_foes[2],19,300,3);
 foe_mark(&foes[4],BULLET);ref_foe_mark(&ref_foes[4],BULLET);check();assert(ds[4].col==0);step_pair(4);
 event="no-parser morph fallback mark then type2 appearance";spawn(5,BULLET,2);
 foes[5].shapeType=ref_foes[5].shapeType=2;
 foe_sync_appearance(&foes[5]);ref_foe_sync_appearance(&ref_foes[5]);check();step_pair(5);
 event="counter truncation and multiple logic steps before drawing";
 h[2].cnt=ref_h[2].cnt=65534;for(int j=0;j<5;j++)step_pair(2);assert(ds[2].cnt==3);
 event="zero logic steps repeated draw snapshots";for(int j=0;j<10;j++)check();
 event="slot removal and reuse";foe_remove_forced(&foes[2]);ref_foe_remove_forced(&ref_foes[2]);check();spawn(2,BULLET,9);step_pair(2);
 event="reentry preserves stale ds but new spawn overwrites";reset();spawn(2,ACTIVE_BULLET,6);step_pair(2);
 event="PERF late authoritative sync after early mark";reset();g_pa_act=ref_g_pa_act=3;
 perf_spawn_one(0);ref_perf_spawn_one(0);check();
 int perfslot=foeIdx;step_pair(perfslot);
 event="pipe conservatively refreshes even when valid";g_foe_pipe=1;
 h[perfslot].pad_=ref_h[perfslot].pad_=1;
 h[perfslot].col=ref_h[perfslot].col=33;step_pair(perfslot);assert(ds[perfslot].col==33);g_foe_pipe=0;
 event="random synchronized trajectories";
 uint32_t rng=191875;
 for(int trial=0;trial<2000;trial++){
  reset();spawn(1,(trial%3),trial&255);
  for(int j=0;j<50;j++){
   if(j%7==0){
    hot_to_foe(1);ref_hot_to_foe(1);rng=rng*1664525u+1013904223u;
    Foe *f=&foes[1];f->color=(int)(rng&511);f->bshape=(rng>>9)&7;
    f->bsize=(fix_t)((rng>>12)&65535)*4294967296LL;
    f->spd=(int)(rng%2049)-1024;f->d=(rng>>5)&1023;f->vx=trial%37;f->vy=-(trial%17);
    f->speedRank=(trial%3==0)?0:(trial%3==1)?FIX_ONE:FIX_ONE/7;
    f->xReverse=(trial&1)?-1:1;ref_foes[1]=*f;
    foe_to_hot(1);ref_foe_to_hot(1);check();
   }
   step_pair(1);
  }
 }
 printf("PASS %u comparisons; publication/sync/spawn/PERF/pipe/cnt/random\n",checks);
 return 0;
}
'''
        shared_types = types.replace('static FoeHot h[FOE_MAX];', '').replace('static DrawSpr ds[FOE_MAX];', '')
        arrays = 'static FoeHot h[FOE_MAX]; static DrawSpr ds[FOE_MAX];\n'
        prefix = preamble + shared_types + reference(arrays + declarations + helpers + functions_old + wrappers)
        candidate = arrays + declarations + helpers + functions_new + candidate_wrapper
        variants = {'positive': candidate,
                    'late-condition': once(candidate, 'int refresh_draw_static = !h[i].pad_ || g_foe_pipe;', 'int refresh_draw_static;').replace('if (refresh_draw_static) {', 'refresh_draw_static = !h[i].pad_ || g_foe_pipe;\n            if (refresh_draw_static) {'),
                    'command-free-skip': once(candidate, 'if (refresh_draw_static) {', 'if (refresh_draw_static && g_cmd_used[i]) {'),
                    'early-appearance-publication': once(candidate, 'h[_i].col = (unsigned char)fe->color;', 'h[_i].col = (unsigned char)fe->color; ds[_i].shape=h[_i].bshape; ds[_i].sizeq=h[_i].sizeq; ds[_i].col=h[_i].col;'),
                    'missing-PERF-sync': once(candidate, '    foe_to_hot(idx);', '    /* deliberately omit final PERF sync */'),
                    'stale-reused-static': once(candidate, 'ds[_mi].sizeq=h[_mi].sizeq;', 'ds[_mi].sizeq=(h[_mi].col == 9 ? ds[_mi].sizeq : h[_mi].sizeq);').replace('ds[_mi].col=h[_mi].col;', 'ds[_mi].col=(h[_mi].col == 9 ? ds[_mi].col : h[_mi].col);')}
        for name, body in variants.items():
            c = tmp / (name + '.c')
            exe = tmp / (name + '.exe')
            c.write_text(prefix + body + tests, encoding='utf-8')
            subprocess.run([str(ZIG), 'cc', '-O2', '-UNDEBUG', '-DFOE_MAX=8',
                            '-I' + str(SOURCE.parent), str(c), '-o', str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            if name == 'positive':
                assert result.returncode == 0, result.stderr
                print(result.stdout.strip())
            else:
                assert result.returncode == 2 and 'FAIL event=' in result.stderr, (name, result.returncode, result.stderr)
                print('PASS negative control ' + name + ': ' + result.stderr.strip())
        assert GENERATED.read_bytes() == baseline, 'actual generated C was modified'
        print('PASS actual stream generated C unchanged; candidate generated only in temporary copy')


if __name__ == '__main__':
    main()
