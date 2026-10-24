"""Trusted bounded real RTL chain baseline (not a tile implementation).

Compact (four sprites/op9) is the current-system baseline; legacy is only a
one-sprite/op9 control. Queue/sprite/cache/core are real RTL. The slave is the
existing op9_gap_probe engine-side model, NOT axi_bridge_w2 or physical DDR.
All simulation products and full pixel dumps stay in OS temp; JSON reports
contain comparisons and counters, not just hashes. No synthesis/board access.
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
from op9_gap_probe import MODEL, MONITOR  # noqa: E402

FRAME_WORDS = 640 * 360
GUARD_WORDS = 1024
BACKGROUND = 0xff102030


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError(f'fixture anchor absent/ambiguous: {old[:90]}')
    return text.replace(old, new, 1)


def make_monitor():
    m = replace_once(MONITOR, 'localparam BATCHES=4, SPRITES=BATCHES*4;',
                     'integer BATCHES=4, SPRITES=16, mode=1, negative=0, logical_i, idxv;')
    m = replace_once(m, 'rng=seed_arg;', '''if(!$value$plusargs("MODE=%d",mode))mode=1;
 if(!$value$plusargs("ITEMS=%d",SPRITES))SPRITES=16;
 if(!$value$plusargs("NEGATIVE=%d",negative))negative=0;
 if(SPRITES!=16 && SPRITES!=64)$fatal(1,"ITEMS must be 16 or 64");
 if(sz!=14 && sz!=16)$fatal(1,"SIZE must be 14 or 16");
 BATCHES=(mode==0)?SPRITES:SPRITES/4;
 rng=seed_arg;''')
    m = replace_once(m, ''' // One resident texture, deterministic partial alpha; real sampling/read-modify-write.
 for(j=0;j<sz*sz;j=j+1)mem[idx(32'h00361000)+j]=32'h80604020;''', ''' // Four asymmetric, partially transparent colors; black is the RGB color key.
 for(k=0;k<4;k=k+1)begin
  for(j=0;j<sz*sz;j=j+1)begin
   if(j%7==0)mem[idx(32'h00361000+k*4096)+j]=32'h80000000;
   else case(k)
    0:mem[idx(32'h00361000+k*4096)+j]=32'h80e03020;
    1:mem[idx(32'h00361000+k*4096)+j]=32'ha020d050;
    2:mem[idx(32'h00361000+k*4096)+j]=32'h604040e0;
    3:mem[idx(32'h00361000+k*4096)+j]=32'h90e0c030;
   endcase
  end
 end''')
    m = replace_once(m, ''' wr(16'h0910,0); wr(16'h0914,32'h00361000);
 wr(16'h0918,(sz<<16)|sz); wr(16'h091c,(sz/2<<16)|(sz/2));''', ''' for(k=0;k<4;k=k+1)begin
  wr(16'h0910,k); wr(16'h0914,32'h00361000+k*4096);
  wr(16'h0918,(sz<<16)|sz); wr(16'h091c,(sz/2<<16)|(sz/2));
  wr(16'h0934,(sz<<24)|(sz<<16));
 end''')
    m = replace_once(m, "wr(16'h0944,14336)", "wr(16'h0944,14337)")
    start = m.index('  for(j=0;j<4;j=j+1)begin')
    end = m.index('\n end\n wr(16\'h00b0', start)
    m = m[:start] + '''  for(j=0;j<4;j=j+1)begin
   logical_i=(mode==0)?k:k*4+j;
   idxv=negative?(logical_i^1):logical_i;
   if(mode!=0 || j==0)begin
    // Paired layers share a center and transform. Pairs cross different
    // 14/16px tile edges, including the old y=200 blind spot.
    mem[idx(32'h00200000+k*4096)+1+4*j]=
      ((200+((idxv/8)%4)*19)<<16)|(15+((idxv/2)%4)*17);
    mem[idx(32'h00200000+k*4096)+2+4*j]=32'hc0ffffff;
    mem[idx(32'h00200000+k*4096)+3+4*j]=0;
    mem[idx(32'h00200000+k*4096)+4+4*j]=
      (1<<25)|(192<<15)|((idxv%4)<<10)|(((idxv/2)%3)*128);
   end else begin
    mem[idx(32'h00200000+k*4096)+1+4*j]=32'h7fff0000;
   end
  end''' + m[end:]
    m = replace_once(m, 'if(fe_work!=63*SPRITES || fe_work!=fe_exposed+fe_hidden)',
                     'if(fe_work!=(mode==0?135:63)*SPRITES || fe_work!=fe_exposed+fe_hidden)')
    start = m.index(' hash=32\'h811c9dc5;')
    end = m.index(' startup=first_start', start)
    m = m[:start] + ''' // Export every visible pixel and contiguous guards on BOTH sides.
 $writememh(dump_path,mem,0,232447);
''' + m[end:]
    m = replace_once(m, 'hash=%08x",seed_arg,sz,SPRITES,tend-t0+1,busy_c,cfg_c,childwait_c,other_c,dut_q.total_cycles,hash);',
                     'pixels_exported=232448",seed_arg,sz,SPRITES,tend-t0+1,busy_c,cfg_c,childwait_c,other_c,dut_q.total_cycles);')
    m = replace_once(m, 'reg [31:0] hash;', '''
reg [2047:0] dump_path;
initial if(!$value$plusargs("DUMP=%s",dump_path))$fatal(1,"DUMP required");
integer src_req=0,bg_req=0,cmd_req=0,dst_req=0;
integer src_bytes=0,bg_bytes=0,cmd_bytes=0,dst_bytes=0;
integer rz=0,bb=0;
always @(posedge clk)if(!reset && measuring)begin
 if(arvalid&&arready)begin
  if(araddr>=32'h00361000)src_req=src_req+1;
  else bg_req=bg_req+1;
 end
 if(rvalid&&rready)begin
  if(raddr_r>=32'h00361000)src_bytes=src_bytes+(rd_pair?8:4);
  else bg_bytes=bg_bytes+(rd_pair?8:4);
 end
 if(f_arvalid&&f_arready)cmd_req=cmd_req+1;
 if(f_rvalid&&f_rready)cmd_bytes=cmd_bytes+16;
 if(awvalid&&awready)dst_req=dst_req+1;
 if(wactive&&wvalid&&wready)begin
  for(rz=0;rz<4;rz=rz+1)if(wstrb[rz])dst_bytes=dst_bytes+1;
  if(wr_pair && wstrb[7:4]!=4'h8)
   for(rz=4;rz<8;rz=rz+1)if(wstrb[rz])dst_bytes=dst_bytes+1;
 end
end''')
    m = replace_once(m, '$display("OP9_GAP PASS");', '''$display("TRAFFIC src_req=%0d bg_req=%0d cmd_req=%0d dst_req=%0d src_bytes=%0d bg_bytes=%0d cmd_bytes=%0d dst_bytes=%0d",src_req,bg_req,cmd_req,dst_req,src_bytes,bg_bytes,cmd_bytes,dst_bytes);
 $display("PERF_BATCH SIM_DONE");''')
    m = m.replace('#500000;', '#20000000;')
    return m


def make_tb():
    source = (ROOT/'stream/tb/tb_op9full.sv').read_text(encoding='utf-8')
    a = source.index('// 2px/')
    b = source.index('blit_queue_w2 #')
    c = source.index('integer fe_commits=')
    tb = source[:a] + source[a:source.index('always @(posedge clk)', a)] + MODEL + source[b:c] + make_monitor()
    tb = replace_once(tb, 'module tb_op9full;', 'module tb_perf_batch_probe;')
    tb = replace_once(tb, "localparam NW=32'h300000/4;", 'localparam NW=700000;')
    return replace_once(tb, "idx=(a-32'h100000)>>2;", '''begin
 idx=(a-32'h000ff000)>>2;
 if(idx<0||idx>=NW)$fatal(1,"address out of range %h",a);
 end''')


def read_pixels(path):
    words = []
    for line in path.read_text().splitlines():
        line = line.split('//')[0].strip()
        if not line:
            continue
        if any(ch in line.lower() for ch in 'xz@'):
            raise AssertionError(f'unknown/sparse pixel dump: {line}')
        words.extend(int(word, 16) for word in line.split())
    if len(words) != FRAME_WORDS + 2 * GUARD_WORDS:
        raise AssertionError(f'incomplete full-frame/guard export: {len(words)}')
    return words


def check_pixels(legacy, compact, negative):
    for pixels in (legacy, compact, negative):
        assert len(pixels) == FRAME_WORDS + 2 * GUARD_WORDS
        assert all(p == BACKGROUND for p in pixels[:GUARD_WORDS] + pixels[-GUARD_WORDS:]), 'guard changed'
    mismatches = sum(a != b for a, b in zip(legacy, compact))
    changed = sum(p != BACKGROUND for p in compact[GUARD_WORDS:-GUARD_WORDS])
    negative_diff = sum(a != b for a, b in zip(compact, negative))
    assert mismatches == 0, f'legacy/compact pixel mismatch: {mismatches}'
    assert changed > 0, 'empty rendering is not a baseline'
    assert negative_diff > 0, 'swapped translucent layers unexpectedly compare equal'
    return dict(compared_words=len(compact), mismatches=mismatches,
                changed_pixels=changed, swapped_layer_mismatches=negative_diff,
                guards_unchanged=True)


def execute(cmd, timeout=180):
    p = subprocess.run(cmd, cwd=ROOT, text=True, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, errors='replace', timeout=timeout)
    if p.returncode or '** Error' in p.stdout or '** Fatal' in p.stdout:
        raise RuntimeError(f'{subprocess.list2cmdline(cmd)}\n{p.stdout}')
    return p.stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--seed', type=int, choices=(1, 7), help='default: both seeds')
    ap.add_argument('--size', type=int, choices=(14, 16), help='default: both sizes')
    ap.add_argument('--items', type=int, choices=(16, 64), help='default: both counts')
    ap.add_argument('--report', type=Path, default=ROOT/'logs/perf_tile_baseline.json')
    args = ap.parse_args()
    compiler = shutil.which('iverilog') or 'D:/iverilog/bin/iverilog.exe'
    runtime = shutil.which('vvp') or 'D:/iverilog/bin/vvp.exe'
    report = dict(status='FAIL', current_system='compact_four_sprites_per_op9',
                  control='legacy_one_sprite_per_op9',
                  model='real queue/sprite/cache/core; engine-side randomized slave, no axi_bridge_w2',
                  limitations=['No physical DDR or bridge timing validation',
                               'Differential equivalence, not independent software rasterizer',
                               'Effective bytes are engine-side payload/strobes, not DDR bus traffic',
                               'Color-key pixels included; key effect not independently isolated'], cases=[])
    try:
        with tempfile.TemporaryDirectory(prefix='perf_baseline_') as tmp:
            work = Path(tmp)
            (work/'probe.sv').write_text(make_tb(), encoding='utf-8')
            rtl = ROOT/'stream/rtl'
            execute([compiler, '-g2012', '-s', 'tb_perf_batch_probe', '-I', str(rtl), '-I', str(ROOT/'rtl'), '-o', str(work/'probe.vvp'), str(ROOT/'vendor/efinix_sim/efx_dpram10_lite.v'), str(ROOT/'vendor/efinix_sim/efx_ram10_lite.v'), str(rtl/'blit_queue_w2.v'), str(rtl/'sprite_batch.v'), str(rtl/'d2_trig_rom.v'), str(work/'probe.sv')])
            for seed in ([args.seed] if args.seed else [1, 7]):
                for size in ([args.size] if args.size else [14, 16]):
                    for items in ([args.items] if args.items else [16, 64]):
                        case = dict(seed=seed, size=size, items=items, runs={})
                        pixels = []
                        for name, mode, negative in [('legacy', 0, 0), ('compact', 1, 0), ('swapped', 1, 1)]:
                            dump = work/'pixels.hex'
                            out = execute([runtime, str(work/'probe.vvp'), f'+SEED={seed}', f'+SIZE={size}', f'+ITEMS={items}', f'+MODE={mode}', f'+NEGATIVE={negative}', f'+DUMP={dump.as_posix()}'])
                            if 'PERF_BATCH SIM_DONE' not in out:
                                raise AssertionError(out)
                            case['runs'][name] = {line.split()[0]: {k: int(v, 16 if k == 'hash' else 10) for k, v in re.findall(r'(\w+)=([0-9a-f]+)', line)} for line in out.splitlines() if line.startswith(('RESULT ', 'TRAFFIC ', 'CHECK ', 'CORE ', 'FRONTEND ', 'GAPS '))}
                            pixels.append(read_pixels(dump))
                        case['comparison'] = check_pixels(*pixels)
                        report['cases'].append(case)
                        print(f'CASE PASS seed={seed} size={size} items={items} {case["comparison"]}', flush=True)
        report['status'] = 'PASS'
    except Exception as exc:
        report['error'] = str(exc)
        raise
    finally:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(f'PERF_BASELINE PASS (full pixels + guards + negative control): {args.report}')


if __name__ == '__main__':
    main()
