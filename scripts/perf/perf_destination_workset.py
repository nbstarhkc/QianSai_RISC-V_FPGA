"""Offline real PERF records -> actual sprite_batch RTL -> ordered destination model.
No production generation, firmware build, synthesis, git, board or Flash access.
Requires numpy, Zig and Icarus (paths can be overridden). Products only in temp/logs.
"""
import argparse
from collections import OrderedDict, Counter
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import zlib

import numpy as np
from check_drawspr_refresh import function

ROOT = Path(__file__).resolve().parents[2]
RR = ROOT / 'game_center/firmware/rrootage'
COUNTS = (700, 800, 1000, 1200, 1600, 2000)


def run(cmd):
    p = subprocess.run([str(x) for x in cmd], cwd=ROOT, capture_output=True, text=True, timeout=180)
    if p.returncode:
        raise RuntimeError(p.stdout + p.stderr)
    return p.stdout


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def assets():
    text = (RR/'atlas_table.h').read_text()
    cells = []
    for name, off, w, h, ax, ay, nom in re.findall(
            r'\{"(bullet_t0_c\d)",(\d+)u,(\d+),(\d+),(\d+),(\d+),([\d.]+)f\}', text):
        bits = struct.unpack('<I', struct.pack('<f', float(nom)))[0]
        inv = (1 << (166 - ((bits >> 23) & 255))) // ((bits & 0x7fffff) | 0x800000)
        cells.append(dict(name=name, off=int(off), w=int(w), h=int(h), ax=int(ax), ay=int(ay), inv_nom=inv))
    assert len(cells) == 4
    compressed = ROOT/'game_center/assets/build/rr_atlas_z.bin'
    data = zlib.decompress(compressed.read_bytes(), -15)
    assert len(data) == 240332
    return cells, data


def capture(work, cells, zig, compiler, runtime, frames):
    source = (ROOT/'stream/firmware/foe_sim_soa.c').read_text(encoding='utf-8')
    gen = (ROOT/'stream/scripts/gen_foe_soa.py').read_text(encoding='utf-8')
    for marker in ('/* ---- PERF element scene:', 'static inline int sp_make_words_fx'):
        assert marker in source and marker in gen, 'current generator/source anchors differ'
    entries = ','.join('{%d,%d,%d,%d}' % (c['w'], c['h'], 0x300000+c['off'], c['inv_nom']) for c in cells)
    prefix = '''#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "foe_sctbl.h"
#define FIELD_WIDTH_8 (320<<8)
#define FIELD_HEIGHT_8 (480<<8)
#define SP_K_Q32 16590342
typedef struct {int w,h;uint32_t addr;int32_t inv_nom;} D2Cell;
static D2Cell cells[4]={ENTRIES};
static const D2Cell* sp_cell(int t,int c){return &cells[c&3];}
static struct {int x,y;} ship;
static int get_deg(int x,int y){return 0;} /* unused for pat1 */
static int sctbl_get(int i){return sctbl_tab[i+512];}
static FILE *out;
static void sp_frame_setup(void){}
static void sp_flush(void){}
static void sp_emit_words(const uint32_t*w){fwrite(w,4,4,out);}
'''.replace('ENTRIES', entries)
    body = prefix + function(source, 'sp_scale_fix') + '\n' + function(source, 'sp_make_words_fx') + source[source.index('/* ---- PERF element scene:'):]
    main = '''
int main(int argc,char**argv){
 out=fopen(argv[1],"wb");assert(out);
 int ns[]={700,800,1000,1200,1600,2000};
 for(int sz=16;sz>=14;sz-=2)for(int k=0;k<6;k++){
  elem_reset();elem_set_pattern(1);if(sz==14)elem_add_size(-50);elem_set_target(ns[k]);
  for(int tick=0;tick<600+FRAMES;tick++){
   elem_step(0,-40960); /* boss_sim.c BOSS_INITIAL_Y, fixed endpoint fixture */
   if(tick>=600){assert(elem_live_count()==ns[k]);uint32_t hdr[4]={sz,ns[k],tick,el_n};fwrite(hdr,4,4,out);elem_draw();}
  }
 }
 fclose(out);return 0;
}
'''.replace('FRAMES', str(frames))
    (work/'capture.c').write_text(body+main)
    run([zig, 'cc', '-O2', '-UNDEBUG', '-I', RR, work/'capture.c', '-o', work/'capture.exe'])
    run([work/'capture.exe', work/'records.bin'])
    raw = (work/'records.bin').read_bytes(); pos = 0; cases = []; records = []
    while pos < len(raw):
        size, n, tick, nr = struct.unpack_from('<4I', raw, pos); pos += 16
        words = np.frombuffer(raw, dtype='<u4', count=nr*4, offset=pos).reshape(-1, 4).copy(); pos += nr*16
        cases.append(dict(size=size, live=n, tick=tick, records=nr, record_sha256=hashlib.sha256(words.tobytes()).hexdigest()))
        records.extend(words.flatten().tolist())
    (work/'records.hex').write_text('\n'.join(f'{w:08x}' for w in records))
    setup = '\n'.join(f'wr(8\'h10,{i});wr(8\'h14,32\'h{0x300000+c["off"]:08x});wr(8\'h18,32\'h{(c["h"]<<16)|c["w"]:08x});wr(8\'h1c,32\'h{(c["ay"]<<16)|c["ax"]:08x});' for i,c in enumerate(cells))
    tb = '''`timescale 1ns/1ps
module capture;
reg clk=0;always #5 clk=~clk;
reg reset=1;reg [7:0] paddr=0;reg psel=0,penable=0,pwrite=0;reg[31:0]pwdata=0;
reg fe_we=0,fe_kick=0;reg[1:0]fe_slot=0;reg[31:0]fe_data=0;
wire busy,stb;wire[5:0]wi;wire[31:0]wd;
reg[31:0] rec[0:WORDS-1];integer fd,i,j;
sprite_batch dut(.clk(clk),.reset(reset),.paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
.sb_stb_we(stb),.sb_stb_idx(wi),.sb_stb_data(wd),.sb_go(1'b1),.fe_we(fe_we),.fe_slot(fe_slot),.fe_data(fe_data),.fe_kick(fe_kick),
.sp_push(1'b0),.sp_sx(32'd0),.sp_sy(32'd0),.sp_sc(32'd0),.sp_inv(32'd0),.sp_ang(10'd0),.sp_cell(6'd0),.sp_alpha(8'd0),.busy(busy));
always @(posedge clk)if(stb)$fdisplay(fd,"%08x",wd);
task wr(input[7:0]a,input[31:0]v);begin @(negedge clk);paddr=a;pwdata=v;psel=1;penable=1;pwrite=1;@(negedge clk);psel=0;penable=0;pwrite=0;end endtask
initial begin
 fd=$fopen("DESC","w");$readmemh("RECORDS",rec);
 repeat(4)@(negedge clk);reset=0;
 SETUP
 wr(8'h40,32'h00100000);wr(8'h44,14336);wr(8'h48,128);wr(8'h4c,(512<<16)|128);
 for(i=0;i<WORDS;i=i+4)begin
  for(j=0;j<4;j=j+1)begin @(negedge clk);fe_we=1;fe_slot=j;fe_data=rec[i+j];end
  @(negedge clk);fe_we=0;fe_kick=1;@(negedge clk);fe_kick=0;
  wait(!busy);repeat(2)@(negedge clk);
 end
 $fclose(fd);$finish;
end
initial begin #1000000000;$fatal(1,"timeout");end
endmodule
'''.replace('WORDS', str(len(records))).replace('SETUP', setup).replace('DESC', (work/'desc.hex').as_posix()).replace('RECORDS', (work/'records.hex').as_posix())
    (work/'capture.sv').write_text(tb)
    run([compiler, '-g2012', '-s', 'capture', '-I', ROOT/'rtl', '-o', work/'capture.vvp',
         ROOT/'vendor/efinix_sim/efx_ram10_lite.v', ROOT/'stream/rtl/sprite_batch.v', ROOT/'stream/rtl/d2_trig_rom.v', work/'capture.sv'])
    run([runtime, work/'capture.vvp'])
    desc = np.array([int(x,16) for x in (work/'desc.hex').read_text().split()],dtype=np.uint32).reshape(-1,20)
    assert len(desc) == sum(c['records'] for c in cases), 'unexpected clipping/drop in real frontend'
    pos=0
    for case in cases:
        case['descriptors']=desc[pos:pos+case['records']];pos+=case['records']
    return cases


def bus_span(x, width):
    return ((x % 4 + width + 3)//4)*16


def raster(case, cells, data):
    """Exact Q16 floor UV and row-major order; no bilinear/coverage approximation."""
    tex = {0x300000+c['off']: np.frombuffer(data, '<u4', c['w']*c['h'], c['off']).reshape(c['h'],c['w']) for c in cells}
    stream=[]; sources=[]; bbox=inside=alpha=effective=black=0; reads={m:0 for m in ('max','alpha')}; writes=0
    source_addrs=set(); templates={}; tracehash=hashlib.sha256()
    for d in case['descriptors']:
        assert d[0]==4 and d[19]==0x86000000 and d[9]==14336
        x0=((int(d[2])-0x100000)%2560)//4;y0=(int(d[2])-0x100000)//2560
        w,h=int(d[3]),int(d[4]);tw,th=int(d[11])&65535,int(d[11])>>16
        signed=d.view(np.int32);u,v,du,dv,ru,rv=map(int,signed[12:18]); image=tex[int(d[1])]
        key=tuple(map(int,d[[1,3,4,12,13,14,15,16,17]]));valid_offsets=[]
        for y in range(h):
            xs=np.arange(w,dtype=np.int64);us=(u+y*ru+xs*du)>>16;vs=(v+y*rv+xs*dv)>>16
            ok=(us>=0)&(us<tw)&(vs>=0)&(vs<th);pixels=np.zeros(w,dtype=np.uint32);pixels[ok]=image[vs[ok],us[ok]]
            aa=pixels>>24;live=aa!=0 # current flags[0]=0: RGB black is NOT a key
            bbox+=w;inside+=int(ok.sum());alpha+=int(live.sum());effective+=int(live.sum());black+=int((live & ((pixels & 0xffffff)==0)).sum())
            if live.any():
                writes+=bus_span(x0,w)
                reads['max']+=bus_span(x0,w)
                if ((aa>0)&(aa<255)).any():reads['alpha']+=bus_span(x0,w)
            for x in np.nonzero(ok)[0]:source_addrs.add(int(d[1])+4*(int(vs[x])*tw+int(us[x])))
            for x in np.nonzero(live)[0]:
                dest=(y0+y)*640+x0+int(x);stream.append(dest);sources.append(int(pixels[x]));valid_offsets.append(y*w+int(x))
                tracehash.update(struct.pack('<IIII',dest,int(us[x]),int(vs[x]),int(pixels[x])))
        templates.setdefault(key,len(valid_offsets))
    histogram=Counter(stream)
    return np.asarray(stream,dtype=np.int32), dict(bbox_samples=bbox,in_texture_samples=inside,alpha_nonzero_samples=alpha,
        alpha_key_effective_samples=effective,rgb_key_enabled=False,nonzero_alpha_black_rgb_samples=black,
        effective_if_rgb_black_key_enabled=effective-black,effective_fraction=effective/bbox,
        bbox_samples_saved=bbox-effective,saved_fraction=1-effective/bbox,
        unique_destination_pixels=len(histogram),overdraw_samples=effective-len(histogram),
        pixel_reuse_fraction=1-len(histogram)/effective,peak_pixel_layers=max(histogram.values()),
        unique_source_texels=len(source_addrs),source_texel_address_sha256=hashlib.sha256(np.array(sorted(source_addrs),dtype='<u4').tobytes()).hexdigest(),
        ordered_geometry_uv_texture_trace_sha256=tracehash.hexdigest(),
        direct_destination_read_bus_bytes=reads,direct_destination_write_bus_bytes=writes,
        unique_exact_templates=len(templates),template_build_bbox_samples=sum(int(k[1])*int(k[2]) for k in templates),
        template_effective_entries=sum(templates.values()),
        template_offset_storage_bytes_if_uint16=2*sum(templates.values()),
        template_sampling_work_ratio_one_frame=(sum(int(k[1])*int(k[2]) for k in templates)+effective)/bbox,
        template_note='exact per-frame key includes dimensions, UV phase and increments; cross-frame amortization not assumed'), sources


def simulate(stream, width, slots, policy):
    tiles=((stream//640)//16)*(640//width)+(stream%640)//width
    # Collapse consecutive equal tile accesses, preserving pixel and replacement order.
    cut=np.r_[True,tiles[1:]!=tiles[:-1]];starts=np.nonzero(cut)[0];ends=np.r_[starts[1:],len(tiles)]
    cache=OrderedDict();miss=hits=evictions=flush=write=read=0;seen=set();last={};cross=0;peak=0
    row_write=0;full_write=0
    for start,end in zip(starts,ends):
        tile=int(tiles[start]);count=int(end-start);seen.add(tile)
        if tile in cache:
            hits+=count
            if policy=='LRU':cache.move_to_end(tile)
        else:
            miss+=1;hits+=count-1
            if len(cache)==slots:
                old,dirty=cache.popitem(last=False);evictions+=1;write+=len(dirty)*16
                row_write+=len({word//(width//4) for word in dirty})*width*4
                old_y=old//(640//width);full_write+=width*4*min(16,360-old_y*16)
            cache[tile]=set()
            ty=tile//(640//width);read+=width*4*min(16,360-ty*16)
        for pixel in stream[start:end]:
            pixel=int(pixel);cache[tile].add((pixel//640%16)*(width//4)+(pixel%640%width)//4)
            if pixel in last:cross+=1
            last[pixel]=tile
        peak=max(peak,len(cache))
    flush=len(cache);write+=sum(len(d)*16 for d in cache.values())
    row_write+=sum(len({word//(width//4) for word in dirty})*width*4 for dirty in cache.values())
    full_write+=sum(width*4*min(16,360-(tile//(640//width))*16) for tile in cache)
    return dict(tile_width=width,tile_height=16,slots=slots,policy=policy,
        unique_tiles=len(seen),hits=hits,misses=miss,hit_fraction=hits/len(stream),dirty_evictions=evictions,
        final_flush_tiles=flush,read_bus_bytes=read,write_bus_bytes=write,total_destination_bus_bytes=read+write,
        peak_resident_tiles=peak,frame_unique_workset_bytes=len(seen)*width*16*4,
        dirty_row_write_bus_bytes=row_write,full_tile_write_bus_bytes=full_write,
        dirty_row_total_destination_bus_bytes=read+row_write,full_tile_total_destination_bus_bytes=read+full_write,
        compressed_tile_runs=len(starts),
        dirty_write_policy='16-byte dirty-word strobes, contiguous words may burst; full tile load on miss',
        management_load_rows=miss*16,management_write_words=write//16,
        same_pixel_repeated_accesses=cross)


def resource(width,slots):
    # RAM10 supports 512x20; each even/odd pixel bank has 32-bit columns.
    destination=4*((width*16*slots//2+511)//512)
    texture=8 # four real <=1024 texel slots, 2 RAM10 each at 512x20
    valid_dirty=2*width*16*slots # pixel-valid + conservative pixel-dirty bit capacity
    metadata= (valid_dirty+10239)//10240 + 1 # one more for tags/replacement metadata
    reclaim=48-texture # current 48 KiB source cache occupies 48 RAM10
    return dict(tile_width=width,slots=slots,destination_ram10=destination,
        four_source_texture_ram10=texture,valid_dirty_tags_ram10=metadata,
        gross_new_ram10=destination+metadata,available_spare_ram10=17,
        fits_spare_without_reclaim=destination+metadata<=17,
        potential_source_cache_reclaim_ram10=reclaim,
        incremental_after_source_resize=destination+metadata-reclaim,
        caution='structural banking budget only, no synthesis/timing proof; source >=4 slots retained, not destination')


def selftest():
    s=np.array([0,1,16,0,32,0,16,0],dtype=np.int32)
    for policy in ('FIFO','LRU'):
        r=simulate(s,16,2,policy)
        assert r['hits']+r['misses']==len(s)
        assert r['unique_tiles']==3 and r['dirty_evictions']>0
    # Genuine operator distinction and order sensitivity, not MAX-as-source-over.
    blend=lambda src,a,dst:(src*a+dst*(255-a)+127)//255
    assert blend(220,128,blend(30,128,0))!=blend(30,128,blend(220,128,0))
    assert max(220*128//255,30*128//255,0)==max(30*128//255,220*128//255,0)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--frames',type=int,choices=(1,2,3),default=2)
    ap.add_argument('--zig',default=str(Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'))
    ap.add_argument('--iverilog',default=shutil.which('iverilog') or 'D:/iverilog/bin/iverilog.exe')
    ap.add_argument('--vvp',default=shutil.which('vvp') or 'D:/iverilog/bin/vvp.exe')
    ap.add_argument('--report',type=Path,default=ROOT/'logs/perf_destination_workset.json')
    args=ap.parse_args();selftest();cells,data=assets()
    paths=['stream/firmware/foe_sim_soa.c','stream/scripts/gen_foe_soa.py','stream/rtl/sprite_batch.v','stream/rtl/d2_trig_rom.v',
           'stream/rtl/blit_dma_w2.v','stream/rtl/axi_bridge_w2.v','stream/rtl/d2_cos.hex','stream/rtl/d2_sin.hex','game_center/firmware/rrootage/foe_sctbl.h',
           'game_center/firmware/rrootage/atlas_table.h','game_center/assets/build/rr_atlas_z.bin']
    report=dict(status='PASS_OFFLINE_MODEL',provenance={p:sha(ROOT/p) for p in paths},cells=cells,
        sampling=dict(pattern=1,warmup_steps=600,sampled_ticks=list(range(600,600+args.frames)),
            boss_input=[0,-40960],boss_input_kind='fixed real BOSS_INITIAL_Y endpoint fixture, NOT real moving boss capture',
            actual_functions=['elem_step','elem_add','elem_draw','sp_scale_fix','sp_make_words_fx'],
            trig='real foe_sctbl.h; get_deg stub unused by pat1',geometry='actual sprite_batch RTL, real 128..512 game-space clip, 3/4 mapping',
            excluded='Boss/background/HUD/other sprites and CPU traffic; frame cache cold at PERF start, flushed before later drawing'),
        semantics=dict(current='MAX: add=0x86000000, channelwise max(round(src*alpha/255),dst); NOT source-over',
            ordinary_alpha='counterfactual rounded alpha blend on identical geometry/assets, ordered; opaque samples need no destination read',
            key='current flags[0]=0; only alpha-zero suppressed, black RGB with alpha remains effective',
            ddr='128-bit bus byte accounting from current row-block rules, not measured DDR transactions/cycles',
            source='four real textures total 5888 bytes cold per frame, common to both routes; no source-cache-only gain credited'),
        limitations=['Fixed endpoint fixture, not moving boss/game trace or full pixel golden oracle',
            'Traffic model, not RTL destination implementation or measured cycles/FPS',
            'Dirty-word writeback optimistic versus dirty-row/full-tile; management overhead not benchmarked',
            'Template omits inactive pixels only if exact UV phase/scale/clip key matches; template construction/storage cost explicit'],
        resources=[resource(w,n) for w in (16,32) for n in (4,8,16)],cases=[])
    with tempfile.TemporaryDirectory(prefix='perf_destination_') as tmp:
        cases=capture(Path(tmp),cells,args.zig,args.iverilog,args.vvp,args.frames)
        for case in cases:
            stream,stats,_=raster(case,cells,data);desc=case.pop('descriptors')
            case['descriptor_sha256']=hashlib.sha256(desc.tobytes()).hexdigest();case['samples']=stats
            case['cache']=[]
            for width in (16,32):
                for slots,policy in ((4,'FIFO'),(8,'FIFO'),(8,'LRU'),(16,'LRU')):
                    r=simulate(stream,width,slots,policy)
                    r['budgets']={}
                    for mode in ('max','alpha'):
                        direct=stats['direct_destination_read_bus_bytes'][mode]+stats['direct_destination_write_bus_bytes']
                        delta=direct-r['total_destination_bus_bytes']
                        r['budgets'][mode]=dict(direct_destination_bus_bytes=direct,saved_bus_bytes=delta,
                            reduction_fraction=delta/direct,traffic_gate=delta>0,
                            maximum_extra_management_bytes=delta,
                            dirty_row_reduction_fraction=1-r['dirty_row_total_destination_bus_bytes']/direct,
                            full_tile_reduction_fraction=1-r['full_tile_total_destination_bus_bytes']/direct,
                            extra_management_service_ns_per_effective_sample_at_1GBps=delta/len(stream),
                            management_time_gate='UNPROVEN: must save more DDR service time than lookup/load/evict/flush critical-path overhead')
                    case['cache'].append(r)
            report['cases'].append(case)
            print('MODEL',case['size'],case['live'],case['tick'],'effective',round(stats['effective_fraction'],4),flush=True)
    report['validation']=dict(selftests=True,real_rtl_descriptor_count=True,
        all_live_counts_exact=all(c['live']==c['records'] for c in report['cases']),
        cache_conservation=all(r['hits']+r['misses']==c['samples']['alpha_key_effective_samples'] for c in report['cases'] for r in c['cache']))
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(args.report)


if __name__=='__main__':
    main()
