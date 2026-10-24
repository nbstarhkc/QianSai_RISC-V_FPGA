`timescale 1ns/1ps
module tb_perf_tuple_rom_decoder;
reg clk=0;always #5 clk=~clk;
reg reset=1,req_valid=0;wire req_ready;reg [31:0] req_addr=0;reg [1:0] req_color=0;
wire rsp_valid;wire [63:0] rsp_data;
wire id_req_valid;reg id_req_ready=0;wire [31:0] id_req_addr;
reg id_rsp_valid=0;reg [63:0] id_rsp_data=0;
reg cfg_valid=0;wire cfg_ready;reg [7:0] cfg_tuple_id=0;reg [1:0] cfg_color=0;reg [31:0] cfg_argb=0;wire fault;
perf_tuple_rom_decoder dut(.*);
reg [7:0] ids[0:4095];reg [31:0] colors[0:115];
integer seed=123,rng=123,requests=0,responses=0,cycles=0,consecutive=0,max_consecutive=0;
reg expected_valid=0;reg [63:0] expected_data=0;
function [31:0] color(input integer id,c);
 begin
  // Deliberately different RGB channels for each color, NOT a tint/alpha proxy.
  if(id==0)color=0;
  else color={8'(1+(id*13+c*17)%255),8'(id*29+c*61),8'(id*47+c*19),8'(id*7+c*97)};
 end
endfunction
always @(posedge clk)begin
 cycles=cycles+1;if(cycles>20000)$fatal(1,"timeout");
 if(reset)begin id_rsp_valid<=0;expected_valid=0;end
 else begin
  if(rsp_valid!==expected_valid)$fatal(1,"not exactly one cycle latency");
  if(expected_valid)begin
   if(rsp_data!==expected_data)$fatal(1,"tuple/color/order mismatch got=%h expected=%h",rsp_data,expected_data);
   responses=responses+1;consecutive=consecutive+1;
   if(consecutive>max_consecutive)max_consecutive=consecutive;
  end else consecutive=0;
  if(cfg_ready && (req_valid||dut.pending))$fatal(1,"unsafe palette update accepted");
  if(id_req_valid!==req_valid||req_ready!==id_req_ready)$fatal(1,"ready/valid mismatch");
  expected_valid=req_valid&&req_ready;
  id_rsp_valid<=id_req_valid&&id_req_ready;
  if(expected_valid)begin
   if(id_req_addr!==req_addr/4)$fatal(1,"wrong packed ID word address");
   expected_data={color(ids[req_addr*2+1],req_color),color(ids[req_addr*2],req_color)};
   for(integer j=0;j<8;j=j+1)id_rsp_data[j*8+:8]<=ids[id_req_addr*8+j];
   requests=requests+1;
  end
 end
end
initial begin
 if($value$plusargs("SEED=%d",seed))begin end rng=seed;
 for(integer i=0;i<4096;i=i+1)ids[i]=(i*7+i/8)%29;
 repeat(3)@(negedge clk);reset=0;
 for(integer i=0;i<29;i=i+1)for(integer c=0;c<4;c=c+1)begin
  @(negedge clk);cfg_valid=1;cfg_tuple_id=i;cfg_color=c;cfg_argb=color(i,c);
  if(!cfg_ready)$fatal(1,"palette configuration not ready");
 end
 @(negedge clk);cfg_valid=0;
 for(integer i=0;i<3000;i=i+1)begin
  @(negedge clk);
  id_req_ready=(i<200)||($unsigned($random(rng))%4!=0);
  // Stable offered requests through stalls, color can change every accepted cycle.
  if(!req_valid||req_ready)begin
   req_valid=(i<200)||($unsigned($random(rng))%4!=0);
   req_addr=$unsigned($random(rng))%2048;req_color=$random(rng);
  end
  // An illegal concurrent configuration offer must never overwrite a palette.
  cfg_valid=req_valid;cfg_tuple_id=7;cfg_color=2;cfg_argb=32'hdeadbeef;
 end
 @(negedge clk);req_valid=0;cfg_valid=0;
 repeat(4)@(negedge clk);
 if(fault||requests!=responses||max_consecutive<100)$fatal(1,"decoder fault/drop/throughput");
 // Out-of-range IDs retain valid and produce zero in the affected lane.
 ids[0]=29;ids[1]=255;
 @(negedge clk);req_addr=0;req_color=0;req_valid=1;id_req_ready=1;
 // Oracle for invalid IDs is zero, independently of palette contents.
 @(posedge clk);#1;expected_data=0;
 @(negedge clk);req_valid=0;
 repeat(3)@(negedge clk);
 if(!fault)$fatal(1,"missing invalid-ID fault");
 reset=1;@(negedge clk);reset=0;repeat(2)@(negedge clk);
 if(fault)$fatal(1,"reset failed to clear fault");
 $display("PASS tuple seed=%0d requests=%0d responses=%0d consecutive=%0d palette_bytes=464",seed,requests,responses,max_consecutive);
 $finish;
end
endmodule
