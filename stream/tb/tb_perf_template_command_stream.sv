`timescale 1ns/1ps
module tb_perf_template_command_stream;
parameter RUN_LIMIT=6360;
parameter PREFETCH=0;
parameter FIXED_DELAY=0;
parameter INJECT_ERROR=0;
reg clk=0;always #5 clk=~clk;
reg reset=1,sprite_valid=0;wire sprite_ready;
reg signed [15:0] sprite_origin_x=0,sprite_origin_y=0;
reg [4:0] sprite_angle_index=0;reg [1:0] sprite_color=0;reg [31:0] sprite_dst_base=32'h100000;
wire rom_req_valid;reg rom_req_ready=0;wire [31:0] rom_req_addr;
reg rom_rsp_valid=0;reg [63:0] rom_rsp_data=0;
wire cmd_valid;reg cmd_ready=0;
wire signed [15:0] cmd_origin_x,cmd_origin_y,cmd_dx,cmd_dy;
wire [6:0] cmd_len;wire [31:0] cmd_payload_addr,cmd_dst_base;
wire [1:0] cmd_color;wire cmd_key_en;wire [23:0] cmd_key_rgb;
reg span_done_valid=0,span_done_error=0;wire done_valid,done_error;
perf_template_command_stream #(.RUN_LIMIT(RUN_LIMIT),.PREFETCH(PREFETCH)) dut(.*);
reg [7:0] rom[0:8191];
integer expected_dx[0:10000],expected_dy[0:10000],expected_len[0:10000],expected_addr[0:10000];
integer expected_id[0:65535];
integer a,ox,oy,color,expected_count,actual_count,ignored,id_count,cycles=0,delay_left=0;
integer rng=123,seed=123,total_commands=0,total_sprites=0,total_ids=0;
integer input_file,oracle_file;reg [1023:0] rompath,oraclepath;
reg sprite_done_seen=0,holding=0;reg [161:0] held;
integer run_requests=0,cross_requests=0,overlap_reads=0;
integer state_cycles[0:15];
reg span_outstanding=0;
reg error_returned=0;
always @(negedge clk)if(!reset)begin
 rom_req_ready=FIXED_DELAY!=0 || $unsigned($random(rng))%4!=0;
 cmd_ready=FIXED_DELAY!=0 || $unsigned($random(rng))%3!=0;
end
always @(posedge clk)begin
 cycles=cycles+1;if(cycles>500000)$fatal(1,"timeout");
 if(reset)rom_rsp_valid<=0;
 else begin
  state_cycles[dut.state]=state_cycles[dut.state]+1;
  if(span_done_valid)begin span_outstanding=0;if(span_done_error)error_returned=1;end
  rom_rsp_valid<=rom_req_valid&&rom_req_ready;
  if(rom_req_valid&&rom_req_ready)begin
   if(rom_req_addr*8>=RUN_LIMIT)$fatal(1,"ROM read escaped template bounds");
   for(integer j=0;j<8;j=j+1)rom_rsp_data[j*8+:8]<=rom[rom_req_addr*8+j];
   if(dut.state==6)run_requests=run_requests+1;
   if(span_outstanding)overlap_reads=overlap_reads+1;
   if(dut.state==8)cross_requests=cross_requests+1;
  end
  if(holding && (!cmd_valid||{cmd_origin_x,cmd_origin_y,cmd_dx,cmd_dy,cmd_len,cmd_payload_addr,cmd_dst_base,cmd_color,cmd_key_en,cmd_key_rgb}!==held))$fatal(1,"command changed under backpressure");
  holding=cmd_valid&&!cmd_ready;
  held={cmd_origin_x,cmd_origin_y,cmd_dx,cmd_dy,cmd_len,cmd_payload_addr,cmd_dst_base,cmd_color,cmd_key_en,cmd_key_rgb};
  span_done_valid<=0;
  if(delay_left>0)begin delay_left=delay_left-1;if(delay_left==0)span_done_valid<=1;end
  if(cmd_valid&&cmd_ready)begin
   if(span_outstanding || error_returned)$fatal(1,"command reordered before span completion or after error");
   span_outstanding=1;
   if(actual_count>=expected_count)$fatal(1,"extra command");
   if($signed(cmd_origin_x)!=ox || $signed(cmd_origin_y)!=oy || $signed(cmd_dx)!=expected_dx[actual_count] || $signed(cmd_dy)!=expected_dy[actual_count] || cmd_len!==expected_len[actual_count] || cmd_payload_addr!==expected_addr[actual_count])
    $fatal(1,"run mismatch a=%d n=%d got dx/dy/len/addr=%d/%d/%d/%d expected=%d/%d/%d/%d",a,actual_count,$signed(cmd_dx),$signed(cmd_dy),cmd_len,cmd_payload_addr,expected_dx[actual_count],expected_dy[actual_count],expected_len[actual_count],expected_addr[actual_count]);
   if(cmd_color!==color||cmd_dst_base!==32'h100000||cmd_key_en!==0)$fatal(1,"sprite metadata mismatch");
   for(integer j=0;j<cmd_len;j=j+1)begin
    if(rom[cmd_payload_addr+j]!==expected_id[id_count])$fatal(1,"ID byte payload mismatch");
    id_count=id_count+1;
   end
   actual_count=actual_count+1;total_commands=total_commands+1;
   delay_left=FIXED_DELAY!=0?FIXED_DELAY:2+$unsigned($random(rng))%13;
   if(INJECT_ERROR!=0)span_done_error=1;
  end
  if(done_valid)begin
   if(INJECT_ERROR!=0)begin
    if(!done_error||!error_returned||span_outstanding)$fatal(1,"span error lost or early termination");
    $display("PASS parser injected span error drained, prefetch=%d",PREFETCH);$finish;
   end
   if(done_error||actual_count!=expected_count||delay_left!=0||span_outstanding)$fatal(1,"early/error/incomplete sprite");
   sprite_done_seen=1;
  end
 end
end
initial begin
 for(integer s=0;s<16;s=s+1)state_cycles[s]=0;
 if(!$value$plusargs("ROM=%s",rompath)||!$value$plusargs("ORACLE=%s",oraclepath))$fatal(1,"missing fixtures");
 if($value$plusargs("SEED=%d",seed))begin end rng=seed;
 $readmemh(rompath,rom);
 oracle_file=$fopen(oraclepath,"r");if(!oracle_file)$fatal(1,"oracle open");
 repeat(4)@(negedge clk);reset=0;
 while(!$feof(oracle_file))begin
  ignored=$fscanf(oracle_file,"%d %d %d %d %d\n",a,ox,oy,color,expected_count);
  if(ignored!=5)$fatal(1,"bad oracle sprite");
  id_count=0;
  for(integer k=0;k<expected_count;k=k+1)begin
   ignored=$fscanf(oracle_file,"%d %d %d %d\n",expected_dx[k],expected_dy[k],expected_len[k],expected_addr[k]);
   if(ignored!=4)$fatal(1,"bad oracle command");
   for(integer j=0;j<expected_len[k];j=j+1)begin ignored=$fscanf(oracle_file,"%d\n",expected_id[id_count]);id_count=id_count+1;end
  end
  total_ids=total_ids+id_count;id_count=0;actual_count=0;sprite_done_seen=0;
  @(negedge clk);sprite_origin_x=ox;sprite_origin_y=oy;sprite_angle_index=a;sprite_color=color;sprite_valid=1;
  do @(posedge clk);while(!sprite_ready);
  @(negedge clk);sprite_valid=0;
  wait(sprite_done_seen);total_sprites=total_sprites+1;
 end
 if(cross_requests==0)$fatal(1,"no cross-word header exercised");
 if(PREFETCH!=0 && overlap_reads==0)$fatal(1,"no lookahead exercised");
 if(PREFETCH==0 && overlap_reads!=0)$fatal(1,"fallback unexpectedly prefetched");
 repeat(3)@(negedge clk);
 $display("METRIC prefetch=%0d delay=%0d cycles=%0d overlap_reads=%0d",PREFETCH,FIXED_DELAY,cycles,overlap_reads);
 for(integer s=0;s<15;s=s+1)$display("STATE %0d cycles=%0d",s,state_cycles[s]);
 $display("PASS parser seed=%d sprites=%d commands=%d IDs=%d run_headers=%d cross_word=%d",seed,total_sprites,total_commands,total_ids,run_requests,cross_requests);
 $finish;
end
endmodule
