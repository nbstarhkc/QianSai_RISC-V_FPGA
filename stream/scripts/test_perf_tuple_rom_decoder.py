#!/usr/bin/env python3
"""ID8 decoder unit + unmodified span chain, all builds in temporary storage."""
from pathlib import Path
import subprocess
import tempfile
import sys
sys.dont_write_bytecode = True
from test_perf_span_stream import tool, ROOT


def chain_testbench():
    text = (ROOT / 'tb/tb_perf_span_stream.sv').read_text()
    text = text.replace('reg mem_rsp_valid=0;reg [MEM_PIXELS*32-1:0] mem_rsp_data=0;',
                        'wire mem_rsp_valid;wire [MEM_PIXELS*32-1:0] mem_rsp_data;')
    text = text.replace('mem_rsp_valid<=0;', '')
    text = text.replace('mem_rsp_valid<=mem_req_valid&&mem_req_ready;', '')
    text = text.replace('for(integer j=0;j<MEM_PIXELS;j=j+1)mem_rsp_data[j*32+:32]<=rom[mem_req_addr*MEM_PIXELS+j];', '')
    insert = '''
reg [7:0] ids[0:8191];
wire id_req_valid, decoder_ready, decoder_cfg_ready, decoder_fault;
wire [31:0] id_req_addr;
reg id_rsp_valid=0;reg [63:0] id_rsp_data=0;
reg cfg_valid=0;reg [7:0] cfg_tuple_id=0;reg [1:0] cfg_color=0;
reg [31:0] cfg_argb=0;reg [1:0] active_color=0;
function [31:0] tuple_color(input integer id,c);
 begin
  if(id==0)tuple_color=0;
  else if(id==1)tuple_color=32'h00123457;
  else if(id==2)tuple_color=32'hff123456;
  else tuple_color={8'(1+(id*13+c*17)%255),8'(id*29+c*61),8'(id*47+c*19),8'(id*7+c*97)};
 end
endfunction
perf_tuple_rom_decoder decoder(
 .clk(clk),.reset(reset),.req_valid(mem_req_valid),.req_ready(decoder_ready),
 .req_addr(mem_req_addr),.req_color(active_color),.rsp_valid(mem_rsp_valid),.rsp_data(mem_rsp_data),
 .id_req_valid(id_req_valid),.id_req_ready(mem_req_ready),.id_req_addr(id_req_addr),
 .id_rsp_valid(id_rsp_valid),.id_rsp_data(id_rsp_data),
 .cfg_valid(cfg_valid),.cfg_ready(decoder_cfg_ready),.cfg_tuple_id(cfg_tuple_id),
 .cfg_color(cfg_color),.cfg_argb(cfg_argb),.fault(decoder_fault));
always @(posedge clk)begin
 if(reset)id_rsp_valid<=0;
 else begin
  id_rsp_valid<=id_req_valid&&mem_req_ready;
  if(id_req_valid&&mem_req_ready)
   for(integer j=0;j<8;j=j+1)id_rsp_data[j*8+:8]<=ids[id_req_addr*8+j];
  if(decoder_fault)$fatal(1,"tuple decoder fault in span chain");
 end
end
'''
    text = text.replace('reg [31:0] rom[0:8191];', 'reg [31:0] rom[0:8191];' + insert)
    # Rebuild independent oracle from resident byte IDs for each sprite color.
    text = text.replace('n_expected=0;seen=0;', '''active_color=(commands%4);
  for(integer k=0;k<8192;k=k+1)rom[k]=tuple_color(ids[k],active_color);
  n_expected=0;seen=0;''')
    text = text.replace('repeat(4)@(negedge clk);reset=0;', '''
 for(integer k=0;k<8192;k=k+1)ids[k]=(k*7+k/8)%29;
 repeat(4)@(negedge clk);reset=0;
 for(integer t=0;t<29;t=t+1)for(integer c=0;c<4;c=c+1)begin
  @(negedge clk);cfg_valid=1;cfg_tuple_id=t;cfg_color=c;cfg_argb=tuple_color(t,c);
  if(!decoder_cfg_ready)$fatal(1,"palette not configurable");
 end
 @(negedge clk);cfg_valid=0;
''')
    return text


def main():
    compiler, runtime = tool('iverilog'), tool('vvp')
    decoder = ROOT / 'rtl/perf_tuple_rom_decoder.v'
    with tempfile.TemporaryDirectory(prefix='tuple_unit_') as tmp:
        tmp = Path(tmp)
        chain = tmp / 'tb_chain.sv'
        chain.write_text(chain_testbench())

        def run(tb, top, sources, defines=()):
            image = tmp / f'{top}.vvp'
            subprocess.run([compiler, '-g2012', '-Wall', '-s', top, *defines,
                            '-o', str(image), *map(str, sources), str(tb)], check=True, timeout=30)
            for seed in (1, 123, 20261025):
                result = subprocess.run([runtime, str(image), f'+SEED={seed}'],
                                        text=True, capture_output=True, timeout=30)
                print(result.stdout, end='')
                if result.returncode or 'PASS ' not in result.stdout:
                    raise RuntimeError(result.stdout + result.stderr)

        run(ROOT / 'tb/tb_perf_tuple_rom_decoder.sv', 'tb_perf_tuple_rom_decoder', [decoder])
        run(chain, 'tb_perf_span_stream', [decoder, ROOT / 'rtl/perf_span_stream.v'],
            ['-Ptb_perf_span_stream.MEM_PIXELS=2', '-Ptb_perf_span_stream.OUTPUT_PIXELS=2'])
        original = decoder.read_text()
        for name, before, after in (
            ('wrong_id_pair', 'pair_sel<=req_addr[1:0]', 'pair_sel<=0'),
            ('wrong_color', 'color_sel<=req_color', 'color_sel<=0'),
            ('swapped_pixel_lanes', 'assign rsp_data={argb1,argb0};', 'assign rsp_data={argb0,argb1};'),
        ):
            if before not in original:
                raise RuntimeError(f'mutation anchor missing: {name}')
            mutant = tmp / f'{name}.v'
            mutant.write_text(original.replace(before, after))
            image = tmp / f'{name}.vvp'
            subprocess.run([compiler, '-g2012', '-s', 'tb_perf_tuple_rom_decoder', '-o', str(image),
                            str(mutant), str(ROOT / 'tb/tb_perf_tuple_rom_decoder.sv')], check=True, timeout=30)
            result = subprocess.run([runtime, str(image)], text=True, capture_output=True, timeout=30)
            if not result.returncode or 'FATAL:' not in result.stdout:
                raise RuntimeError(f'negative escaped: {name}')
            print(f'PASS negative {name}: {result.stdout.splitlines()[0]}')
    print('PASS tuple standalone + unchanged span chain; no expanded ARGB store, no FPGA/FPS claim')


if __name__ == '__main__':
    main()
