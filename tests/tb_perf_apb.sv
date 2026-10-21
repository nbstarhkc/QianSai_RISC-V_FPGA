`timescale 1ns/1ps
module tb_perf_apb;
reg clk=0,reset=1;
always #5 clk=~clk;
reg [31:0] events=0,pwdata=0;
reg [7:0] paddr=0;
reg psel=0,penable=0,pwrite=0;
wire [31:0] prdata;
wire pready,pslverror;
wire [3:0] depth_cfg_o; // depth-probe RW slot; this TB leaves it at the reset default
perf_monitor dut(.*, .lat_sum_i(28'h1234567), .lat_n_i(20'h12345), .lat_max_i(12'h456));
reg running=0;
reg [31:0] expected[0:31];
reg [31:0] elapsed=0;
integer k;
always @(posedge clk)begin
 if(reset||(psel&&penable&&pwrite&&pready&&paddr==4&&pwdata[0]))begin
  running<=!reset;elapsed<=0;
  for(k=0;k<32;k=k+1)expected[k]<=0;
 end else begin
  if(psel&&penable&&pwrite&&pready&&paddr==4)running<=0;
  if(running)begin
   elapsed<=elapsed+1;
   for(k=0;k<32;k=k+1)if(events[k])expected[k]<=expected[k]+1;
  end
 end
end
task apb(input bit wr,input [7:0] addr,input [31:0] data,output [31:0] got);
 integer wait_cycles;
 begin
  @(negedge clk);psel=1;penable=0;pwrite=wr;paddr=addr;pwdata=data;
  @(negedge clk);penable=1;wait_cycles=0;
  while(!pready)begin
   @(negedge clk);wait_cycles=wait_cycles+1;
   if(wait_cycles>160)$fatal(1,"APB timeout addr=%h",addr);
  end
  got=prdata;
  @(negedge clk);psel=0;penable=0;pwrite=0;
 end
endtask
reg [31:0] value;
task control(input bit start);
 begin apb(1,4,{31'b0,start},value);end
endtask
task check_frozen;
 integer i;
 begin
  apb(0,8,0,value);
  if(value!==elapsed)$fatal(1,"elapsed got=%h want=%h",value,elapsed);
  for(i=0;i<32;i=i+1)begin
   apb(0,8'h10+((i*13)%32)*4,0,value);
   if(value!==expected[(i*13)%32])
    $fatal(1,"counter %0d got=%h expected=%h",(i*13)%32,value,expected[(i*13)%32]);
  end
 end
endtask
integer i,j;
reg [31:0] before_read;
initial begin
 repeat(3)@(negedge clk);reset=0;
 apb(0,0,0,value);if(value!==32'h50455231)$fatal(1,"PER1 signature");
 apb(0,8'h94,0,value);if(value!==32'h01234567)$fatal(1,"lat_sum readback %h",value);
 apb(0,8'h98,0,value);if(value!==32'h00012345)$fatal(1,"lat_n readback %h",value);
 apb(0,8'h9c,0,value);if(value!==32'h00000456)$fatal(1,"lat_max readback %h",value);
 check_frozen();
 control(1);
 for(i=0;i<4096;i=i+1)begin
  for(j=0;j<32;j=j+1)events[j]=(i%(j+1))==0;
  @(negedge clk);
 end
 control(0);events=0;check_frozen();
 repeat(2)begin
  control(1);events='1;
  repeat(254)@(negedge clk);
  control(0);events=0;check_frozen();
 end
 control(1);events='1;
 repeat(8192)@(negedge clk);
 control(0);events=0;check_frozen();
 control(1);events='1;
 for(i=0;i<2048;i=i+1)begin
  j=(i*13)%32;before_read=expected[j];
  apb(0,8'h10+j*4,0,value);
  if(value<before_read||value>expected[j])$fatal(1,"incoherent live snapshot counter=%0d value=%h",j,value);
 end
 control(0);events=0;check_frozen();
 control(1);events=0;control(0);check_frozen();
 @(negedge clk);reset=1;@(negedge clk);reset=0;check_frozen();
 psel=1;penable=1;pwrite=1;paddr=8;#1;
 if(!pslverror)$fatal(1,"read-only register accepted write");
 pwrite=0;paddr=5;#1;if(!pslverror)$fatal(1,"unaligned read accepted");
 paddr=4;#1;if(pslverror)$fatal(1,"aligned read rejected");
 $display("PASS: PER1 APB waits, high words, carries, live snapshots, freeze/restart/reset and errors");$finish;
end
initial begin #2000000;$fatal(1,"PER1 global timeout");end
endmodule
