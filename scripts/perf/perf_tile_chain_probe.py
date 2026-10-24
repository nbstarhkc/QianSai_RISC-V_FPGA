"""Real scheduler/core/target/bridge differential chain; all products in OS temp."""
import argparse
import json
from pathlib import Path
import re
import shutil
import tempfile
from perf_batch_probe import ROOT, execute, make_tb, read_pixels, BACKGROUND, GUARD_WORDS


def capture_tb(max_mode=False):
    tb = make_tb()
    if max_mode:
        tb = tb.replace("mem[idx(32'h00200000+k*4096)+3+4*j]=0;",
                        "mem[idx(32'h00200000+k*4096)+3+4*j]=32'h86000000;")
    extra = '''
reg [2047:0] initfile,descfile;
integer descriptor_fd;
initial begin
 if(!$value$plusargs("INIT=%s",initfile)||!$value$plusargs("DESC=%s",descfile))$fatal(1,"capture paths required");
 descriptor_fd=$fopen(descfile,"w");
end
always @(posedge clk)begin
 if(sb_stb_we_w)$fdisplay(descriptor_fd,"%08x",sb_stb_data_w);
end
'''
    tb = tb.replace('module tb_perf_batch_probe;', 'module tb_perf_batch_probe;'+extra)
    tb = tb.replace(" wr(16'h00b0", ' $writememh(initfile,mem);\n wr(16\'h00b0', 1)
    return tb


def chain_tb(burst, tile_width=16):
    tb = (ROOT/'stream/tb/tb_perf_tile_chain.sv').read_text()
    tb = tb.replace('parameter integer TILE_WIDTH=16;', f'parameter integer TILE_WIDTH={tile_width};', 1)
    return tb.replace('.MGMT_BURST(1)', f'.MGMT_BURST({burst})', 1)


def compile_tb(compiler,work,source,top,files):
    sv=work/(top+'.sv');sv.write_text(source)
    output=work/(top+'.vvp');rtl=ROOT/'stream/rtl'
    execute([compiler,'-g2012','-DPERF_TILE_MON','-s',top,'-I',str(rtl),'-I',str(ROOT/'rtl'),'-o',str(output),
             str(ROOT/'vendor/efinix_sim/efx_dpram10_lite.v'),str(ROOT/'vendor/efinix_sim/efx_ram10_lite.v')]+
            [str(rtl/f) for f in files]+[str(sv)])
    return output


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    for key,values in [('seed',(1,7)),('size',(14,16)),('items',(16,64))]:
        ap.add_argument('--'+key,type=int,choices=values)
    ap.add_argument('--tile-width',type=int,choices=(16,32),default=16)
    ap.add_argument('--max-mode', action='store_true', help='separate max blend fixture; never used to validate layer order')
    ap.add_argument('--mgmt-burst',type=int,choices=(0,1),default=1)
    ap.add_argument('--report',type=Path,default=ROOT/'logs/perf_tile_chain.json')
    args=ap.parse_args();report={'status':'FAIL',
        'shared_slave':'one serialized 128-bit DDR port, identical direct/tile timing policy',
        'limitations':['Simulation timing, not physical DDR/board performance',
                       'Real op9 differential reference, not independent software rasterizer',
                       'Common op9/frontend capture and CPU costs excluded in both modes'],
        'mgmt_burst':args.mgmt_burst,'tile_width':args.tile_width,'tile_height':16,
        'blend_fixture':'max' if args.max_mode else 'alpha_key_order_sensitive','cases':[]}
    compiler=shutil.which('iverilog') or 'D:/iverilog/bin/iverilog.exe'
    runtime=shutil.which('vvp') or 'D:/iverilog/bin/vvp.exe'
    try:
        with tempfile.TemporaryDirectory(prefix='perf_tile_chain_') as tmp:
            work=Path(tmp)
            baseline=compile_tb(compiler,work,capture_tb(args.max_mode),'tb_perf_batch_probe',['blit_queue_w2.v','sprite_batch.v','d2_trig_rom.v'])
            chain=compile_tb(compiler,work,chain_tb(args.mgmt_burst,args.tile_width),'tb_perf_tile_chain',['perf_tile_scheduler.v','perf_tile_target_w2.v','blit_dma_w2.v','axi_bridge_w2.v'])
            for seed in [args.seed] if args.seed else [1,7]:
                for size in [args.size] if args.size else [14,16]:
                    for items in [args.items] if args.items else [16,64]:
                        dump=work/'pixels.hex';init=work/'init.hex';desc=work/'desc.hex'
                        common=[f'+SEED={seed}',f'+SIZE={size}',f'+ITEMS={items}',f'+DUMP={dump.as_posix()}',f'+INIT={init.as_posix()}',f'+DESC={desc.as_posix()}']
                        baseline_out=execute([runtime,str(baseline),'+MODE=1']+common)
                        reference=read_pixels(dump)
                        assert len(desc.read_text().splitlines())==items*20,'incomplete true op9 descriptor capture'
                        case={'seed':seed,'size':size,'items':items,'runs':{},
                              'baseline_engine_side':{line.split()[0]: {k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)}
                                                      for line in baseline_out.splitlines() if line.startswith(('RESULT ', 'TRAFFIC '))}}
                        for label,negative in ([('direct',0),('tile',0),('uv_plus_one',2)] if args.max_mode else [('direct',0),('tile',0),('swapped',1),('uv_plus_one',2)]):
                            out=execute([runtime,str(chain),f'+NEGATIVE={negative}',f'+DIRECT={int(label=="direct")}']+common, timeout=300)
                            assert 'PERF_TILE_CHAIN SIM_DONE' in out,out
                            pixels=read_pixels(dump)
                            assert all(p==BACKGROUND for p in pixels[:GUARD_WORDS]+pixels[-GUARD_WORDS:]),'guard corruption'
                            diff=sum(a!=b for a,b in zip(reference,pixels))
                            assert (diff==0 if negative==0 else diff>0),f'{label}: mismatches={diff}'
                            line=' '.join(l for l in out.splitlines() if l.startswith(('CHAIN ','CORE_SPLIT ')))
                            case['runs'][label]={k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)}
                            case['runs'][label]['mismatches']=diff
                            management=[{k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',l)}
                                        for l in out.splitlines() if l.startswith('MGMT_MON ')]
                            case['runs'][label]['management_commands']=management
                            case['runs'][label]['management_totals']={
                                str(flush):{k:sum(m.get(k,0) for m in management if m['flush']==flush)
                                            for k in ('cycles','scan','store','read','pack','ARwait','Rwait','AWwait','Wwait','Bwait')}
                                for flush in (0,1)}
                            print('CHAIN RUN PASS',seed,size,items,label,{k:v for k,v in case['runs'][label].items() if k!='management_commands'},flush=True)
                        case['fair_same_bridge_same_slave']={
                            'cycle_ratio_tile_over_direct':case['runs']['tile']['full_cycles']/case['runs']['direct']['full_cycles'],
                            'direct_ddr_bytes':sum(case['runs']['direct'][k] for k in ('bg_bytes','texture_bytes','write_bus_bytes')),
                            'tile_ddr_bytes':sum(case['runs']['tile'][k] for k in ('bg_bytes','texture_bytes','write_bus_bytes')),
                            'includes':'APB setup, tile input/admission, render, flush and all B; excludes common op9 capture/frontend and CPU cost',
                            'scheduler_cycles_definition':'tile control/input/emission, excluding PREWAIT COREWAIT FLWAIT; direct has no scheduler'}
                        case['compared_words']=len(reference);case['guards_unchanged']=True
                        case['changed_pixels']=sum(p!=BACKGROUND for p in reference[GUARD_WORDS:-GUARD_WORDS])
                        assert case['changed_pixels']>0
                        report['cases'].append(case);print('CHAIN CASE PASS',seed,size,items,case['runs']['tile'],flush=True)
        report['status']='PASS'
    except Exception as exc:
        report['error']=str(exc);raise
    finally:
        args.report.parent.mkdir(parents=True,exist_ok=True)
        args.report.write_text(json.dumps(report,indent=2))
    print('PERF_TILE_CHAIN PASS',args.report)


if __name__=='__main__':main()
