`timescale 1ns/1ps
// Full RGB stream across repeated flips and missed presentation deadlines.
// Models a writer that commits only after its delayed DDR response, then posts
// the APB present mailbox as firmware does. The separate affine/bridge test
// checks that real engine completion cannot precede that response.
module tb_video_present;
localparam FB0=32'h100000,FB1=32'h200000,FB2=32'h400000;
reg clk=0,pixel_clk=0,reset=1;
always #5 clk=~clk;
always #6.734 pixel_clk=~pixel_clk;
reg [7:0] paddr=0;reg psel=0,penable=0,pwrite=0;reg [31:0] pwdata=0;
wire [31:0] prdata,araddr;wire pslverror,arvalid,rready,de,hs,vs;
wire [7:0] arlen;wire [2:0] arsize;wire [23:0] rgb;
`ifndef VIDEO_TEST_BANKS
 `define VIDEO_TEST_BANKS 4
`endif
`ifndef VIDEO_TEST_STALL
 `define VIDEO_TEST_STALL 0
`endif
integer stall_left=0,stalls=0;
parameter BANKS=`VIDEO_TEST_BANKS, STALL_CYCLES=`VIDEO_TEST_STALL;
reg active=0;reg [31:0] address;reg [7:0] beat=0,burst_last=0;
reg [15:0] rng=16'hb721;reg rv=0;reg [127:0] data;
wire arready=!active && rng[0];
integer generation[0:2],intended[0:2];
integer writing=-1,requests=0,checked=0,displayed=0;
function automatic [23:0] pixel(input integer bank,gen,row,col);
 pixel={8'(gen*31+bank*7),8'(row^(col>>2)),8'(col^(row*13))};
endfunction
function automatic integer bank_of(input [31:0] addr);
 bank_of=addr>=FB2?2:addr>=FB1?1:0;
endfunction
function automatic [31:0] base_of(input integer bank);
 base_of=bank==2?FB2:bank==1?FB1:FB0;
endfunction
function automatic [127:0] memory_word(input [31:0] addr);
 integer bank,off,row,col,j;
 begin
  bank=bank_of(addr);off=addr-base_of(bank);row=off/2560;col=off%2560/4;
  for(j=0;j<4;j=j+1)memory_word[j*32+:32]={8'hff,pixel(bank,generation[bank],row,col+j)};
 end
endfunction
video_scanout #(.LINE_BANKS(BANKS)) dut(.clk(clk),.reset(reset),.ddr_ready(1'b1),.pixel_clk(pixel_clk),.video_locked(1'b1),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),.prdata(prdata),.pslverror(pslverror),
 .araddr(araddr),.arlen(arlen),.arsize(arsize),.arvalid(arvalid),.arready(arready),
 .rdata(data),.rresp(2'b0),.rlast(beat==burst_last),.rvalid(rv),.rready(rready),.rgb(rgb),.hs(hs),.vs(vs),.de(de));
always @(posedge clk) begin
 rng<={rng[14:0],rng[15]^rng[13]^rng[12]^rng[10]};
 if(!reset)begin
  if(stall_left>0)stall_left<=stall_left-1;
  if(arvalid&&arready)begin
   if((arlen!=15&&arlen!=31)||arsize!=4||araddr[3:0]||({1'b0,araddr[11:0]}+(arlen+1)*16)>4096)$fatal(1,"invalid scan burst");
   if(bank_of(araddr)==writing)$fatal(1,"scanout reads unfinished back buffer");
   address<=araddr;burst_last<=arlen;beat<=0;active<=1;
   // An occasional 80 us controller/CPU arbitration pause crosses one source
   // line request period. Prefetch must keep all requests and show exact RGB.
   if(STALL_CYCLES && (araddr-base_of(bank_of(araddr)))==96*2560)begin
    stall_left<=STALL_CYCLES;stalls<=stalls+1;
   end
  end
  if(active&&!rv&&rng[1]&&stall_left==0)begin rv<=1;data<=memory_word(address+beat*16);end
  if(rv&&rready)begin rv<=0;if(beat==burst_last)active<=0;else beat<=beat+1;end
 end
end
task wr(input [7:0] addr,input [31:0] value);
 begin
  @(negedge clk);paddr=addr;pwdata=value;psel=1;pwrite=1;penable=0;
  @(negedge clk);penable=1;
  @(posedge clk);if(pslverror)$fatal(1,"APB rejection");
  @(negedge clk);psel=0;pwrite=0;penable=0;
 end
endtask
task present(input integer bank);
 begin
  wr(8'h08,base_of(bank));wr(8'h0c,1);requests=requests+1;
  wait(!dut.pending);
  if(dut.front_base!=base_of(bank))$fatal(1,"ack precedes flip");
 end
endtask
// Check the complete doubled raster, including both copies of every source row.
integer px,py,bank,gen,previous_lines;reg [31:0] old_front;reg old_ack,old_reset;
always @(posedge pixel_clk)begin
 px=dut.x;py=dut.y;old_front=dut.front_base;old_ack=dut.ack_pixel;old_reset=dut.pixel_reset;
 #1;
 if(!reset&&!old_reset)begin
  if((old_front!=dut.front_base||old_ack!=dut.ack_pixel)&&(px!=0||py!=720))$fatal(1,"flip outside VBlank");
  if(de!==(px<1280&&py<720))$fatal(1,"DE timing");
  if(hs!== (px>=1390&&px<1430)||vs!==(py>=725&&py<730))$fatal(1,"sync timing");
  if(de&&dut.enabled)begin
   if(px==0&&py==0)begin
    if(displayed>0&&dut.lines-previous_lines!=360)$fatal(1,"expected exactly 360 source rows per display frame, got %0d",dut.lines-previous_lines);
    previous_lines=dut.lines;bank=bank_of(dut.front_base);gen=intended[bank];displayed=displayed+1;end
   if(rgb!==pixel(bank,gen,py/2,px/2))$fatal(1,"RGB mismatch x=%0d y=%0d bank=%0d gen=%0d got=%h expected=%h",px,py,bank,gen,rgb,pixel(bank,gen,py/2,px/2));
   checked=checked+1;
  end
 end
end
integer i,b,front,next,last_bank;
initial begin
 generation[0]=1;generation[1]=0;intended[0]=1;intended[1]=0;
 generation[2]=0;intended[2]=0;
 repeat(12)@(negedge clk);reset=0;
 present(0);
 b=1;last_bank=0;
 for(i=2;i<=10;i=i+1)begin
  writing=b;
  if(base_of(b)==dut.front_base||(dut.pending&&base_of(b)==dut.next_base))$fatal(1,"renderer owns front or queued buffer");
  // Alternate quick renders and 23 ms work: miss deadlines without tearing.
  if(i%2==0)repeat(2300000)@(negedge clk);else repeat(17321)@(negedge clk);
  generation[b]=i;intended[b]=i;writing=-1;
  wait(!dut.pending);
  if(dut.front_base!=base_of(last_bank))$fatal(1,"ack before frame visible");
  front=bank_of(dut.front_base);next=-1;
  for(integer j=0;j<3;j=j+1)if(j!=front&&j!=b)next=j;
  if(next<0)$fatal(1,"no free buffer");
  wr(8'h08,base_of(b));wr(8'h0c,1);requests=requests+1;
  last_bank=b;b=next;
 end
 wait(!dut.pending);
 wait(dut.y==719&&dut.x==1649);@(negedge pixel_clk);
 if(dut.underflows||dut.errors||checked<7*1280*720)$fatal(1,"insufficient coverage or video error");
 if(STALL_CYCLES && stalls<5)$fatal(1,"insufficient DDR latency coverage");
 $display("DDR latency pauses=%0d max_fetch_cycles=%0d banks=%0d",stalls,dut.max_fetch_cycles,BANKS);
 $display("TB_VIDEO_PRESENT_PASS pixels=%0d displayed=%0d flips=%0d underflow=%0d axi=%0d",checked,displayed,requests,dut.underflows,dut.errors);
 $finish;
end
initial begin #200000000;$fatal(1,"presentation timeout");end
endmodule
