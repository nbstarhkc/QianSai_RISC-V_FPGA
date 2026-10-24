`timescale 1ns/1ps
module tb_perf_span_stream;
parameter MEM_PIXELS=2, OUTPUT_PIXELS=2;
reg clk=0;always #5 clk=~clk;
reg reset=1,cmd_valid=0;wire cmd_ready;
reg signed [15:0] cmd_origin_x=0,cmd_origin_y=0,cmd_dx=0,cmd_dy=0;
reg [6:0] cmd_len=0;reg [31:0] cmd_payload_addr=0,cmd_dst_base=32'h123400;
reg cmd_key_en=0;reg [23:0] cmd_key_rgb=24'h123456;
wire desc_valid;reg desc_ready=0;wire [31:0] desc_dst_addr;wire [6:0] desc_pixel_count;
wire mem_req_valid;reg mem_req_ready=0;wire [31:0] mem_req_addr;
reg mem_rsp_valid=0;reg [MEM_PIXELS*32-1:0] mem_rsp_data=0;
wire pix_valid;reg pix_ready=0;wire [31:0] pix_dst_addr;wire [63:0] pix_src_rgba;
wire [1:0] pix_pixel_count;wire [7:0] pix_wmask;wire pix_last,done_valid,done_error;
perf_span_stream #(.MEM_PIXELS(MEM_PIXELS),.OUTPUT_PIXELS(OUTPUT_PIXELS)) dut(.*);
reg [31:0] rom[0:8191];
integer rng=123,seed=123,cycles=0,commands=0,descs=0,pixels=0,reads=0,pairs=0;
integer n_expected=0,seen=0,req_seen=0,first_src=0,base_dst=0,expect_error=0;
integer desc_seen=0,done_seen=0,req_count,req_pix;
integer stall_run=0,force_open=0,consecutive=0,max_consecutive=0;
reg holding_pix=0,holding_desc=0,holding_req=0;
reg [107:0] held_pix;reg [38:0] held_desc;reg [31:0] held_req;
reg [7:0] expected_mask;
reg [31:0] expected_pixel;
always @(negedge clk)if(!reset)begin
 desc_ready=force_open || ($unsigned($random(rng))%4!=0);
 mem_req_ready=force_open || ($unsigned($random(rng))%5!=0);
 // Repeated 24-cycle total stalls exercise response buffering after requests.
 pix_ready=force_open || ((cycles%93>=24)&&($unsigned($random(rng))%3!=0));
end
always @(posedge clk)begin
 cycles=cycles+1;if(cycles>300000)$fatal(1,"timeout");
 if(reset)begin mem_rsp_valid<=0;holding_pix=0;holding_desc=0;holding_req=0;end
 else begin
  // True synchronous read, no response-ready: valid/data registered at request.
  mem_rsp_valid<=mem_req_valid&&mem_req_ready;
  if(mem_req_valid&&mem_req_ready)begin
   if(!desc_seen || req_seen>=n_expected)$fatal(1,"unexpected ROM request");
   req_pix=first_src+req_seen;
   if(mem_req_addr!==req_pix/MEM_PIXELS)$fatal(1,"ROM address got=%h expected=%h",mem_req_addr,req_pix/MEM_PIXELS);
   for(integer j=0;j<MEM_PIXELS;j=j+1)mem_rsp_data[j*32+:32]<=rom[mem_req_addr*MEM_PIXELS+j];
   req_count=(MEM_PIXELS==2&&OUTPUT_PIXELS==2&&req_pix%2==0&&n_expected-req_seen>=2)?2:1;
   req_seen=req_seen+req_count;reads=reads+1;
  end
  if(holding_pix && {pix_valid,pix_dst_addr,pix_src_rgba,pix_pixel_count,pix_wmask,pix_last}!==held_pix)$fatal(1,"pixel changed while stalled");
  holding_pix=pix_valid&&!pix_ready;
  held_pix={pix_valid,pix_dst_addr,pix_src_rgba,pix_pixel_count,pix_wmask,pix_last};
  if(holding_desc && {desc_dst_addr,desc_pixel_count}!==held_desc)$fatal(1,"descriptor changed while stalled");
  holding_desc=desc_valid&&!desc_ready;held_desc={desc_dst_addr,desc_pixel_count};
  if(holding_req && (!mem_req_valid||mem_req_addr!==held_req))$fatal(1,"request changed while stalled");
  holding_req=mem_req_valid&&!mem_req_ready;held_req=mem_req_addr;
  if(desc_valid&&desc_ready)begin
   if(desc_seen||n_expected==0||desc_dst_addr!==base_dst||desc_pixel_count!==n_expected)$fatal(1,"bad clipped descriptor got addr=%h count=%d expected addr=%h count=%d",desc_dst_addr,desc_pixel_count,base_dst,n_expected);
   desc_seen=1;descs=descs+1;
  end
  if(pix_valid&&pix_ready)begin
   if(!desc_seen||seen>=n_expected||pix_pixel_count<1||pix_pixel_count>OUTPUT_PIXELS||seen+pix_pixel_count>n_expected)$fatal(1,"unexpected pixel beat");
   if(pix_dst_addr!==base_dst+4*seen)$fatal(1,"byte destination/order mismatch");
   expected_mask=0;
   for(integer j=0;j<2;j=j+1)begin
    expected_pixel=(j<pix_pixel_count)?rom[first_src+seen+j]:0;
    if(pix_src_rgba[j*32+:32]!==expected_pixel)$fatal(1,"UV/source mismatch src=%d got=%h expected=%h",first_src+seen+j,pix_src_rgba[j*32+:32],expected_pixel);
    if(j<pix_pixel_count && expected_pixel[31:24]!=0 && !(cmd_key_en&&expected_pixel[23:0]==cmd_key_rgb))expected_mask[j*4+:4]=4'hf;
   end
   if(pix_wmask!==expected_mask)$fatal(1,"byte Wmask mismatch got=%h expected=%h",pix_wmask,expected_mask);
   if(pix_last!==(seen+pix_pixel_count==n_expected))$fatal(1,"last mismatch");
   seen=seen+pix_pixel_count;pixels=pixels+pix_pixel_count;
   if(pix_pixel_count==2)pairs=pairs+1;
   consecutive=consecutive+1;if(consecutive>max_consecutive)max_consecutive=consecutive;
  end else consecutive=0;
  if(done_valid)begin
   if(done_seen||done_error!==expect_error||seen!=n_expected||req_seen!=n_expected||desc_seen!=(n_expected!=0))$fatal(1,"completion mismatch");
   done_seen=1;
  end
 end
end
// Oracle enumerates original source pixels, clips each target independently;
// no reuse of DUT clipping equations, verifies exact UV skip and byte address.
task send(input integer ox,oy,dx,dy,len,src,keyen);
 integer x,y;
 begin
  repeat($unsigned($random(rng))%4)@(negedge clk);
  @(negedge clk);
  n_expected=0;seen=0;req_seen=0;desc_seen=0;done_seen=0;expect_error=(len<1||len>64);
  for(integer j=0;j<len;j=j+1)begin
   x=ox+dx+j;y=oy+dy;
   if(!expect_error&&x>=0&&x<640&&y>=0&&y<360)begin
    if(n_expected==0)begin first_src=src+j;base_dst=32'h123400+y*2560+x*4;end
    n_expected=n_expected+1;
   end
  end
  cmd_origin_x=ox;cmd_origin_y=oy;cmd_dx=dx;cmd_dy=dy;cmd_len=len;cmd_payload_addr=src;cmd_key_en=keyen;cmd_valid=1;
  do @(posedge clk);while(!cmd_ready);
  @(negedge clk);cmd_valid=0;
  wait(done_seen);commands=commands+1;
 end
endtask
initial begin
 if($value$plusargs("SEED=%d",seed))begin end rng=seed;
 for(integer i=0;i<8192;i=i+1)begin
  case(i%11)
   0:rom[i]=0;
   1:rom[i]=32'h00123457;
   2:rom[i]=32'hff123456;
   default:rom[i]={8'(1+i%255),24'(i*7919)};
  endcase
 end
 repeat(4)@(negedge clk);reset=0;
 send(0,0,0,0,1,0,0);send(0,0,0,0,1,1,0);
 send(-9,3,0,0,64,51,1);send(638,359,0,0,64,32,0);
 send(-64,1,0,0,64,128,1);send(-63,0,0,0,64,129,1);
 send(640,0,0,0,64,193,0);send(0,-1,0,0,64,256,0);send(0,360,0,0,64,256,0);
 send(-32768,32767,-32768,32767,64,300,0);
 send(32767,-32768,32767,-32768,64,300,0);
 send(32767,32767,-32768,-32767,64,301,1);
 send(0,0,0,0,0,400,0);send(0,0,0,0,65,400,0);
 for(integer i=0;i<700;i=i+1)begin
  send($unsigned($random(rng))%730-70,$unsigned($random(rng))%390-15,
       $unsigned($random(rng))%17-8,$unsigned($random(rng))%7-3,
       1+$unsigned($random(rng))%64,$unsigned($random(rng))%7000,$random(rng)&1);
 end
 force_open=1;
 send(30,100,0,0,64,1000,1);send(30,100,0,0,64,1001,1);
 if(MEM_PIXELS==2&&OUTPUT_PIXELS==2&&(pairs==0||max_consecutive<20))$fatal(1,"missing sustained pair throughput");
 repeat(5)@(negedge clk);
 $display("PASS span seed=%0d mem=%0d output=%0d commands=%0d descriptors=%0d pixels=%0d reads=%0d pairs=%0d max_consecutive_beats=%0d",seed,MEM_PIXELS,OUTPUT_PIXELS,commands,descs,pixels,reads,pairs,max_consecutive);
 $finish;
end
endmodule
