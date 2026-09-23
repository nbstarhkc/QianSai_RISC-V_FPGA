`timescale 1ns/1ps
module tb_sprite_cache;
reg clk=0;always #5 clk=~clk;
reg reset=1,start=0,force_reload=0;
reg [31:0] source;
reg [6:0] width=32,height=32;
wire ready,error;
wire [31:0] hits,misses,araddr;
wire [7:0] arlen;
wire arvalid,rready;
reg arready=0,rvalid=0,rlast=0;
reg [31:0] rdata;
reg [1:0] rresp=0;
reg sample_valid=0;
reg signed [31:0] sample_u=0,sample_v=0;
wire pixel_valid;
wire [31:0] pixel;
reg sample_valid_b=0;
reg signed [31:0] sample_u_b=0,sample_v_b=0;
wire pixel_valid_b;
wire [31:0] pixel_b;
sprite_cache dut(.*);
integer beat=0,left=0,requests=0,cycles=0;
reg [31:0] cursor=0;
reg active=0,inject_error=0;
function [31:0] contents(input [31:0] address);
 contents=32'hff000000|((address>>2)*32'h19375&32'h00ffffff);
endfunction
always @(negedge clk)begin
 cycles=cycles+1;
 arready=!active;
 if(!active&&arvalid&&arready)begin
  active=1;cursor=araddr;left=arlen+1;beat=0;requests=requests+1;
 end
 rvalid=active&&(cycles%5!=0);
 rdata=contents(cursor);rresp=(inject_error&&beat==2)?2'b10:0;
 rlast=active&&left==1;
end
always @(posedge clk)if(rvalid&&rready)begin
 cursor=cursor+4;left=left-1;beat=beat+1;if(left==0)active=0;
end
task load(input integer id,input integer w,input integer h,input bit flush,input bit want_error);
 integer timeout;
 begin
  @(negedge clk);source=32'h00800000+id*16384;width=w;height=h;force_reload=flush;start=1;
  @(negedge clk);start=0;force_reload=0;timeout=0;
  while(!ready)begin @(negedge clk);timeout=timeout+1;if(timeout>10000)$fatal(1,"preload timeout");end
  if(error!==want_error)$fatal(1,"unexpected preload error");
 end
endtask
task sample(input integer x,input integer y);
 reg [31:0] expected;
 begin
  expected=(x<0||y<0||x>=width||y>=height)?0:contents(source+(y*width+x)*4);
  @(negedge clk);sample_u=x*65536+32768;sample_v=y*65536+32768;sample_valid=1;
  @(negedge clk);sample_valid=0;
  while(!pixel_valid)@(negedge clk);
  if(pixel!==expected)$fatal(1,"cached pixel source=%h xy=%0d,%0d got=%h expected=%h",source,x,y,pixel,expected);
 end
endtask
// Both ports at once: lane A and lane B may sit anywhere in the same tile.
task sample2(input integer x0,input integer y0,input integer x1,input integer y1);
 reg [31:0] e0,e1;
 begin
  e0=(x0<0||y0<0||x0>=width||y0>=height)?0:contents(source+(y0*width+x0)*4);
  e1=(x1<0||y1<0||x1>=width||y1>=height)?0:contents(source+(y1*width+x1)*4);
  @(negedge clk);sample_u=x0*65536+32768;sample_v=y0*65536+32768;
                 sample_u_b=x1*65536+32768;sample_v_b=y1*65536+32768;
                 sample_valid=1;sample_valid_b=1;
  @(negedge clk);sample_valid=0;sample_valid_b=0;
  while(!(pixel_valid&&pixel_valid_b))@(negedge clk);
  if(pixel!==e0||pixel_b!==e1)
   $fatal(1,"dual sample src=%h A=%0d,%0d B=%0d,%0d got=%h/%h expected=%h/%h",
          source,x0,y0,x1,y1,pixel,pixel_b,e0,e1);
 end
endtask
integer i,old_requests;
initial begin
 repeat(4)@(negedge clk);reset=0;
 for(i=0;i<8;i=i+1)begin load(i,32,32,0,0);sample(0,0);sample(31,31);end
 old_requests=requests;
 for(i=0;i<8;i=i+1)begin load(i,32,32,0,0);sample(7,19);end
 if(requests!=old_requests||hits!=8||misses!=8)$fatal(1,"8 slots did not retain distinct textures");
 load(8,32,32,0,0);sample(31,31);
 old_requests=requests;
 for(i=1;i<9;i=i+1)begin load(i,32,32,0,0);sample(1,30);end
 if(requests!=old_requests)$fatal(1,"victim wrap corrupted a live slot");
 load(20,64,64,0,0);sample(63,63);sample(-1,0);sample(64,0);
 old_requests=requests;load(8,32,32,0,0);sample(31,31);
 if(requests!=old_requests)$fatal(1,"large tile evicted small tile");
 load(8,16,64,0,0);sample(15,63);
 old_requests=requests;load(1,32,32,1,0);
 if(requests==old_requests)$fatal(1,"force reload did not invalidate");
 inject_error=1;load(30,32,32,0,1);inject_error=0;
 if(active)$fatal(1,"error reported before read drained");
 load(30,32,32,0,0);sample(31,31);
 // Dual-port sampling on both small and large tiles, including out-of-range
 // lanes and lanes whose two coordinates live at opposite tile corners.
 for(i=0;i<8;i=i+1)begin load(i,32,32,0,0);sample2(0,0,31,31);sample2(7,19,0,31);sample2(-1,0,32,0);end
 load(21,64,64,0,0);sample2(0,0,63,63);sample2(63,0,0,63);sample2(64,0,1,1);
 $display("PASS: 8 cache slots, high slot addresses, victim wrap, large isolation, shape, invalidation and error recovery");
 $finish;
end
initial begin #30000000;$fatal(1,"global timeout");end
endmodule
