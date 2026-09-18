`timescale 1ns/1ps
module tb_bridge_stream;
parameter BUFFERED=0;
reg narrow_complete=0;
reg clk=0,reset=1;always #5 clk=~clk;
reg [31:0] e_awaddr=0,e_wdata=0;reg [7:0] e_awlen=0;
reg [3:0] e_wstrb=0;reg e_awvalid=0,e_wvalid=0,e_wlast=0,e_bready=0;
wire e_awready,e_wready,e_bvalid;wire [1:0] e_bresp;
wire [31:0] s_awaddr;wire [7:0] s_awlen;wire [2:0] s_awsize;
wire [127:0] s_wdata;wire [15:0] s_wstrb;wire s_awvalid,s_wvalid,s_wlast,s_bready;
reg s_bvalid=0;reg [1:0] s_bresp=0;
reg [15:0] random_bits=16'hba57;always @(posedge clk)random_bits<={random_bits[14:0],random_bits[15]^random_bits[13]^random_bits[12]^random_bits[10]};
reg random_stalls=0;
reg active=0;integer delay_b=0,beat=0,owed=0,addr=0;
wire s_awready=!active&&!s_bvalid&&delay_b==0&&(!random_stalls||random_bits[1]);
wire s_wready=active&&(!random_stalls||random_bits[2]);
reg [7:0] mem[0:4095],expected[0:4095];
reg [1:0] next_response=0;
integer b_seen=0;reg [1:0] responses[0:2047];
axi_bridge_128 dut(.clk(clk),.reset(reset),
 .e_awaddr(e_awaddr),.e_awlen(e_awlen),.e_awvalid(e_awvalid),.e_awready(e_awready),
 .e_wdata(e_wdata),.e_wstrb(e_wstrb),.e_wlast(e_wlast),.e_wvalid(e_wvalid),.e_wready(e_wready),
 .e_bresp(e_bresp),.e_bvalid(e_bvalid),.e_bready(e_bready),
 .e_araddr(32'b0),.e_arlen(8'b0),.e_arvalid(1'b0),.e_arready(),.e_rdata(),.e_rresp(),.e_rlast(),.e_rvalid(),.e_rready(1'b1),
 .s_awaddr(s_awaddr),.s_awlen(s_awlen),.s_awsize(s_awsize),.s_awvalid(s_awvalid),.s_awready(s_awready),
 .s_wdata(s_wdata),.s_wstrb(s_wstrb),.s_wlast(s_wlast),.s_wvalid(s_wvalid),.s_wready(s_wready),
 .s_bresp(s_bresp),.s_bvalid(s_bvalid),.s_bready(s_bready),
 .s_araddr(),.s_arlen(),.s_arsize(),.s_arvalid(),.s_arready(1'b1),.s_rdata(128'b0),.s_rresp(2'b0),.s_rlast(1'b0),.s_rvalid(1'b0),.s_rready());
reg stalled_w=0,stalled_aw=0,stalled_b=0;
reg [144:0] held_w;reg [42:0] held_aw;reg [1:0] held_b;
always @(posedge clk)if(!reset)begin
 if(e_awvalid&&e_awready)narrow_complete<=0;
 if(e_wvalid&&e_wready&&e_wlast)narrow_complete<=1;
 if(BUFFERED&&s_awvalid&&!narrow_complete)$fatal(1,"DDR write port claimed before burst data is ready");
 if(BUFFERED&&active&&!s_wvalid)$fatal(1,"gap inside buffered wide write burst");
 if(stalled_w&&(!s_wvalid||{s_wlast,s_wstrb,s_wdata}!==held_w))$fatal(1,"W payload changed under backpressure");
 if(stalled_aw&&(!s_awvalid||{s_awsize,s_awlen,s_awaddr}!==held_aw))$fatal(1,"AW payload changed under backpressure");
 if(stalled_b&&(!e_bvalid||e_bresp!==held_b))$fatal(1,"B payload changed under backpressure");
 stalled_w<=s_wvalid&&!s_wready;held_w<={s_wlast,s_wstrb,s_wdata};
 stalled_aw<=s_awvalid&&!s_awready;held_aw<={s_awsize,s_awlen,s_awaddr};
 stalled_b<=e_bvalid&&!e_bready;held_b<=e_bresp;
 if(s_bvalid&&s_bready)s_bvalid<=0;
 if(e_bvalid&&e_bready)begin responses[b_seen]<=e_bresp;b_seen<=b_seen+1;end
 if(delay_b>0)begin delay_b<=delay_b-1;if(delay_b==1)begin s_bvalid<=1;s_bresp<=next_response;end end
 if(s_awvalid&&s_awready)begin
  if(s_awsize!=4||s_awaddr[3:0]!=0)$fatal(1,"wide AW alignment/size");
  active<=1;addr<=s_awaddr;owed<=s_awlen+1;beat<=0;
 end
 if(s_wvalid&&s_wready)begin
  if(s_wlast!=(beat==owed-1))$fatal(1,"wide WLAST");
  for(integer j=0;j<16;j=j+1)if(s_wstrb[j])mem[addr+j]<=s_wdata[j*8+:8];
  addr<=addr+16;beat<=beat+1;
  if(s_wlast)begin active<=0;delay_b<=19;end
 end
end
integer input_stalls=0;
task send_write(input integer off,n);
 integer k,j;
 begin
  @(negedge clk);e_awaddr=256+off;e_awlen=n-1;e_awvalid=1;
  @(posedge clk);while(!e_awready)@(posedge clk);
  @(negedge clk);e_awvalid=0;
  for(k=0;k<n;k=k+1)begin
   e_wdata=32'hac120000+k*32'h10307;e_wstrb=random_stalls?(k%16):15;e_wlast=k==n-1;e_wvalid=1;
   for(j=0;j<4;j=j+1)if(e_wstrb[j])expected[256+off+k*4+j]=e_wdata[j*8+:8];
   @(posedge clk);while(!e_wready)begin input_stalls=input_stalls+1;@(posedge clk);end
   @(negedge clk);e_wvalid=0;
   if(random_stalls&&random_bits[3:0]==0)repeat(2)@(negedge clk);
  end
  e_wlast=0;
 end
endtask
integer i,n,off,previous;
initial begin
 repeat(4)@(negedge clk);reset=0;
 for(i=0;i<4096;i=i+1)begin mem[i]=8'h5a;expected[i]=8'h5a;end
 send_write(0,64);
 if(input_stalls!=0)$fatal(1,"packing bubbles with an always-ready DDR slave: %0d",input_stalls);
 repeat(40)@(negedge clk);e_bready=1;wait(b_seen==1);@(negedge clk);e_bready=0;
 random_stalls=1;
 for(off=0;off<16;off=off+4)for(n=1;n<=256;n=n+1)begin
  for(i=0;i<4096;i=i+1)begin mem[i]=8'h5a;expected[i]=8'h5a;end
  previous=b_seen;next_response=n%4;
  send_write(off,n);
  repeat(40)@(negedge clk);e_bready=1;wait(b_seen==previous+1);@(negedge clk);e_bready=0;
  if(responses[previous]!==next_response)$fatal(1,"B response lost");
  for(i=0;i<4096;i=i+1)if(mem[i]!==expected[i])$fatal(1,"off=%0d n=%0d byte=%0d got=%h expected=%h",off,n,i,mem[i],expected[i]);
 end
 // Hold the first response, then consume it while the second replaces it.
 random_stalls=0;previous=b_seen;next_response=0;send_write(0,4);wait(e_bvalid);@(negedge clk);
 next_response=2;send_write(8,1);wait(s_bvalid);@(negedge clk);e_bready=1;
 wait(b_seen==previous+2);@(negedge clk);
 if(responses[previous]!==0||responses[previous+1]!==2)$fatal(1,"simultaneous B consume/replace lost response");
 $display("PASS: zero packing bubbles, 1024 write bursts, all lanes/lengths/strobes, AW/W/B stalls and simultaneous B replacement");$finish;
end
initial begin #100000000;$fatal(1,"timeout");end
endmodule
