// tb_bridge_w2.sv — 64-bit 双像素写打包 vs 32-bit 单像素（像素语义）
`timescale 1ns/1ps
module tb_bridge_w2;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;
reg [31:0] e_awaddr=0; reg [7:0] e_awlen=0; reg e_awvalid=0;
wire e_awready;
reg [63:0] e_wdata=0; reg [7:0] e_wstrb=0; reg e_wlast=0; reg e_wvalid=0;
wire e_wready;
wire [1:0] e_bresp; wire e_bvalid; reg e_bready=1;
reg [31:0] e_araddr=0; reg [7:0] e_arlen=0; reg e_arvalid=0;
wire e_arready;
wire [63:0] e_rdata; wire [1:0] e_rresp; wire e_rlast; wire e_rvalid; reg e_rready=1;
wire [31:0] s_awaddr; wire [7:0] s_awlen; wire [2:0] s_awsize; wire s_awvalid; wire s_awready;
wire [127:0] s_wdata; wire [15:0] s_wstrb; wire s_wlast; wire s_wvalid; wire s_wready;
wire [1:0] s_bresp; wire s_bvalid; wire s_bready;
wire [31:0] s_araddr; wire [7:0] s_arlen; wire [2:0] s_arsize; wire s_arvalid; wire s_arready;
wire [127:0] s_rdata; wire [1:0] s_rresp; wire s_rlast; wire s_rvalid; wire s_rready;

axi_bridge_w2 dut(.clk(clk),.reset(reset),
 .e_fill(1'b0),.e_fill_color(32'b0),
 .e_awaddr(e_awaddr),.e_awlen(e_awlen),.e_awvalid(e_awvalid),.e_awready(e_awready),
 .e_wdata(e_wdata),.e_wstrb(e_wstrb),.e_wlast(e_wlast),.e_wvalid(e_wvalid),.e_wready(e_wready),
 .e_bresp(e_bresp),.e_bvalid(e_bvalid),.e_bready(e_bready),
 .e_araddr(e_araddr),.e_arlen(e_arlen),.e_arvalid(e_arvalid),.e_arready(e_arready),
 .e_rdata(e_rdata),.e_rresp(e_rresp),.e_rlast(e_rlast),.e_rvalid(e_rvalid),.e_rready(e_rready),
 .s_awaddr(s_awaddr),.s_awlen(s_awlen),.s_awsize(s_awsize),.s_awvalid(s_awvalid),.s_awready(s_awready),
 .s_wdata(s_wdata),.s_wstrb(s_wstrb),.s_wlast(s_wlast),.s_wvalid(s_wvalid),.s_wready(s_wready),
 .s_bresp(s_bresp),.s_bvalid(s_bvalid),.s_bready(s_bready),
 .s_araddr(s_araddr),.s_arlen(s_arlen),.s_arsize(s_arsize),.s_arvalid(s_arvalid),.s_arready(s_arready),
 .s_rdata(s_rdata),.s_rresp(s_rresp),.s_rlast(s_rlast),.s_rvalid(s_rvalid),.s_rready(s_rready));

// simple 128-bit slave with byte memory
localparam NB=4096;
reg [7:0] mem[0:NB-1];
reg [31:0] aw_a; reg [7:0] aw_n, aw_c; reg wact=0;
assign s_awready=1'b1; assign s_wready=1'b1; assign s_bvalid=0;
reg s_arready_r=1; assign s_arready=s_arready_r;
reg s_rvalid_r=0; assign s_rvalid=s_rvalid_r;
reg [127:0] s_rdata_r=0; assign s_rdata=s_rdata_r;
reg s_rlast_r=0; assign s_rlast=s_rlast_r;
reg [31:0] rar_a=0; reg [7:0] rar_n=0, rar_c=0; reg ract=0;
always @(posedge clk) begin
 if(s_arvalid&&s_arready) begin rar_a<=s_araddr; rar_n<=s_arlen+1; rar_c<=0; ract<=1; s_arready_r<=0; end
 if(ract && (!s_rvalid_r || s_rready)) begin
  s_rvalid_r<=1;
  s_rdata_r<={mem[(rar_a&32'hfff)+rar_c*16+15],mem[(rar_a&32'hfff)+rar_c*16+14],
              mem[(rar_a&32'hfff)+rar_c*16+13],mem[(rar_a&32'hfff)+rar_c*16+12],
              mem[(rar_a&32'hfff)+rar_c*16+11],mem[(rar_a&32'hfff)+rar_c*16+10],
              mem[(rar_a&32'hfff)+rar_c*16+9], mem[(rar_a&32'hfff)+rar_c*16+8],
              mem[(rar_a&32'hfff)+rar_c*16+7], mem[(rar_a&32'hfff)+rar_c*16+6],
              mem[(rar_a&32'hfff)+rar_c*16+5], mem[(rar_a&32'hfff)+rar_c*16+4],
              mem[(rar_a&32'hfff)+rar_c*16+3], mem[(rar_a&32'hfff)+rar_c*16+2],
              mem[(rar_a&32'hfff)+rar_c*16+1], mem[(rar_a&32'hfff)+rar_c*16]};
  s_rlast_r<=(rar_c==rar_n-1);
  if(rar_c==rar_n-1) begin ract<=0; s_arready_r<=1; end else rar_c<=rar_c+1;
 end else if(s_rvalid_r && s_rready) s_rvalid_r<=0;
end
integer i;
// ---- 读契约收集器：拍序 = 按 (起始字对位+字号)&3 与剩余字数推导 ----
integer rd_n=0; reg [31:0] rdq[0:255];
reg [31:0] rd_a; integer rd_i2; integer rd_words;
always @(posedge clk) begin
 if(e_rvalid&&e_rready) begin : rd_collect
   reg two; two = (((rd_a[3:2]+rd_i2[1:0])&2'd3)!=2'd3) && (rd_i2+1<rd_words);
   rdq[rd_n]=e_rdata[31:0]; rd_n=rd_n+1;
   if(two) begin rdq[rd_n]=e_rdata[63:32]; rd_n=rd_n+1; end
   rd_i2=rd_i2+(two?2:1);
 end
end
always @(posedge clk) begin
 if(s_awvalid&&s_awready) begin aw_a<=s_awaddr; aw_n<=s_awlen+1; aw_c<=0; wact<=1; end
 if(s_wvalid&&s_wready) begin
  for(i=0;i<16;i=i+1) if(s_wstrb[i]) mem[(aw_a&32'hfff)+aw_c*16+i]=s_wdata[i*8+:8];
  aw_c<=aw_c+1; if(s_wlast) wact<=0;
 end
end

task send_pair(input [31:0] base, input [31:0] a, input [31:0] b, input last);
begin
 @(negedge clk);
 e_awaddr=base; e_awlen=8'd0; // overridden per burst below
 e_wdata={b,a}; e_wstrb=8'hff; e_wlast=last; e_wvalid=1;
 while(!e_wready) @(negedge clk);
 @(negedge clk); e_wvalid=0;
end
endtask

initial begin
 integer k;
 reg [31:0] exp[0:15];
 repeat(4) @(negedge clk); reset=0;
 // burst of 8 pixels as 4 pairs from address 0x100
 @(negedge clk);
 e_awaddr=32'h100; e_awlen=8'd7; e_awvalid=1;
 while(!e_awready) @(negedge clk);
 @(negedge clk); e_awvalid=0;
 for(k=0;k<4;k=k+1) begin
  exp[k*2]  = 32'ha0000000+k*2;
  exp[k*2+1]= 32'ha0000001+k*2;
  @(negedge clk);
  e_wdata={exp[k*2+1],exp[k*2]}; e_wstrb=8'hff; e_wlast=(k==3); e_wvalid=1;
  @(posedge clk);
  while(!e_wready) @(posedge clk);
 end
 @(negedge clk); e_wvalid=0;
 repeat(30) @(posedge clk);
 for(k=0;k<8;k=k+1) begin
  if(mem[32'h100+k*4+0]!==exp[k][7:0] || mem[32'h100+k*4+3]!==exp[k][31:24]) begin
   $display("pair pixel %0d got %h exp %h",k,
    {mem[32'h100+k*4+3],mem[32'h100+k*4+2],mem[32'h100+k*4+1],mem[32'h100+k*4+0]},exp[k]);
   errors=errors+1;
  end
 end
 // legacy single-pixel: high strb zero
 @(negedge clk);
 e_awaddr=32'h200; e_awlen=8'd3; e_awvalid=1;
 while(!e_awready) @(negedge clk);
 @(negedge clk); e_awvalid=0;
 for(k=0;k<4;k=k+1) begin
  @(negedge clk);
  e_wdata={32'b0,32'hb0000000+k}; e_wstrb=8'h0f; e_wlast=(k==3); e_wvalid=1;
  @(posedge clk);
  while(!e_wready) @(posedge clk);
 end
 @(negedge clk); e_wvalid=0;
 repeat(30) @(posedge clk);
 for(k=0;k<4;k=k+1) begin
  if({mem[32'h200+k*4+3],mem[32'h200+k*4+2],mem[32'h200+k*4+1],mem[32'h200+k*4+0]}!==(32'hb0000000+k)) begin
   $display("single pixel %0d bad",k); errors=errors+1;
  end
 end
 // ---- 读用例：变长/变对齐 + 拍契约数据完整性 ----
 begin
  integer L, off, kk, want;
  reg [31:0] pat[0:255];
  for(kk=0;kk<256;kk=kk+1) begin pat[kk]=32'h5a000000+kk; mem[kk*4]=pat[kk][7:0]; mem[kk*4+1]=pat[kk][15:8]; mem[kk*4+2]=pat[kk][23:16]; mem[kk*4+3]=pat[kk][31:24]; end
  for(off=0;off<4;off=off+1) begin
   for(L=1;L<=9;L=L+1) begin
    rd_n=0; rd_i2=0; rd_words=L; rd_a=32'h40+off*4;
    @(negedge clk);
    e_araddr=rd_a; e_arlen=L-1; e_arvalid=1;
    while(!e_arready) @(negedge clk);
    @(negedge clk); e_arvalid=0;
    kk=0;
    while(rd_n<L && kk<2000) begin @(posedge clk); kk=kk+1; end
    if(rd_n!=L) begin $display("read off=%0d L=%0d got %0d words",off,L,rd_n); errors=errors+1; end
    else for(kk=0;kk<L;kk=kk+1) begin
     want=pat[16+off+kk];
     if(rdq[kk]!==want) begin $display("read off=%0d L=%0d word %0d got %h exp %h",off,L,kk,rdq[kk],want); errors=errors+1; end
    end
   end
  end
  repeat(10) @(posedge clk);
 end
 if(errors==0) $display("PASS: tb_bridge_w2");
 else $display("FAIL: %0d",errors);
 $finish;
end
endmodule
