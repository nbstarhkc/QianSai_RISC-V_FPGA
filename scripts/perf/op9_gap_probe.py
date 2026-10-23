"""Bounded offline op9 diagnostic, derived from the real tb_op9full chain.
Only reads RTL; all generated simulator files live in an OS temporary directory.
Run: python scripts/perf/op9_gap_probe.py [--seed 1] [--size 16]
The generated TB replaces only the original test stimulus, slave model and monitor.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]

MODEL = r'''
reg [31:0] rng;
integer seed_arg=1;
always @(posedge clk) if (!reset) rng <= {rng[30:0],rng[31]^rng[21]^rng[1]^rng[0]};
integer bdelay=0;
reg bpending=0;
integer ar_stall=0, aw_stall=0, w_stall=0, fetch_stall=0;
integer writes=0, responses=0;
wire wr_pair = wstrb[7:4]!=0 && wpx_left>1;
task put_px(input [31:0] addr,input [31:0] data,input [3:0] be);
 integer z;
 begin
  for(z=0;z<4;z=z+1) if(be[z]) mem[idx(addr)][z*8+:8] <= data[z*8+:8];
 end
endtask
always @(posedge clk) begin
 if(reset) begin
  wactive<=0; bvalid<=0; bpending<=0; rstate<=0; rvalid<=0;
  f_active<=0; f_arready<=0; f_rvalid<=0; f_rresp<=0;
  awready<=0; wready<=0; arready<=0;
 end else begin
  // No ready signal is permanently high. Values are registered and stable at sampling edges.
  awready<=!wactive && !bpending && !bvalid && rng[0];
  wready<=wactive && rng[2];
  arready<=!rstate && rng[4];
  f_arready<=!f_active && rng[6];
  if(arvalid&&!arready) ar_stall=ar_stall+1;
  if(awvalid&&!awready) aw_stall=aw_stall+1;
  if(wvalid&&!wready) w_stall=w_stall+1;
  if(f_arvalid&&!f_arready) fetch_stall=fetch_stall+1;
  if(bvalid&&bready) begin bvalid<=0; responses=responses+1; end
  if(bpending) begin
   if(bdelay==0 && !bvalid) begin bvalid<=1; bpending<=0; end
   else if(bdelay>0) bdelay<=bdelay-1;
  end
  if(awvalid&&awready) begin
   if(wactive||bpending||bvalid) $fatal(1,"write slave overlap");
   waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1; awready<=0;
  end
  if(wactive&&wvalid&&wready) begin
   put_px(waddr_r,wdata[31:0],wstrb[3:0]);
   if(wr_pair) put_px(waddr_r+4,wdata[63:32],wstrb[7:4] == 4'h8 ? 4'h0 : wstrb[7:4]);
   waddr_r<=waddr_r+(wr_pair?8:4); wpx_left<=wpx_left-(wr_pair?2:1);
   if(wlast !== (wpx_left==(wr_pair?2:1))) $fatal(1,"WLAST pixel accounting");
   if(wlast) begin
    wactive<=0; wready<=0; bpending<=1; bdelay<=2+{1'b0,rng[10:8]}; writes=writes+1;
   end
  end
  if(!rstate) begin
   if(arvalid&&arready) begin raddr_r<=araddr; rlen_r<=arlen; rcnt<=0; rstate<=1; arready<=0; end
  end else begin
   if(!rvalid && rng[12]) begin
    rvalid<=1; rdata<={mem[idx(raddr_r)+(rd_pair?1:0)],mem[idx(raddr_r)]};
    rresp<=0; rlast<=((rcnt+(rd_pair?1:0))==rlen_r);
   end else if(rvalid&&rready) begin
    rvalid<=0; raddr_r<=raddr_r+(rd_pair?8:4);
    if(rcnt+(rd_pair?1:0)>=rlen_r) rstate<=0; else rcnt<=rcnt+(rd_pair?2:1);
   end
  end
  if(f_arvalid&&f_arready) begin f_addr_r<=f_araddr; f_beat<=0; f_active<=1; f_arready<=0; end
  if(f_active&&f_rvalid&&f_rready) begin
   f_rvalid<=0;
   if(f_beat==4) begin f_active<=0; f_rlast<=0; end else f_beat<=f_beat+1;
  end else if(f_active&&!f_rvalid&&rng[14]) begin
   f_rvalid<=1; f_rresp<=0;
   f_rdata<={mem[idx(f_addr_r)+3],mem[idx(f_addr_r)+2],mem[idx(f_addr_r)+1],mem[idx(f_addr_r)]};
   f_rlast<=(f_beat==4); f_addr_r<=f_addr_r+16;
  end
 end
end
'''

MONITOR = r'''
localparam BATCHES=4, SPRITES=BATCHES*4;
integer j,k,sz=16;
integer cyc=0, t0=-1, tend=-1, starts=0, finishes=0, emitted=0, kicks=0;
integer busy_c=0, cfg_c=0, childwait_c=0, other_c=0, child_cfg=0, parent_cfg=0;
integer checks_c=0, cache_c=0, run_c=0;
integer fe_work=0, fe_exposed=0, fe_hidden=0, fe_hold=0;
integer gap_c=0,gap_cfg=0,gap_child=0,gap_other=0, gap_count=0, gap_max=0, gap_now=0;
integer startup=0,tail=0,first_start=-1,last_finish=-1;
integer first4=0,following=0,fetch_empty=0;
reg was_busy=0, between=0;
wire cbusy=dut_q.core.state!=0;
wire fe_calc=dut_sb.busy_r && dut_sb.rd_i<dut_sb.n_run &&
 (dut_sb.phase!=42 || dut_sb.wcnt!=0 || sb_go_w);
wire start_edge=dut_q.state==2;
reg measuring=0;
always @(posedge clk) begin
 if(!reset) begin
  cyc=cyc+1;
  if(measuring) begin
   if(cbusy) busy_c=busy_c+1;
   else if(dut_q.state==1) cfg_c=cfg_c+1;
   else if(dut_q.state==7 && !dut_q.sb_pending && sb_busy_w) childwait_c=childwait_c+1;
   else other_c=other_c+1;
   if(dut_q.state==1) begin if(dut_q.child_mode)child_cfg=child_cfg+1; else parent_cfg=parent_cfg+1; end
   if(dut_q.core.state>=1 && dut_q.core.state<=3) checks_c=checks_c+1;
   if(dut_q.core.state==5 || dut_q.core.state==6) cache_c=cache_c+1;
   if(dut_q.core.state==4) run_c=run_c+1;
   if(fe_calc) begin
    fe_work=fe_work+1;
    if(cbusy) fe_hidden=fe_hidden+1; else fe_exposed=fe_exposed+1;
   end
   if(dut_sb.busy_r && dut_sb.phase==42 && dut_sb.wcnt==0 && !sb_go_w) fe_hold=fe_hold+1;
   if(dut_q.count==0 && dut_q.f_got<BATCHES && !cbusy) fetch_empty=fetch_empty+1;
   if(was_busy&&!cbusy) begin
    finishes=finishes+1; last_finish=cyc;
    if(finishes<SPRITES) begin between=1; gap_count=gap_count+1; gap_now=0; end
   end
   if(between) begin
    // Interval [core busy falling edge, next Q_START edge], inclusive of start edge:
    // these are exactly the pre-start core-idle clocks, never the next busy clock.
    if(cbusy) $fatal(1,"gap crossed busy edge");
    gap_c=gap_c+1; gap_now=gap_now+1;
    if(dut_q.state==1) gap_cfg=gap_cfg+1;
    else if(dut_q.state==7 && !dut_q.sb_pending && sb_busy_w) gap_child=gap_child+1;
    else gap_other=gap_other+1;
    if(start_edge) begin
     if(gap_now>gap_max)gap_max=gap_now;
     if(starts%4==0) first4=first4+gap_now; else following=following+gap_now;
     between=0;
    end
   end
   if(start_edge) begin starts=starts+1; if(first_start<0)first_start=cyc; end
   if(sb_stb_we_w&&sb_stb_idx_w==0) emitted=emitted+1;
   if(fe_kick_w) kicks=kicks+1;
  end
  was_busy=cbusy;
 end
end
reg [31:0] hash;
initial begin
 if(!$value$plusargs("SEED=%d",seed_arg))seed_arg=1;
 if(!$value$plusargs("SIZE=%d",sz))sz=16;
 if(sz<1||sz>32) $fatal(1,"SIZE must be 1..32");
 rng=seed_arg;
 for(j=0;j<NW;j=j+1)mem[j]=32'hff102030;
 // One resident texture, deterministic partial alpha; real sampling/read-modify-write.
 for(j=0;j<sz*sz;j=j+1)mem[idx(32'h00361000)+j]=32'h80604020;
 reset=1; repeat(20)@(negedge clk); reset=0; repeat(10)@(negedge clk);
 wr(16'h0054,1);
 wr(16'h0910,0); wr(16'h0914,32'h00361000);
 wr(16'h0918,(sz<<16)|sz); wr(16'h091c,(sz/2<<16)|(sz/2));
 wr(16'h0940,32'h00100000); wr(16'h0944,14336); wr(16'h0948,128); wr(16'h094c,640<<16);
 // Four pre-initialized packages, same sprites drawn in order. No CPU supply during timing.
 for(k=0;k<BATCHES;k=k+1) begin
  for(j=0;j<20;j=j+1)mem[idx(32'h00200000+k*4096)+j]=0;
  mem[idx(32'h00200000+k*4096)]=9;
  for(j=0;j<4;j=j+1)begin
   mem[idx(32'h00200000+k*4096)+1+4*j]=(200<<16)|(100+j*60);
   mem[idx(32'h00200000+k*4096)+2+4*j]=65536;
   mem[idx(32'h00200000+k*4096)+3+4*j]=65536;
   mem[idx(32'h00200000+k*4096)+4+4*j]=(255<<15)|128;
  end
 end
 wr(16'h00b0,32'h00200000);
 // Timing starts at the tail-publication acceptance edge.
 @(negedge clk); paddr=16'h00b4; pwdata=BATCHES; pwrite=1; psel=1; penable=0;
 @(negedge clk); penable=1; measuring=1; t0=cyc+1;
 wait(pready_q===1'b1); @(negedge clk); psel=0;penable=0;pwrite=0;
 wait(dut_q.completed==SPRITES+BATCHES);
 @(negedge clk); tend=cyc; measuring=0;
 if(dut_q.fault || dut_q.count!=0 || dut_q.state!=0 || sb_busy_w || dut_q.f_got!=BATCHES)
  $fatal(1,"not fully retired");
 if(starts!=SPRITES || finishes!=SPRITES || emitted!=SPRITES || kicks!=BATCHES)
  $fatal(1,"counts start=%0d finish=%0d emitted=%0d kicks=%0d",starts,finishes,emitted,kicks);
 if(wactive||bpending||bvalid||rstate||rvalid||writes!=responses) $fatal(1,"responses not drained");
 if(fe_work!=63*SPRITES || fe_work!=fe_exposed+fe_hidden) $fatal(1,"frontend accounting=%0d",fe_work);
 if(gap_c!=gap_cfg+gap_child+gap_other || gap_count!=SPRITES-1) $fatal(1,"gap accounting");
 hash=32'h811c9dc5;
 for(j=0;j<640*360;j=j+1) hash=(hash^mem[j])*32'h01000193;
 // Deterministic fixture hashes additionally reject unknown or silently corrupted output.
 if((^hash)===1'bx) $fatal(1,"unknown pixel hash");
 if(sz==16 && hash!==32'hf012bc45) $fatal(1,"16px fixture hash mismatch");
 if(sz==4 && hash!==32'h8452bc45) $fatal(1,"4px fixture hash mismatch");
 startup=first_start-t0+1; tail=tend-last_finish+1;
 $display("RESULT seed=%0d size=%0d sprites=%0d total=%0d busy=%0d idle_cfg=%0d idle_child=%0d idle_other=%0d core_cycles=%0d hash=%08x",seed_arg,sz,SPRITES,tend-t0+1,busy_c,cfg_c,childwait_c,other_c,dut_q.total_cycles,hash);
 if(busy_c+cfg_c+childwait_c+other_c!=tend-t0+1 || busy_c!=dut_q.total_cycles || checks_c+cache_c+run_c!=busy_c) $fatal(1,"whole-chain accounting");
 $display("CORE checks=%0d cache=%0d run=%0d config_child=%0d config_parent=%0d",checks_c,cache_c,run_c,child_cfg,parent_cfg);
 $display("FRONTEND work=%0d hidden=%0d exposed=%0d hold=%0d",fe_work,fe_hidden,fe_exposed,fe_hold);
 $display("GAPS count=%0d cycles=%0d config=%0d childwait=%0d other=%0d max=%0d cross_batch=%0d within_batch=%0d startup=%0d tail=%0d fetch_empty_idle=%0d",gap_count,gap_c,gap_cfg,gap_child,gap_other,gap_max,first4,following,startup,tail,fetch_empty);
 $display("CHECK starts=%0d finishes=%0d completed=%0d writes=%0d responses=%0d arstall=%0d awstall=%0d wstall=%0d fetchstall=%0d",starts,finishes,dut_q.completed,writes,responses,ar_stall,aw_stall,w_stall,fetch_stall);
 if(!ar_stall||!aw_stall||!w_stall||!fetch_stall) $fatal(1,"backpressure unexercised");
 $display("OP9_GAP PASS"); $finish;
end
initial begin #1000; $display("PROGRESS 1us cyc=%0d",cyc); #9000; $display("PROGRESS 10us cyc=%0d starts=%0d",cyc,starts); end
initial begin #500000; $display("DEBUG cyc=%0d starts=%0d finishes=%0d q=%0d core=%0d r=%0d w=%0d",cyc,starts,finishes,dut_q.state,dut_q.core.state,dut_q.core.r_state,dut_q.core.w_state); $display("SAMPLE index=%h beats=%h received=%h valid=%b tint=%b feed=%b tv=%b u=%h tex=%h",dut_q.core.r_index,dut_q.core.r_beats,dut_q.core.sample_received,dut_q.core.tex_valid,dut_q.core.tint_valid,dut_q.core.sample_feed,dut_q.core.tex_valid_b,dut_q.core.sample_u,dut_q.core.cfg_tex); $fatal(1,"OP9_GAP TIMEOUT"); end
endmodule
'''

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--seed',type=int,default=1)
    ap.add_argument('--size',type=int,default=16)
    args=ap.parse_args()
    icarus=Path('D:/iverilog/bin')
    compiler=shutil.which('iverilog') or str(icarus/'iverilog.exe')
    runtime=shutil.which('vvp') or str(icarus/'vvp.exe')
    source=(ROOT/'stream/tb/tb_op9full.sv').read_text(encoding='utf-8')
    # Preserve the actual module wiring and APB tasks, replace the flawed legacy slave.
    a=source.index('// 2px/')
    b=source.index('blit_queue_w2 #')
    c=source.index('integer fe_commits=')
    tb=source[:a]+source[a:source.index('always @(posedge clk)',a)]+MODEL+source[b:c]+MONITOR
    tb=tb.replace('module tb_op9full;', 'module tb_op9_gap_probe;')
    tb=tb.replace("localparam NW=32'h300000/4;", 'localparam NW=32768;')
    tb=tb.replace("idx=(a-32'h100000)>>2;", "begin if(a>=32'h00361000) idx=26000+((a-32'h00361000)>>2); else if(a>=32'h00200000) idx=20000+((a-32'h00200000)>>2); else idx=(a-32'h00100000)>>2; if(idx<0||idx>=NW) $fatal(1,\"model address out of range %h\",a); end")
    tb=tb.replace('(200<<16)|(100+j*60)', '(8<<16)|(100+j*60)')
    tb=tb.replace('j<640*360', 'j<20000')
    with tempfile.TemporaryDirectory(prefix='op9_gap_') as tmp:
        work=Path(tmp)
        (work/'probe.sv').write_text(tb,encoding='utf-8')
        # Include paths in existing wrappers are relative to stream/rtl (same as legacy runs).
        rtl=ROOT/'stream/rtl'
        cmds=[
          [compiler,'-g2012','-s','tb_op9_gap_probe',
           '-I',str(rtl),'-I',str(ROOT/'rtl'),'-o',str(work/'probe.vvp'),
           str(ROOT/'vendor/efinix_sim/efx_dpram10_lite.v'),
           str(ROOT/'vendor/efinix_sim/efx_ram10_lite.v'),str(rtl/'blit_queue_w2.v'),
           str(rtl/'sprite_batch.v'),str(rtl/'d2_trig_rom.v'),str(work/'probe.sv')],
          [runtime,str(work/'probe.vvp'),f'+SEED={args.seed}',f'+SIZE={args.size}']]
        for cmd in cmds:
            print('COMMAND',subprocess.list2cmdline(cmd),flush=True)
            try:
                p=subprocess.run(cmd,cwd=(ROOT if Path(cmd[0]).stem in ('vvp','vsim') else rtl),text=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                                 errors='replace',timeout=90)
            except subprocess.TimeoutExpired as e:
                print(e.stdout);raise SystemExit('simulator timed out')
            print(p.stdout,flush=True)
            if p.returncode or '** Error' in p.stdout or '** Fatal' in p.stdout:
                raise SystemExit(p.returncode or 1)
        if 'OP9_GAP PASS' not in p.stdout: raise SystemExit('missing PASS')

if __name__=='__main__': main()
