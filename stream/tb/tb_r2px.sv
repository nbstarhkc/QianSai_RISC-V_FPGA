// tb_r2px.sv — 真桥(2px/拍 e_rdata) + 真引擎(blit_dma_w2) 联合仿真。
// 既有 tb 都是"引擎+假从"或"桥+假主"，两者联合的拍契约（pair/单字/rlast 判据）
// 没被覆盖——板上像素损坏而两侧各自 tb 全绿的盲区就是这里。
// 用例：仿射 1:1 对齐/错位/大纹理 + copy/blend，走真实 pair 规则对金标准。
`timescale 1ns/1ps
module tb_r2px;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;

localparam NW=32'h400000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

// ---- 引擎侧 APB ----
reg [15:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] prdata; wire pready, pslverrorW, irq;

// ---- 引擎 m_* <-> 桥 e_* ----
wire [31:0] m_awaddr; wire [7:0] m_awlen; wire m_awvalid, m_awready;
wire [63:0] m_wdata; wire [7:0] m_wstrb; wire m_wlast, m_wvalid, m_wready;
wire [1:0] m_bresp; wire m_bvalid, m_bready;
wire [31:0] m_araddr; wire [7:0] m_arlen; wire m_arvalid, m_arready;
wire [63:0] m_rdata; wire [1:0] m_rresp; wire m_rlast, m_rvalid, m_rready;

// ---- 桥 s_* <-> 行为 DDR 从 ----
wire [31:0] s_awaddr; wire [7:0] s_awlen; wire [2:0] s_arsizeW;
wire s_awvalid, s_awready;
wire [127:0] s_wdata; wire [15:0] s_wstrb; wire s_wlast, s_wvalid, s_wready;
wire [1:0] s_bresp; wire s_bvalid, s_bready;
wire [31:0] s_araddr; wire [7:0] s_arlen; wire [2:0] s_arsize; wire s_arvalid, s_arready;
wire [127:0] s_rdata; wire [1:0] s_rresp; wire s_rlast, s_rvalid, s_rready;

blit_dma_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) u_engine(
 .m_fill(), .m_fill_color(),
 .perf_events(),
 .clk(clk), .reset(reset), .ddr_ready(1'b1),
 .paddr(paddr), .psel(psel), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata), .pready(pready), .pslverror(pslverrorW), .irq(irq),
 .m_awaddr(m_awaddr), .m_awlen(m_awlen), .m_awvalid(m_awvalid), .m_awready(m_awready),
 .m_wdata(m_wdata), .m_wstrb(m_wstrb), .m_wlast(m_wlast), .m_wvalid(m_wvalid), .m_wready(m_wready),
 .m_bresp(m_bresp), .m_bvalid(m_bvalid), .m_bready(m_bready),
 .m_araddr(m_araddr), .m_arlen(m_arlen), .m_arvalid(m_arvalid), .m_arready(m_arready),
 .m_rdata(m_rdata), .m_rresp(m_rresp), .m_rlast(m_rlast), .m_rvalid(m_rvalid), .m_rready(m_rready));

axi_bridge_w2 u_bridge(
 .clk(clk), .reset(reset), .e_fill(1'b0), .e_fill_color(32'b0),
 .e_awaddr(m_awaddr), .e_awlen(m_awlen), .e_awvalid(m_awvalid), .e_awready(m_awready),
 .e_wdata(m_wdata), .e_wstrb(m_wstrb), .e_wlast(m_wlast), .e_wvalid(m_wvalid), .e_wready(m_wready),
 .e_bresp(m_bresp), .e_bvalid(m_bvalid), .e_bready(m_bready),
 .e_araddr(m_araddr), .e_arlen(m_arlen), .e_arvalid(m_arvalid), .e_arready(m_arready),
 .e_rdata(m_rdata), .e_rresp(m_rresp), .e_rlast(m_rlast), .e_rvalid(m_rvalid), .e_rready(m_rready),
 .s_awaddr(s_awaddr), .s_awlen(s_awlen), .s_awsize(s_arsizeW), .s_awvalid(s_awvalid), .s_awready(s_awready),
 .s_wdata(s_wdata), .s_wstrb(s_wstrb), .s_wlast(s_wlast), .s_wvalid(s_wvalid), .s_wready(s_wready),
 .s_bresp(s_bresp), .s_bvalid(s_bvalid), .s_bready(s_bready),
 .s_araddr(s_araddr), .s_arlen(s_arlen), .s_arsize(s_arsize), .s_arvalid(s_arvalid), .s_arready(s_arready),
 .s_rdata(s_rdata), .s_rresp(s_rresp), .s_rlast(s_rlast), .s_rvalid(s_rvalid), .s_rready(s_rready));

// ---- 行为 128 位 DDR 从（写+读） ----
reg [31:0] wa; reg [7:0] wn, wc; reg wact=0;
assign s_awready=1'b1; assign s_wready=1'b1;
reg s_bvalid_r=0; assign s_bvalid=s_bvalid_r; assign s_bresp=2'b00;
reg s_arready_r=1; assign s_arready=s_arready_r;
reg s_rvalid_r=0; assign s_rvalid=s_rvalid_r;
reg [127:0] s_rdata_r=0; assign s_rdata=s_rdata_r;
reg s_rlast_r=0; assign s_rlast=s_rlast_r;
reg [31:0] ra; reg [7:0] rn, rc; reg ract=0;
integer i;
always @(posedge clk) begin
 if(reset) begin wact<=0; ract<=0; s_arready_r<=1; s_rvalid_r<=0; end
 else begin
  if(s_awvalid&&s_awready) begin wa<=s_awaddr; wn<=s_awlen+1; wc<=0; wact<=1; end
  if(wact&&s_wvalid&&s_wready) begin
   for(i=0;i<4;i=i+1) if(s_wstrb[i*4]) mem[idx(wa)+wc*4+i] <= s_wdata[i*32 +: 32];
   wc<=wc+1; if(s_wlast) begin wact<=0; s_bvalid_r<=1; end
  end
  if(s_bvalid_r && s_bready) s_bvalid_r<=0;
  if(s_arvalid&&s_arready) begin ra<=s_araddr; rn<=s_arlen+1; rc<=0; ract<=1; s_arready_r<=0; end
  if(ract && (!s_rvalid_r || s_rready)) begin
   s_rvalid_r<=1;
   s_rdata_r<={mem[idx(ra)+rc*4+3],mem[idx(ra)+rc*4+2],mem[idx(ra)+rc*4+1],mem[idx(ra)+rc*4]};
   s_rlast_r<=(rc==rn-1);
   if(rc==rn-1) begin ract<=0; s_arready_r<=1; end else rc<=rc+1;
  end else if(s_rvalid_r && s_rready) s_rvalid_r<=0;
 end
end

// ---- 金标准（与 tb_blit_w2 同式） ----
function automatic [31:0] gold(input [31:0] f, input [31:0] b);
 reg [7:0] a, ia; reg [15:0] s0,s1,s2; reg [7:0] r0,r1,r2;
 begin
  a=f[31:24]; ia=8'hff-a;
  s0=f[23:16]*a+b[23:16]*ia; s1=f[15:8]*a+b[15:8]*ia; s2=f[7:0]*a+b[7:0]*ia;
  r0=(s0+(s0>>8)+16'd1)>>8; r1=(s1+(s1>>8)+16'd1)>>8; r2=(s2+(s2>>8)+16'd1)>>8;
  gold={8'hff,r0,r1,r2};
  if(a==8'h00) gold=b;
  if(a==8'hff) gold=f;
 end
endfunction
function automatic [31:0] sprpx(input integer x, input integer y);
 reg [7:0] a;
 begin
  if(x<0||y<0||x>=16||y>=16) sprpx=32'h00000000;
  else begin a=(x+y)*7; sprpx={(32'(a))<<24}|((32'((x*13)&255))<<16)|((32'((y*11)&255))<<8)|32'((255-x*11)&255); end
 end
endfunction

task wr(input [15:0] a, input [31:0] d);
begin
 @(negedge clk); paddr=a; pwdata=d; pwrite=1; psel=1; penable=0;
 @(negedge clk); penable=1; wait(pready===1'b1);
 @(negedge clk); psel=0; penable=0; pwrite=0;
end
endtask
task start;
 reg [31:0] st; integer g;
begin
 wr(16'h08,1); g=0; st=0;
 while(!st[1] && g<20000) begin
  @(negedge clk); paddr=16'h04; pwrite=0; psel=1; penable=0;
  @(negedge clk); penable=1; wait(pready===1'b1); st=prdata;
  @(negedge clk); psel=0; penable=0;
  g=g+1;
 end
 if(!st[1]) begin
   $display("START TIMEOUT st=%h r_state=%0d r_index=%0d w_state=%0d w_index=%0d w_beats=%0d",
     st,u_engine.r_state,u_engine.r_index,u_engine.w_state,u_engine.w_index,u_engine.w_beats);
   $display("  r_buf=%0d w_buf=%0d v=%b%b%b%b busy=%b%b%b%b pend=%b%b%b%b sdone=%b%b%b%b",
     u_engine.r_buf,u_engine.w_buf,
     u_engine.b_valid[3],u_engine.b_valid[2],u_engine.b_valid[1],u_engine.b_valid[0],
     u_engine.b_busy[3],u_engine.b_busy[2],u_engine.b_busy[1],u_engine.b_busy[0],
     u_engine.b_pending[3],u_engine.b_pending[2],u_engine.b_pending[1],u_engine.b_pending[0],
     u_engine.b_sample_done[3],u_engine.b_sample_done[2],u_engine.b_sample_done[1],u_engine.b_sample_done[0]);
   $display("  bg_occ=%b bg_ar=%b bg_rc=%0d bg_at=%0d bg_ac=%0d op_in_valid=%b op_in_ready=%b r_rows=%0d r_remaining=%0d",
     u_engine.bg_occ,u_engine.bg_ar,u_engine.bg_rc,u_engine.bg_at,u_engine.bg_ac,u_engine.op_in_valid,u_engine.op_in_ready,u_engine.r_rows,u_engine.r_remaining);
   errors=errors+1; end
 #40;
end
endtask

integer x,y,tt; reg [31:0] exp, got, fgp;
initial begin
 for(x=0;x<NW;x=x+1) mem[x]=32'hdeadbeef;
 reset=1; repeat(20) @(posedge clk); reset=0; repeat(5) @(posedge clk);

 // 纹理（16x16 连续，两份给错位用）
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
  mem[idx(32'h00370000+(y*16+x)*4)]=sprpx(x,y);
  mem[idx(32'h00378000+(y*16+x)*4)]=sprpx(x,y);
 end
 // 大纹理 48x48
 for(y=0;y<48;y=y+1) for(x=0;x<48;x=x+1) mem[idx(32'h00380000+(y*48+x)*4)]=sprpx(x%16,y%16);

 // 场景 1：仿射 1:1 对齐 + 错位（真实桥 pair 规则）
 for(tt=0;tt<2;tt=tt+1) begin
  for(y=0;y<18;y=y+1) for(x=0;x<20;x=x+1) mem[idx(32'h00200000+(40+y)*256+(40+x)*4)]=32'hff203040;
  wr(16'h44,32'd30720);   /* flag14=eager + 真桥背压 */
  wr(16'h0c,4); wr(16'h10,32'h00370000+tt*32'h8000);
  wr(16'h14,32'h00200000+(40)*256+(40+tt)*4); wr(16'h18,16); wr(16'h1c,16);
  wr(16'h20,64); wr(16'h24,256); wr(16'h48,128);
  wr(16'h70,(16<<16)|16); wr(16'h74,32'd32768); wr(16'h78,32'd32768);
  wr(16'h7c,32'd65536); wr(16'h80,0); wr(16'h84,0); wr(16'h88,32'd65536);
  wr(16'h8c,32'hffffffff); wr(16'h90,0);
  start;
  for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
   fgp=sprpx(x,y);
   exp=gold(fgp,32'hff203040);
   got=mem[idx(32'h00200000+(40+y)*256+(40+tt+x)*4)];
   if(got!==exp) begin
    $display("R2PX affine%0d bad %0d,%0d got %h exp %h",tt,x,y,got,exp);
    errors=errors+1; if(errors>8) begin $display("too many"); $finish; end
   end
  end
 end
 $display("== r2px affine : errors=%0d",errors);

 // 场景 2：大纹理（large tile 装载 + 连续读）
 for(y=0;y<50;y=y+1) for(x=0;x<52;x=x+1) mem[idx(32'h00210000+(60+y)*256+(60+x)*4)]=32'hff112233;
 wr(16'h44,32'd30720);   /* flag14=eager + 真桥背压 */
 wr(16'h0c,4); wr(16'h10,32'h00380000); wr(16'h14,32'h00210000+60*256+60*4); wr(16'h18,48); wr(16'h1c,48);
 wr(16'h20,64); wr(16'h24,256); wr(16'h48,128);
 wr(16'h70,(48<<16)|48); wr(16'h74,32'd32768); wr(16'h78,32'd32768);
 wr(16'h7c,32'd65536); wr(16'h80,0); wr(16'h84,0); wr(16'h88,32'd65536);
 wr(16'h8c,32'hffffffff); wr(16'h90,0);
 start;
 for(y=0;y<48;y=y+1) for(x=0;x<48;x=x+1) begin
  fgp=sprpx(x%16,y%16);
  exp=gold(fgp,32'hff112233);
  got=mem[idx(32'h00210000+(60+y)*256+(60+x)*4)];
  if(got!==exp) begin
   $display("R2PX big bad %0d,%0d got %h exp %h",x,y,got,exp);
   errors=errors+1; if(errors>8) begin $display("too many"); $finish; end
  end
 end
 $display("== r2px big   : errors=%0d",errors);

 if(errors==0) $display("TB_R2PX PASS (bridge+engine pair contract)");
 else $display("TB_R2PX FAIL errors=%0d", errors);
 $finish;
end

// 判据监视：哪条 m_rlast 期望与桥不一致
always @(posedge clk) if(!reset && u_engine.bg_err_now)
  $display("[%0t] BG_ERR fire: idx=%0d beats=%0d two=%b rlast=%b", $time,
    u_engine.bg_index, u_engine.bg_beats, u_engine.bg_two, m_rlast);
always @(posedge clk) if(!reset && u_engine.src_err_now)
  $display("[%0t] SRC_ERR fire: r_index=%0d r_beats=%0d two=%b rlast=%b", $time,
    u_engine.r_index, u_engine.r_beats, u_engine.src_two, m_rlast);
reg rf_prev=0;
always @(posedge clk) begin rf_prev<=u_engine.r_fatal;
 if(!reset && u_engine.r_fatal && !rf_prev) $display("[%0t] R_FATAL at r_state=%0d", $time, u_engine.r_state);
end
initial begin #60000000; $display("TB_R2PX TIMEOUT errors=%0d", errors); $finish; end
endmodule
