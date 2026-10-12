// tb_sbq.sv — sprite_batch → blit_queue_w2 自动提交通路对拍。
// 逐字验证：HW 打包 push → kick → sb_stb staging → packing → FIFO → core 收到的
// 20 字描述符 == C 参考式（emit_cell_ang + rr_submit_affine_xy 映射 +
// blit_affine_scalars 字序）。含 sb_go 背压（引擎慢于 sb 时 FIFO 填满）与
// APB 0x5c 提交交错两个场景。
// 【回归守则】fifo_wen（blit_queue_w2.v）缺失时本测试第一条描述符即失败。
// iverilog 兼容：task 间用模块级变量传参（端口只收普通向量）。
`timescale 1ns/1ps
module tb_sbq;
integer errors=0;
integer NCELLT=8;

reg clk=0; always #5 clk=~clk;
reg reset=1;

// ---------------- behavioural AXI4 slave（复用 tb_blit_w2 模式） ----------------
localparam NW=32'h300000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

reg [15:0] paddr=0;
reg psel=0, penable=0, pwrite=0;
reg [31:0] pwdata=0;
wire [31:0] prdata_q, prdata_sb;
wire pready_q, pready_sb, pslverr_q, pslverr_sb, irq_q;
wire sb_busy_w;

wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready=0;
wire [63:0] wdata;  wire [7:0] wstrb; wire wlast, wvalid; reg wready=0;
reg  [1:0] bresp=0;   reg bvalid=0; wire bready=1;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready=0;
reg  [31:0] rdata=0;  reg  [1:0] rresp=0; reg rlast=0, rvalid=0; wire rready;
wire [31:0] f_araddr; wire [7:0] f_arlen; wire [2:0] f_arsize; wire f_arvalid;
reg  [127:0] f_rdata; reg [1:0] f_rresp; reg f_rlast, f_rvalid; wire f_rready;
wire m_fill; wire [31:0] m_fill_color; wire [15:0] perf_events;
wire sb_stb_we_w; wire [4:0] sb_stb_idx_w; wire [31:0] sb_stb_data_w; wire sb_go_w;
wire fe_we_w; wire [1:0] fe_slot_w; wire [31:0] fe_data_w; wire fe_kick_w;

reg [31:0] waddr_r; reg [8:0] wpx_left; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg rstate=0;
// ---- ring fetch AXI read slave：128-bit beat，从同一 mem 取数 ----
reg f_arready=0; reg [31:0] f_addr_r; reg [2:0] f_beat; reg f_active=0;
reg [7:0] seed=8'h5a;
function automatic stall; begin seed={seed[6:0],seed[7]^seed[5]^seed[3]}; stall=seed[0]; end endfunction

task automatic put_px(input [31:0] a, input [31:0] p, input [3:0] be);
begin
 if(be[0]) mem[idx(a)][7:0]   = p[7:0];
 if(be[1]) mem[idx(a)][15:8]  = p[15:8];
 if(be[2]) mem[idx(a)][23:16] = p[23:16];
 if(be[3]) mem[idx(a)][31:24] = p[31:24];
end
endtask


// 2px/拍读模型：一拍两字，跨 128 位行界(字对位 3)或末字单发
wire rd_pair = (raddr_r[3:2]!=2'd3) && (rcnt+8'd1 <= rlen_r);
always @(posedge clk) begin
 if(reset) begin
  wactive<=0; wpx_left<=0; bvalid<=0; rstate<=0; rvalid<=0; rcnt<=0;
 end else begin
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin
   waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1; awready<=0;
  end else if(!awready && !wactive) awready <= stall();
  if(wactive && wvalid && wready) begin
   if(wstrb[7:4]!=4'b0 && wpx_left>1) begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    put_px(waddr_r+4, wdata[63:32], (wstrb[7:4]==4'h8) ? 4'h0 : wstrb[7:4]);
    waddr_r <= waddr_r+8;
    wpx_left <= wpx_left-2;
   end else begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    waddr_r <= waddr_r+4;
    wpx_left <= wpx_left-1;
   end
   if(wlast) begin
    /* B 跟 WLAST（拍数推断与宽度桥的突发切分不一致时会永远等不到 B，
       引擎卡 RUN/Q_WAIT —— 三个 ERROR 的共同根源） */
    wactive<=0; bvalid<=1; bresp<=0; wready<=0;
   end
  end else if(wactive && !wready) wready <= stall();
  if(rstate==0) begin
   if(arvalid && arready) begin raddr_r<=araddr; rlen_r<=arlen; rcnt<=0; rstate<=1; arready<=0; end
   else if(!arready) arready <= stall();
  end else begin
   if(!rvalid && stall()) begin rvalid<=1; rdata<={mem[idx(raddr_r)+(rd_pair?1:0)],mem[idx(raddr_r)]}; rresp<=0; rlast <= ((rcnt+(rd_pair?1:0))==rlen_r); end
   else if(rvalid && rready) begin
    rvalid<=0; raddr_r<=raddr_r+(rd_pair?8:4);
    if(rcnt+(rd_pair?1:0)>=rlen_r) rstate<=0; else rcnt<=rcnt+(rd_pair?2:1);
   end
  end
 end
end

always @(posedge clk) begin
 if(reset) begin
  f_active<=0; f_arready<=0; f_rvalid<=0; f_beat<=0;
 end else begin
  if(f_arvalid && f_arready) begin
   f_addr_r<=f_araddr; f_beat<=0; f_active<=1; f_arready<=0;
  end else if(!f_arready && !f_active) f_arready <= stall();
  if(f_active && f_rvalid && f_rready) begin
   f_rvalid<=0;
   if(f_beat==4) f_active<=0; else f_beat<=f_beat+1;
  end else if(f_active && !f_rvalid && stall()) begin
   f_rvalid<=1;
   f_rdata <= {mem[idx(f_addr_r)+3], mem[idx(f_addr_r)+2], mem[idx(f_addr_r)+1], mem[idx(f_addr_r)]};
   f_rlast <= (f_beat==4);
   f_addr_r <= f_addr_r+16;
  end
 end
end

// ---------------- DUT：queue + sprite_batch ----------------
blit_queue_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) dut_q(
 .clk(clk), .reset(reset), .ddr_ready(1'b1),
 .paddr(paddr), .psel(psel && paddr[15:8]!=8'h09), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata_q), .pready(pready_q), .pslverror(pslverr_q), .irq(irq_q),
 .m_awaddr(awaddr), .m_awlen(awlen), .m_awvalid(awvalid), .m_awready(awready),
 .m_wdata(wdata), .m_wstrb(wstrb), .m_wlast(wlast), .m_wvalid(wvalid), .m_wready(wready),
 .m_bresp(bresp), .m_bvalid(bvalid), .m_bready(bready),
 .m_araddr(araddr), .m_arlen(arlen), .m_arvalid(arvalid), .m_arready(arready),
 .m_rdata(rdata), .m_rresp(rresp), .m_rlast(rlast), .m_rvalid(rvalid), .m_rready(rready),
 .f_araddr(f_araddr), .f_arlen(f_arlen), .f_arsize(f_arsize), .f_arvalid(f_arvalid), .f_arready(f_arready),
 .f_rdata(f_rdata), .f_rresp(f_rresp), .f_rlast(f_rlast), .f_rvalid(f_rvalid), .f_rready(f_rready),
 .m_fill(m_fill), .m_fill_color(m_fill_color), .perf_events(perf_events),
 .sb_stb_we(sb_stb_we_w), .sb_stb_idx(sb_stb_idx_w), .sb_stb_data(sb_stb_data_w),
 .sb_go(sb_go_w),
 .fe_we(fe_we_w), .fe_slot(fe_slot_w), .fe_data(fe_data_w), .fe_kick(fe_kick_w),
 .sp_idle(!sb_busy_w)
);

sprite_batch #(.NSPR(16),.NCELL(32)) dut_sb(
 .clk(clk), .reset(reset),
 .paddr(paddr[7:0]), .psel(psel && paddr[15:8]==8'h09), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata_sb), .pready(pready_sb), .pslverr(pslverr_sb),
 .sb_stb_we(sb_stb_we_w), .sb_stb_idx(sb_stb_idx_w), .sb_stb_data(sb_stb_data_w),
 .sb_go(sb_go_w),
 .fe_we(fe_we_w), .fe_slot(fe_slot_w), .fe_data(fe_data_w), .fe_kick(fe_kick_w),
 .busy(sb_busy_w),
 .sp_push(1'b0), .sp_sx(32'd0), .sp_sy(32'd0), .sp_sc(32'd0), .sp_inv(32'd0),
 .sp_ang(10'd0), .sp_cell(5'd0), .sp_alpha(8'd0), .sp_ready()
);

// ---------------- APB 驱动 ----------------
task wr(input [15:0] a, input [31:0] d);
begin
 @(negedge clk);
 paddr=a; pwdata=d; pwrite=1; psel=1; penable=0;
 @(negedge clk); penable=1;
 if(paddr[15:8]==8'h09) begin wait(pready_sb === 1'b1); end
 else begin wait(pready_q === 1'b1); end
 @(negedge clk);
 psel=0; penable=0; pwrite=0;
end
endtask

task rd(input [15:0] a, output [31:0] d);
begin
 @(negedge clk);
 paddr=a; pwrite=0; psel=1; penable=0;
 @(negedge clk); penable=1;
 if(paddr[15:8]==8'h09) begin wait(pready_sb === 1'b1); d=prdata_sb; end
 else begin wait(pready_q === 1'b1); d=prdata_q; end
 @(negedge clk);
 psel=0; penable=0; pwrite=0;
end
endtask

// ---------------- C 参考模型 ----------------
reg signed [31:0] ref_cos[0:255];
reg signed [31:0] ref_sin[0:255];
initial begin
 $readmemh("stream/rtl/d2_cos.hex", ref_cos);
 $readmemh("stream/rtl/d2_sin.hex", ref_sin);
end

function automatic [31:0] mul16(input signed [31:0] x, input signed [31:0] y);
 reg signed [63:0] p;
begin
 p = x * y;
 mul16 = p >>> 16;
end
endfunction

function automatic signed [31:0] div3(input signed [31:0] n);
begin
 div3 = n/3;   // 有符号除法向零截断，与 C 一致
end
endfunction

function automatic integer se(input integer p); se = (p*3+3)/4; endfunction

// ---- 参考模型与 sprite I/O 全走模块级变量（iverilog task 端口限制） ----
reg signed [31:0] sp_cx, sp_cy, sp_ang, sp_scf, sp_inv;
integer sp_cell;
integer cw_ [0:7], ch_ [0:7], ax_ [0:7], ay_ [0:7];
reg [31:0] src_ [0:7];
integer cli0_g, cli1_g;
reg ref_emit;
reg [31:0] ref_w [0:19];

// 一颗 sprite 的参考 20 字；ref_emit=0 表示该参数会 drop（HW 也不该产出）
task ref_desc;
 integer cs, sn, a, b, c2, d, ia, ib, ic, id;
 integer x0f, y0f, x1f, y1f, x0, y0, bw, bh, px, py;
 integer mx0, my0, mx1, my1, mw, mh;
 integer u0, v0, u, v, dx, dy, du, ru, dv, rv;
 integer ocx0, ocy0, ocx1, ocy1;
 integer tc, cwid, chi, axi, ayi, cli0, cli1;
 reg signed [31:0] pr;
 reg [31:0] src;
 reg signed [31:0] angr;
 begin
  ref_emit = 0;
  cwid=cw_[sp_cell]; chi=ch_[sp_cell]; axi=ax_[sp_cell]; ayi=ay_[sp_cell];
  src=src_[sp_cell]; cli0=cli0_g; cli1=cli1_g;
  angr = sp_ang & 1023;
  cs = ref_cos[angr[7:0]];
  sn = ref_sin[angr[7:0]];
  case (angr[9:8])
   2'd1: begin tc=cs; cs=-sn; sn=tc; end   // (-s0, c0)
   2'd2: begin cs=-cs; sn=-sn; end
   2'd3: begin tc=cs; cs=sn; sn=-tc; end   // (s0, -c0)
   default: ;
  endcase
  a  =  mul16(cs, sp_scf); b  = -mul16(sn, sp_scf);
  c2 =  mul16(sn, sp_scf); d  =  mul16(cs, sp_scf);
  ia =  mul16(cs, sp_inv); ib =  mul16(sn, sp_inv); ic = -ib; id = ia;
  ocx0=-axi; ocy0=-ayi; ocx1=cwid-axi; ocy1=chi-ayi;
  pr = a*ocx0 + b*ocy0; px = sp_cx + (pr >>> 16); pr = c2*ocx0 + d*ocy0; py = sp_cy + (pr >>> 16);
  x0f=px; x1f=px; y0f=py; y1f=py;
  pr = a*ocx1 + b*ocy0; px = sp_cx + (pr >>> 16); pr = c2*ocx1 + d*ocy0; py = sp_cy + (pr >>> 16);
  if(px<x0f)x0f=px; if(px>x1f)x1f=px; if(py<y0f)y0f=py; if(py>y1f)y1f=py;
  pr = a*ocx1 + b*ocy1; px = sp_cx + (pr >>> 16); pr = c2*ocx1 + d*ocy1; py = sp_cy + (pr >>> 16);
  if(px<x0f)x0f=px; if(px>x1f)x1f=px; if(py<y0f)y0f=py; if(py>y1f)y1f=py;
  pr = a*ocx0 + b*ocy1; px = sp_cx + (pr >>> 16); pr = c2*ocx0 + d*ocy1; py = sp_cy + (pr >>> 16);
  if(px<x0f)x0f=px; if(px>x1f)x1f=px; if(py<y0f)y0f=py; if(py>y1f)y1f=py;
  x0 = x0f-1; y0 = y0f-1; bw = x1f+2-x0; bh = y1f+2-y0;
  if (x0<0) begin bw=bw+x0; x0=0; end
  if (y0<0) begin bh=bh+y0; y0=0; end
  if (x0+bw>640) bw=640-x0;
  if (y0+bh>480) bh=480-y0;
  if (cli0!=0 || cli1!=640) begin
   if (x0<cli0) begin bw=bw-(cli0-x0); x0=cli0; end
   if (x0+bw>cli1) bw=cli1-x0;
  end
  if (bw<=0 || bh<=0 || bw>4096 || bh>4096) begin ref_emit=0; end
  else begin
  mx0=80+se(x0); my0=se(y0); mx1=80+se(x0+bw); my1=se(y0+bh);
  mw=mx1-mx0; mh=my1-my0;
  if (mw<=0 || mh<=0) ref_emit=0;
  else begin
  u0 = ia*(x0-sp_cx) + ib*(y0-sp_cy) + axi*65536 + 32768;
  v0 = ic*(x0-sp_cx) + id*(y0-sp_cy) + ayi*65536 + 32768;
  dx = (mx0-80)*4 - x0*3; dy = my0*4 - y0*3;
  u  = u0 + div3(ia*dx + ib*dy);
  v  = v0 + div3(ic*dx + id*dy);
  du = div3(ia*4); ru = div3(ib*4); dv = div3(ic*4); rv = div3(id*4);
  ref_w[0]=32'd4; ref_w[1]=src; ref_w[2]=32'h00100000 + my0*2560 + mx0*4;
  ref_w[3]=mw; ref_w[4]=mh; ref_w[5]=0; ref_w[6]=2560; ref_w[7]=0; ref_w[8]=0;
  ref_w[9]=32'd14336; ref_w[10]=32'd128; ref_w[11]=(chi<<16)|cwid;
  ref_w[12]=u; ref_w[13]=v; ref_w[14]=du; ref_w[15]=dv; ref_w[16]=ru; ref_w[17]=rv;
  ref_w[18]=(32'd255<<24)|32'hffffff; ref_w[19]=32'h86000000;
  ref_emit = 1;
  end
  end
 end
endtask

// ---------------- 期望描述符环 + core 捕获 ----------------
localparam EXPN=4096;
reg [31:0] expq [0:EXPN-1];
integer exp_head=0, exp_tail=0;
integer cap_desc=0;

// 场景4：并发下描述符进入 FIFO 的次序取决于取指/提交竞态（游戏时序里不会
// 出现），只验完整性：每条 20 字描述符必须原样出现，不许缺字/损坏。
reg [31:0] gotpool [0:40*20-1];
integer got_n=0;
integer s4_mode=0;
always @(posedge clk) begin
 if(!reset && dut_q.state==3'd1 /*Q_CONFIG*/) begin
  if(s4_mode!=0) begin
   gotpool[got_n*20 + dut_q.index] = dut_q.cmd_word;
   if(dut_q.index==5'd19) got_n=got_n+1;
  end else if(exp_head!=exp_tail) begin
   if(dut_q.cmd_word !== expq[exp_head]) begin
    errors=errors+1;
    if(errors<20) $display("[%0t] ERROR desc#%0d word[%0d]: got=%08x exp=%08x", $time, cap_desc, dut_q.index, dut_q.cmd_word, expq[exp_head]);
   end
   exp_head = (exp_head+1) % EXPN;
   if(dut_q.index==5'd19) cap_desc=cap_desc+1;
  end
 end
end

task push_sprite;
 reg [31:0] w0;
begin
 w0 = {sp_cy[15:0], sp_cx[15:0]};
 wr(16'h0920, w0);
 wr(16'h0924, sp_scf);
 wr(16'h0928, sp_inv);
 wr(16'h092c, (32'd255<<15) | ((sp_cell&31)<<10) | (sp_ang & 1023));
 wr(16'h0930, 32'd1);
end
endtask

task expect_sprite;
 integer i;
begin
 ref_desc;
 if(ref_emit) begin
  for(i=0;i<20;i=i+1) begin
   expq[exp_tail] = ref_w[i];
   exp_tail = (exp_tail+1) % EXPN;
  end
 end
end
endtask

task kick_wait;
 reg [31:0] st; integer guard;
begin
 wr(16'h0904, 32'd1);
 guard=0;
 st = 32'h40000000;
 while(st[30] && guard<2000000) begin rd(16'h0908, st); guard=guard+1; end
 if(st[30]) begin errors=errors+1; $display("[%0t] ERROR: sprite_batch still busy", $time); end
end
endtask

task wait_queue_drain;
 reg [31:0] st; integer guard;
begin
 guard=0;
 st = 32'hffffffff;
 while(((st & 32'h0000001f)!=0 || (st & 32'h00000100)!=0) && guard<20000000) begin rd(16'h0058, st); guard=guard+1; end
 if((st & 32'h1f)!=0 || (st & 32'h100)!=0) begin errors=errors+1; $display("[%0t] ERROR: queue not draining st=%08x", $time, st); end
 if(st & 32'h200) begin errors=errors+1; $display("[%0t] ERROR: queue fault st=%08x", $time, st); end
end
endtask

integer R;
function automatic integer rnd;
 integer v;
begin
 R = (R*1103515245 + 12345) & 32'h7fffffff;
 v = rnd_lo + (R % (rnd_hi-rnd_lo+1));
 rnd = v;
end
endfunction
integer rnd_lo, rnd_hi;
function automatic signed [31:0] rnd_sc;
 integer mag; integer sgn;
begin
 R = (R*1103515245 + 12345) & 32'h7fffffff;
 sgn = (R&1) ? -1 : 1;
 R = (R*1103515245 + 12345) & 32'h7fffffff;
 mag = 16384 + (R % 507904);   // ~0.25..8.0
 rnd_sc = sgn*mag;
end
endfunction
function automatic signed [31:0] rnd_inv;
begin
 rnd_inv = $rtoi(65536.0 / (real'(sp_scf)/65536.0));
end
endfunction

task apb_desc;
begin
 // APB 0x5c 描述符（16x16 平移精灵）插在两批之间：字序必须排在
 // 前一批 sprite 描述符之后、后一批之前。
 wr(16'h000c, 32'd4);
 wr(16'h0010, 32'h00361000);
 wr(16'h0014, 32'h00100000 + 100*2560 + 200*4);
 wr(16'h0018, 32'd16); wr(16'h001c, 32'd16);
 wr(16'h0020, 32'd0);  wr(16'h0024, 32'd2560);
 wr(16'h0028, 32'd0);  wr(16'h002c, 32'd0);
 wr(16'h0040, 32'd0);  wr(16'h0044, 32'd0); wr(16'h0048, 32'd0);
 wr(16'h0070, (32'd16<<16)|32'd16);
 wr(16'h0074, 32'h00010000); wr(16'h0078, 32'h00010000);
 wr(16'h007c, 32'h00010000); wr(16'h0080, 32'h00010000);
 wr(16'h0084, 32'd0);  wr(16'h0088, 32'd0);
 wr(16'h008c, (32'd255<<24)|32'hffffff);
 wr(16'h0090, 32'h86000000);
 wr(16'h005c, 32'd1);
 expq[exp_tail]=32'd4;                           exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'h00361000;                    exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'h00100000 + 100*2560 + 200*4; exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd16;  exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd16;  exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd0;   exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd2560;exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd0;   exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd0;   exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd0;   exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd0;   exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=(32'd16<<16)|32'd16;             exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'h00010000; exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'h00010000; exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'h00010000; exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'h00010000; exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd0;   exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'd0;   exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=(32'd255<<24)|32'hffffff; exp_tail=(exp_tail+1)%EXPN;
 expq[exp_tail]=32'h86000000; exp_tail=(exp_tail+1)%EXPN;
end
endtask

task do_batch;
 integer n, with_apb, i, cx, cy, ang, scf, inv, cel, gj;
begin
 n=bn; with_apb=bapb;
 for(i=0;i<n;i=i+1) begin
  rnd_lo=-40; rnd_hi=680;  cx = rnd();
  rnd_lo=-40; rnd_hi=520;  cy = rnd();
  rnd_lo=0;   rnd_hi=1023; ang = rnd();
  scf = rnd_sc();
  sp_scf = scf; inv = rnd_inv();
  rnd_lo=0; rnd_hi=NCELLT-1; cel = rnd();
  sp_cx=cx; sp_cy=cy; sp_ang=ang; sp_scf=scf; sp_inv=inv; sp_cell=cel;
  push_sprite;
  expect_sprite;
 end
 kick_wait();
 wait_queue_drain();
 // APB 0x5c 描述符排在整批 sprite 之后提交（与期望顺序一致）
 if(with_apb!=0) begin apb_desc; wait_queue_drain(); end
end
endtask
integer bn, bapb;

integer i, cx, cy, ang, scf, inv, cel, gj;
initial begin
 reset=1; R=32'h1234abcd;
 repeat(20) @(posedge clk);
 reset=0;
 repeat(10) @(posedge clk);

 // 队列使能（idle_safe 下才允许）
 wr(16'h0054, 32'd1);

 // cel 几何
 for(i=0;i<8;i=i+1) begin
  rnd_lo=6; rnd_hi=64;  cw_[i]=rnd();
  rnd_lo=6; rnd_hi=64;  ch_[i]=rnd();
  rnd_lo=0; rnd_hi=cw_[i]-1; ax_[i]=rnd();
  rnd_lo=0; rnd_hi=ch_[i]-1; ay_[i]=rnd();
  src_[i]=32'h00360000 + i*32'h1000;
  wr(16'h0910, i[31:0]);
  wr(16'h0914, src_[i]);
  wr(16'h0918, {ch_[i][15:0], cw_[i][15:0]});
  wr(16'h091c, {ay_[i][15:0], ax_[i][15:0]});
 end
 wr(16'h0940, 32'h00100000);
 wr(16'h0944, 32'd14336);
 wr(16'h0948, 32'd128);
 wr(16'h094c, 32'd640<<16); cli0_g=0; cli1_g=640;

 // 纹理预填（引擎会读）
 for(i=0;i<32'h10000;i=i+4) mem[idx(32'h00360000+i)] = $random;

 // 场景 1：3 批（引擎带随机 stall，FIFO 会填满触发 sb_go 背压）
 bn=16; bapb=0; do_batch;
 bn=16; bapb=1; do_batch;
 bn=9;  bapb=0; do_batch;
 // 场景 2：裁剪窗口
 wr(16'h094c, (32'd500<<16)|32'd100); cli0_g=100; cli1_g=500;
 bn=16; bapb=0; do_batch;
 bn=5;  bapb=1; do_batch;
 // 场景 3：边界坐标（大量 drop / 负坐标）
 wr(16'h094c, 32'd640<<16); cli0_g=0; cli1_g=640;
 for(i=0;i<16;i=i+1) begin
  if(i%2!=0) begin rnd_lo=-80; rnd_hi=-1; cx=rnd(); rnd_lo=-80; rnd_hi=-1; cy=rnd(); end
  else begin rnd_lo=641; rnd_hi=700; cx=rnd(); rnd_lo=481; rnd_hi=540; cy=rnd(); end
  rnd_lo=0; rnd_hi=1023; ang=rnd();
  sp_scf=rnd_sc(); sp_inv=rnd_inv();
  rnd_lo=0; rnd_hi=7; cel=rnd();
  sp_cx=cx; sp_cy=cy; sp_ang=ang; sp_cell=cel;
  push_sprite;
  expect_sprite;
 end
 kick_wait(); wait_queue_drain();

 // 场景 4：ring fetch 与 sb packing 并发（板级 FAIL=0x201 的复现）。
 // 期望顺序：sb 批描述符在前（word19 → submit 立即 packing），ring 取指在
 // fetch_idle 门下等 packing 完成后进 FIFO，完整性不受影响。
 begin
  reg [31:0] ringbase; integer gj, k, m, hit;
  reg [31:0] exp4 [0:10*20-1];
  integer exp4_n;
  exp4_n=0;
  ringbase = 32'h00200000;
  for(gj=0;gj<20;gj=gj+1) mem[idx(ringbase)+gj] = 32'h60000000 + gj[31:0];  // 占位标记
  mem[idx(ringbase)+0] = 32'd4;
  mem[idx(ringbase)+1] = 32'h00361000;
  mem[idx(ringbase)+2] = 32'h00100000 + 120*2560 + 240*4;
  mem[idx(ringbase)+3] = 32'd8;  mem[idx(ringbase)+4] = 32'd8;
  mem[idx(ringbase)+5] = 32'd0;  mem[idx(ringbase)+6] = 32'd2560;
  mem[idx(ringbase)+7] = 32'd0;  mem[idx(ringbase)+8] = 32'd0;
  mem[idx(ringbase)+9] = 32'd14336; mem[idx(ringbase)+10] = 32'd128;
  mem[idx(ringbase)+11] = (32'd16<<16)|32'd16;
  mem[idx(ringbase)+12] = 32'h00010000; mem[idx(ringbase)+13] = 32'h00010000;
  mem[idx(ringbase)+14] = 32'h00010000; mem[idx(ringbase)+15] = 32'h00010000;
  mem[idx(ringbase)+16] = 32'd0; mem[idx(ringbase)+17] = 32'd0;
  mem[idx(ringbase)+18] = (32'd255<<24)|32'hffffff;
  mem[idx(ringbase)+19] = 32'h86000000;
  wr(16'h00b0, ringbase);
  // 8 颗 sprite：期望词存 exp4（不进有序队列）
  for(i=0;i<8;i=i+1) begin
   rnd_lo=-40; rnd_hi=680;  cx = rnd();
   rnd_lo=-40; rnd_hi=520;  cy = rnd();
   rnd_lo=0;   rnd_hi=1023; ang = rnd();
   scf = rnd_sc();
   sp_scf = scf; inv = rnd_inv();
   rnd_lo=0; rnd_hi=NCELLT-1; cel = rnd();
   sp_cx=cx; sp_cy=cy; sp_ang=ang; sp_scf=scf; sp_inv=inv; sp_cell=cel;
   push_sprite;
   ref_desc;
   if(ref_emit) begin
    for(gj=0;gj<20;gj=gj+1) exp4[exp4_n*20+gj] = ref_w[gj];
    exp4_n = exp4_n+1;
   end
  end
  // ring 描述符期望
  for(gj=0;gj<20;gj=gj+1) exp4[exp4_n*20+gj] = mem[idx(ringbase)+gj];
  exp4_n = exp4_n+1;
  // 并发：kick 后发射中段 bump tail——取指在途时 sb 提交需等 fetch_idle
  s4_mode = 1;
  wr(16'h0904, 32'd1);
  begin : wait_mid
   integer gd;
   gd=0;
   while(!(dut_sb.busy_r && dut_sb.phase==4'd14 && dut_sb.wcnt==10) && gd<5000) begin
    @(posedge clk); gd=gd+1;
   end
  end
  wr(16'h00b4, 32'd1);
  wait_queue_drain();
  // 多集匹配：每条期望描述符必须在 got 池里原样出现（不许缺字/损坏）
  for(k=0;k<exp4_n;k=k+1) begin
   hit=0;
   for(m=0;m<got_n && hit==0;m=m+1) begin
    hit=1;
    for(gj=0;gj<20;gj=gj+1)
     if(gotpool[m*20+gj] !== exp4[k*20+gj]) hit=0;
   end
   if(hit==0) begin
    errors=errors+1;
    $display("S4 MISS descriptor k=%0d (src=%08x w=%0d h=%0d)", k, exp4[k*20+1], exp4[k*20+3], exp4[k*20+4]);
   end
  end
  if(got_n != exp4_n) begin
   errors=errors+1;
   $display("S4 COUNT got=%0d exp=%0d", got_n, exp4_n);
  end
  s4_mode = 0;
  got_n = 0;
 end

 // 场景 5：op9 环内喂弹——packed 4 字/颗，队列拦截转喂 sprite_batch，
 // 期望产出 4 条 sb 描述符（op9 本体不进引擎）
 begin
  reg [31:0] ob; integer j;
  ob = 32'h00202000;   // f_base(0x200000)+1*4096（场景4已取走 slot0）
  mem[idx(ob)+0] = 32'd9;   // op 标记
  for(j=0;j<4;j=j+1) begin
   cx = 100+j*60; cy = 200+j*30; ang = 128+j*64;
   scf = 65536; inv = 65536; cel = j;
   mem[idx(ob)+1+4*j] = {cy[15:0], cx[15:0]};
   mem[idx(ob)+2+4*j] = scf;
   mem[idx(ob)+3+4*j] = inv;
   mem[idx(ob)+4+4*j] = (32'd255<<15) | ((j&31)<<10) | (ang & 1023);
   sp_cx=cx; sp_cy=cy; sp_ang=ang; sp_scf=scf; sp_inv=inv; sp_cell=cel;
   expect_sprite;
  end
  wr(16'h00b4, 32'd2);   // tail=2：取指器抓 op9
  begin : dbg_q
    integer d3;
    for(d3=0;d3<4000;d3=d3+1) begin
      @(posedge clk);
      if(dut_q.f_wr && dut_q.f_idx==5'd0)
        $display("FW0 t=%0t wp=%0d wdata=%h", $time, dut_q.wp, dut_q.f_wdata);
      if(dut_q.pop)
        $display("POP t=%0t rp=%0d cnt=%0d", $time, dut_q.rp, dut_q.count);
      if(dut_q.state==3'd1 && dut_q.index==5'd0)
        $display("CFG0 t=%0t fr=%h", $time, dut_q.cmd_word);
    end
  end
  wait_queue_drain();
  begin : dbg_f
    integer d2;
    for(d2=0;d2<40;d2=d2+1) begin
      @(posedge clk);
      $display("FSL t=%0t arv=%b arr=%b act=%b beat=%0d rv=%b rr=%b", $time, f_arvalid, f_arready, f_active, f_beat, f_rvalid, f_rready);
    end
  end
  $display("OP9 f_got=%0d f_tail=%0d f_state=%0d cap_desc=%0d exp_pend=%0d en=%b wp=%0d rp=%0d cnt=%0d", dut_q.f_got, dut_q.f_tail, dut_q.f_state, cap_desc, (exp_tail-exp_head+EXPN)%EXPN, dut_q.enabled, dut_q.wp, dut_q.rp, dut_q.count);
 end

 if(errors==0) $display("TB_SBQ PASS (%0d descriptors verified)", cap_desc);
 else $display("TB_SBQ FAIL errors=%0d verified=%0d", errors, cap_desc);
 $finish;
end

initial begin
 #4000000000;
 $display("TB_SBQ TIMEOUT errors=%0d", errors);
 $finish;
end
always @(posedge clk) begin
 if(!reset && dut_sb.access && dut_sb.pwrite && dut_sb.paddr==8'h30)
  $display("[%0t] COMMIT wr_i=%0d cell=%0d", $time, dut_sb.wr_i, dut_sb.t_cell);
end
endmodule
