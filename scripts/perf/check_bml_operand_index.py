"""Native Zig A/B for the opt-in BML fixed-child index; no firmware build.

Compiles temporary host probes including the real VM with board integer math
(QMTH disabled on host). Checks all real nodes/names, shared parent mutation,
reparse, unsupported/oversized fallback and deliberate index corruption.
VM events use real assets, bounded spawned VMs and deterministic mock runners;
this is NOT game/descriptor parity or a board performance measurement.
"""
from pathlib import Path
import argparse
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
RR = ROOT / 'game_center/firmware/rrootage'
HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
#define rr_printf(...) ((void)0)
static unsigned queries, eligible, commands[20];
#include "bml_vm.c"
static uint32_t scan(const BmlParser* p, uint32_t i, int name) {
    const BmlNode* n=&p->nodes[i];
    for(uint32_t k=0;k<n->childCount;k++) {
        uint32_t c=p->children[n->firstChild+k];
        if(p->nodes[c].name==name) return c;
    }
    return BML_NULL;
}
static unsigned checks, indexed, faults;
static void verify(BmlParser* p) {
    for(uint32_t i=0;i<p->hdr->nodeCount;i++) {
        indexed += !!(p->nodes[i]._r0 & 0x8000);
        for(int name=0;name<BML_N_nameSize;name++) {
            checks++;
            if(scan(p,i,name)!=bml_get_child(p,i,name)) faults++;
        }
    }
}
#define LIMIT 96
static BmlImpl ims[LIMIT]; static BmlCold cold[LIMIT];
static BmlRunner runners[LIMIT];
static fix_t dirs[LIMIT], speeds[LIMIT];
static BmlParser *active;
static unsigned used, rng, events, dropped;
static uint64_t hash;
static void mix(uint64_t x) {hash=(hash^x)*1099511628211ULL;}
static int id(BmlRunner* r){return (int)(r-runners);}
static fix_t dir(BmlRunner* r){return dirs[id(r)];}
static fix_t speed(BmlRunner* r){return speeds[id(r)];}
static fix_t aim(BmlRunner* r){(void)r;return 37*FIX_ONE;}
static fix_t def(BmlRunner* r){(void)r;return FIX_ONE;}
static fix_t rankv;
static fix_t rank(BmlRunner* r){(void)r;return rankv;}
static fix_t randomv(BmlRunner* r){(void)r;rng=rng*1664525u+1013904223u;mix(rng);return (fix_t)rng<<16;}
static int turn(BmlRunner* r){(void)r;return g_bml_turn;}
static void change_d(BmlRunner* r,fix_t v){dirs[id(r)]=v;events++;mix(1);mix(id(r));mix(v);}
static void change_s(BmlRunner* r,fix_t v){speeds[id(r)]=v;events++;mix(2);mix(id(r));mix(v);}
static void vanish(BmlRunner* r){events++;mix(3);mix(id(r));}
static void acc(BmlRunner* r,fix_t v){events++;mix(4);mix(id(r));mix(v);}
static void init(unsigned i,const BmlState* st,fix_t d,fix_t s){
    dirs[i]=d;speeds[i]=s;
    BmlRunner *r=&runners[i]; memset(r,0,sizeof(*r));
    r->get_bullet_direction=dir;r->get_aim_direction=aim;
    r->get_bullet_speed=speed;r->get_default_speed=def;r->get_rank=rank;
    r->get_rand=randomv;r->get_turn=turn;r->do_vanish=vanish;
    r->do_change_direction=change_d;r->do_change_speed=change_s;
    r->do_accel_x=acc;r->do_accel_y=acc;
    r->get_bullet_speed_x=speed;r->get_bullet_speed_y=speed;
    bml_impl_init(&ims[i],&cold[i],active,r,st);
}
static void simple(BmlRunner* r,fix_t d,fix_t s){events++;mix(5);mix(id(r));mix(d);mix(s);}
static void spawn(BmlRunner* r,const BmlState* st,fix_t d,fix_t s){
    simple(r,d,s);mix(6);mix(st->node_count);mix(st->nparams);
    for(int j=0;j<st->node_count;j++)mix(st->nodes[j]);
    for(int j=0;j<st->nparams;j++)mix(st->params[j]);
    if(used==LIMIT){dropped++;return;}
    unsigned i=used++;init(i,st,d,s);
    runners[i].create_simple_bullet=simple;runners[i].create_bullet=spawn;
}
static void run(BmlParser* p,unsigned seed) {
    active=p;used=0;rng=seed;events=dropped=0;queries=eligible=0;
    memset(commands,0,sizeof(commands));hash=1469598103934665603ULL;
    memset(cold,0,sizeof(cold));rankv=(seed%3)*FIX_ONE/2;
    for(unsigned j=0;j<p->hdr->topCount;j++) {
        BmlState st={0};st.node_count=1;st.nodes[0]=p->topActions[j];
        unsigned i=used++;init(i,&st,11*FIX_ONE,2*FIX_ONE);
        runners[i].create_simple_bullet=simple;runners[i].create_bullet=spawn;
    }
    for(g_bml_turn=0;g_bml_turn<600;g_bml_turn++) {
        unsigned end=used;
        for(unsigned i=0;i<end;i++) {
            bml_impl_run(&ims[i]);
            mix(i);mix(ims[i].act);mix(ims[i].actTurn);mix(ims[i].end);
            mix(ims[i].actIte);mix(cold[i].refTop);mix(cold[i].repeatTop);
            mix(cold[i].nparams);mix(cold[i].prevSpd);mix(cold[i].prevDir);
            for(int k=0;k<cold[i].nparams;k++)mix(cold[i].params[k]);
            for(int k=0;k<cold[i].repeatTop;k++){
                mix(cold[i].repeatStack[k].ite);mix(cold[i].repeatStack[k].end);
                mix(cold[i].repeatStack[k].act);
            }
        }
    }
    fprintf(stderr,"coverage queries=%u indexed_queries=%u fire=%u bullet=%u repeat=%u changeSpeed=%u wait=%u\n",
        queries,eligible,commands[BML_N_fire],commands[BML_N_bullet],commands[BML_N_repeat],commands[BML_N_changeSpeed],commands[BML_N_wait]);
    printf("events=%u dropped=%u rng=%u hash=%016llx\n",events,dropped,rng,(unsigned long long)hash);
}
static void fallback(void) {
    /* Valid eight-child action/fire and duplicate names: unsupported and
       oversized nodes must use the scan; repeat preserves first match. */
    unsigned char b[44+10*24+8*4]={0};BmlHeader* h=(BmlHeader*)b;
    h->magic=BMLB_MAGIC;h->version=1;h->nodeCount=10;h->childrenTotal=8;
    BmlNode* ns=(BmlNode*)(b+44);uint32_t* cs=(uint32_t*)(b+44+10*24);
    for(int i=0;i<10;i++){ns[i].parent=BML_NULL;ns[i].formulaRoot=BML_NO_FORMULA;}
    ns[0].name=BML_N_fire;ns[0].childCount=8;
    for(int i=0;i<8;i++){cs[i]=i+1;ns[i+1].name=BML_N_speed;}
    BmlParser p;assert(!bml_parse(&p,b,sizeof(b)));verify(&p);assert(!ns[0]._r0);
    ns[0].childCount=2;ns[0].name=BML_N_repeat;ns[1].name=ns[2].name=BML_N_times;
    assert(!bml_parse(&p,b,sizeof(b)));verify(&p);assert(bml_get_child(&p,0,BML_N_times)==1);
    ns[1].name=BML_N_wait;assert(!bml_parse(&p,b,sizeof(b)));verify(&p);
    assert(bml_get_child(&p,0,BML_N_times)==2);
}
int main(int argc,char** argv) {
    assert(argc>=2);FILE* f=fopen(argv[1],"rb");assert(f);
    unsigned char original[65536],b[65536];size_t len=fread(original,1,sizeof(original),f);fclose(f);
    fallback();
    for(unsigned off=0,pid=0;off<len;pid++) {
        BmlHeader* h=(BmlHeader*)(original+off);
        unsigned size=44+h->nodeCount*24+4*(h->childrenTotal+h->bulletRefNum+h->actionRefNum+h->fireRefNum+h->topCount)+h->formulaCount*20;
        assert(off+size<=len);
        memcpy(b,original+off,size);BmlParser p;assert(!bml_parse(&p,b,size));verify(&p);
        /* Shared parent mutation must not affect fixed-child queries. */
        for(unsigned i=0;i<h->nodeCount;i++)((BmlNode*)p.nodes)[i].parent=BML_NULL;
        verify(&p);assert(!bml_parse(&p,b,size));verify(&p);
        if(argc>2 && pid==2){
            for(unsigned i=0;i<h->nodeCount;i++)if(p.nodes[i].name==BML_N_fire){
                ((BmlNode*)p.nodes)[i]._r0 ^= 1u;verify(&p);break;
            }
            if(faults){fprintf(stderr,"EXPECTED index mismatch detected\n");return 23;}
            fprintf(stderr,"negative control NOT detected\n");return 24;
        }
        for(unsigned seed=1;seed<=3;seed++) {
            memcpy(b,original+off,size);assert(!bml_parse(&p,b,size));
            printf("program=%u seed=%u ",pid,seed);run(&p,seed);
        }
        off+=size;
    }
    fprintf(stderr,"checks=%u indexed_visits=%u faults=%u\n",checks,indexed,faults);
    return faults?1:0;
}
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--zig', default=os.environ.get('ZIG', str(Path.home() / 'tool/zig-windows-x86_64-0.13.0/zig.exe')))
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='bml-operand-') as td:
        td = Path(td)
        c = td / 'probe.c'
        # Instrument a TEMPORARY copy, never the production VM: count query
        # eligibility/command dispatch without adding board profiling overhead.
        vm = (RR / 'bml_vm.c').read_text(encoding='utf-8')
        vm = vm.replace('    const BmlNode* n = &p->nodes[node];\n    uint32_t k;\n#if',
            '    const BmlNode* n = &p->nodes[node];\n    uint32_t k;\n'
            '    queries++;\n#ifdef RR_BML_OPERAND_INDEX\n'
            '    eligible += !!(n->_r0 & 0x8000u) && bml_operand_slot(n->name,name)>=0;\n#endif\n#if', 1)
        vm = vm.replace('    switch (im->parser->nodes[im->act].name) {',
            '    commands[im->parser->nodes[im->act].name]++;\n'
            '    switch (im->parser->nodes[im->act].name) {', 1)
        (td / 'bml_vm.c').write_text(vm, encoding='utf-8')
        c.write_text(HARNESS, encoding='utf-8')
        outputs = {}
        for mode, flags in [('off', []), ('baseline', ['-DRR_BML_OPERAND_INDEX', '-DRR_BML_INDEX_BASELINE']), ('indexed', ['-DRR_BML_OPERAND_INDEX'])]:
            exe = td / (mode + '.exe')
            subprocess.run([args.zig, 'cc', '-O2', '-UNDEBUG', '-DRR_BOARD', '-DRR_NO_QMTH', '-I'+str(RR), *flags, str(c), '-o', str(exe)], check=True)
            cmd = [str(exe), str(ROOT / 'game_center/assets/rrootage/barrage.bin')]
            run = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
            if run.returncode:
                raise RuntimeError(f'{mode} failed ({run.returncode}): {run.stderr}')
            outputs[mode] = run.stdout
            stats = run.stderr.splitlines()
            print(mode, stats[-1])
            if mode == 'indexed':
                for pid in (2, 7, 31):
                    for seed in range(3):
                        print(f'program={pid} seed={seed+1} {stats[pid*3+seed]}')
                neg = subprocess.run(cmd + ['corrupt'], capture_output=True, text=True, timeout=120)
                if neg.returncode != 23 or 'EXPECTED index mismatch detected' not in neg.stderr:
                    raise RuntimeError(f'negative control failed: {neg.returncode} {neg.stderr}')
                print('negative control: deliberate wrong index detected')
        if not outputs['off'] == outputs['baseline'] == outputs['indexed']:
            raise AssertionError('VM event/state stream mismatch')
        rows = outputs['indexed'].splitlines()
        print(f'PASS: {len(rows)} real-program/seed event-state streams identical (off/baseline/indexed)')
        for pid in (2, 7, 31):
            print('\n'.join(row for row in rows if row.startswith(f'program={pid} ')))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
