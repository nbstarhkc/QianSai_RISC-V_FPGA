`timescale 1ns/1ps
module tb_perf_tile_scheduler;
parameter MAX_SPRITES=64;
parameter USE_METADATA=1;
parameter PIPE_REPLAY=1;
parameter TILE_W=16;
reg clk=0;always #5 clk=~clk;
reg reset=1,batch_valid=0,in_valid=0,in_last=0;
reg [31:0] batch_fb_base,batch_stride,in_data;
reg [15:0] batch_screen_width,batch_screen_height;
wire batch_ready,in_ready,batch_done_valid,batch_done_error;
reg batch_done_ready=0,cmd_ready=0,out_ready=0;
wire cmd_valid,cmd_flush,target_done_ready,out_valid,core_done_ready;
wire [31:0] cfg_fb_base,cfg_stride,out_data;
wire [15:0] cfg_screen_width,cfg_screen_height,cfg_tile_x,cfg_tile_y;
wire [4:0] out_idx;
reg target_done_valid=0,core_done_valid=0;
reg target_done_error=0,core_done_error=0;
perf_tile_scheduler #(.MAX_SPRITES(MAX_SPRITES),.USE_METADATA(USE_METADATA),.PIPE_REPLAY(PIPE_REPLAY),.TILE_W(TILE_W)) dut(.*);
integer fi,fe,r,n,k,expected_error,cycles=0,scanned=0,events=0;
integer mg_delay=0,core_delay=0,seed=1,rv,meta_scanned=0;
reg fast=0;
initial fast=$test$plusargs("FAST");
integer state_cycles[0:15];integer si;
initial for(si=0;si<16;si=si+1)state_cycles[si]=0;
reg [63:0] expected,actual;
reg [31:0] lfsr=32'hcafe1234;
reg [1023:0] input_path,expected_path;
reg [31:0] value;
reg active_tile=0,waiting_core=0;
reg stall=0;
reg [36:0] stalled_word;
task check_event(input [63:0] token);
begin
 r=$fscanf(fe,"%h\n",expected);
 if(r!=1 || token!==expected)begin
  $display("FAIL event=%0d got=%h expected=%h read=%0d",events,token,expected,r);
  $fatal(1);
 end
 events=events+1;
end endtask
always @(negedge clk)if(!reset)begin
 lfsr={lfsr[30:0],lfsr[31]^lfsr[21]^lfsr[1]^lfsr[0]};
 cmd_ready=fast || lfsr[0]|lfsr[3];out_ready=fast || lfsr[1]|lfsr[4];
 batch_done_ready=lfsr[2]|lfsr[5];
 if(mg_delay>0)begin mg_delay=mg_delay-1;if(mg_delay==0)target_done_valid=1;end
 if(core_delay>0)begin core_delay=core_delay-1;if(core_delay==0)core_done_valid=1;end
end
always @(posedge clk)if(!reset)begin
 cycles=cycles+1;
 state_cycles[dut.state]=state_cycles[dut.state]+1;
 if(cycles>20000000)$fatal(1,"timeout");
 if(dut.state==5 && (!PIPE_REPLAY || dut.return_count==9))scanned=scanned+1;
 if(dut.state==15)meta_scanned=meta_scanned+1;
 if(stall && (!out_valid || {out_idx,out_data}!==stalled_word))$fatal(1,"unstable output");
 stall=out_valid&&!out_ready;stalled_word={out_idx,out_data};
 if(cmd_valid&&cmd_ready)begin
  if(waiting_core)$fatal(1,"management before core completion");
  if(cmd_flush!=active_tile)$fatal(1,"bad tile lifecycle");
  if(cfg_fb_base!==batch_fb_base || cfg_stride!==batch_stride ||
   cfg_screen_width!==batch_screen_width || cfg_screen_height!==batch_screen_height)
   $fatal(1,"bad cfg snapshot");
  check_event({(cmd_flush?8'h03:8'h01),24'b0,cfg_tile_y,cfg_tile_x});
  mg_delay=fast?1:2+(lfsr[9:6]);
 end
 if(target_done_valid&&target_done_ready)begin
  target_done_valid<=0;
  active_tile=!active_tile;
 end
 if(out_valid&&out_ready)begin
  if(!active_tile || waiting_core)$fatal(1,"output outside loaded tile");
  check_event({8'h02,19'b0,out_idx,out_data});
  if(out_idx==19)begin core_delay=fast?1:2+lfsr[13:10];waiting_core=1;end
 end
 if(core_done_valid&&core_done_ready)begin core_done_valid<=0;waiting_core=0;end
end
initial begin
 if($value$plusargs("SEED=%d",seed))lfsr=seed;
 rv=$value$plusargs("INPUT=%s",input_path);
 rv=$value$plusargs("EXPECTED=%s",expected_path);
 fi=$fopen(input_path,"r");fe=$fopen(expected_path,"r");
 if(!fi||!fe)$fatal(1,"vector files missing");
 repeat(4)@(negedge clk);reset=0;
 while(!$feof(fi))begin
  rv=$fscanf(fi,"%h %h %h %h %d %d\n",batch_fb_base,batch_stride,
   batch_screen_width,batch_screen_height,n,expected_error);
  if(rv==6)begin
   @(negedge clk);batch_valid=1;
   do @(posedge clk);while(!batch_ready);
   @(negedge clk);batch_valid=0;
   for(k=0;k<n;k=k+1)begin
    rv=$fscanf(fi,"%h\n",value);
    repeat((lfsr[7:6]))@(negedge clk);
    in_data=value;in_last=k==n-1;in_valid=1;
    do @(posedge clk);while(!in_ready);
    @(negedge clk);in_valid=0;
   end
   do @(posedge clk);while(!(batch_done_valid&&batch_done_ready));
   if(batch_done_error!==expected_error[0])$fatal(1,"bad batch status");
   check_event({8'h03,55'b0,batch_done_error});
   @(negedge clk);
  end
 end
 rv=$fscanf(fe,"%h\n",expected);
 if(rv==1)$fatal(1,"missing events");
 $display("PASS scheduler MAX=%0d metadata=%0d seed=%0d cycles=%0d descriptor_reads=%0d metadata_scans=%0d events=%0d",MAX_SPRITES,USE_METADATA,seed,cycles,scanned,meta_scanned,events);
 for(si=0;si<16;si=si+1)$display("STATE %0d cycles=%0d",si,state_cycles[si]);
 $finish;
end
endmodule
