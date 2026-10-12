// Verifies blit_dma Fill / Copy / Blend against a software golden model.
// Blend covers per-pixel alpha, the a==0 and a==255 fast paths, and colour-key skipping.
// The keyed pixels carry a NON-ZERO alpha on purpose: with keying off they blend, so the
// keyed checks can only pass if the hardware really suppressed the write.
// The behavioural AXI4 slave applies randomised read stalls.
`timescale 1ns/1ps
module tb_affine_bridge;
parameter FAST_FILL=0;
parameter TWO_ROWS=0;
parameter SERIAL_BG=0;
parameter PIPE_BG=0;
parameter PIPE_WR=0;
parameter READ_LATENCY=0;
parameter WRITE_LATENCY=67;
parameter SCAN_TRAFFIC=0;
integer max_blocks=0;
integer total_busy=0,cross_row_samples=0;
integer max_bg_n=0;
integer wide_ar_during_burst=0;
integer wide_ar_accepted_mid=0;
integer slv_pending=0, wide_ar_early_accept=0;
integer dma_two_slots=0, dma_ar_waiting=0, dma_ar_waiting_two=0;
wire fast_fill;wire [31:0] fill_color;
localparam BG=32'h00200000, SPR=32'h00360000;
localparam KEYV=32'h0000ff00;                       // key compares RGB only
localparam KEYPX=32'hd000ff00;                      // sprite pixel: RGB==KEYV, alpha=0xd0

integer errors=0;

reg clk=0; always #5 clk=~clk;
reg reset=1;
reg [15:0] paddr=0;
reg psel=0, penable=0, pwrite=0;
reg [31:0] pwdata=0;
wire [31:0] prdata;
wire pready, pslverr, irq;

wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready;
wire [31:0] wdata;  wire [3:0] wstrb; wire wlast, wvalid; reg wready;
reg  [1:0] bresp;   reg bvalid; wire bready;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready;
reg  [31:0] rdata;  reg  [1:0] rresp; reg rlast, rvalid; wire rready;


wire [31:0] sa_awaddr,sa_araddr;wire [7:0] sa_awlen,sa_arlen;
wire [2:0] sa_awsize,sa_arsize;wire [127:0] sa_wdata;reg [127:0] sa_rdata;
wire [15:0] sa_wstrb;wire sa_awvalid,sa_wvalid,sa_wlast,sa_bready,sa_arvalid,sa_rready;
wire sa_awready,sa_wready,sa_arready,sa_rvalid,sa_rlast;reg [1:0] sa_bresp,sa_rresp;reg sa_bvalid;
wire [31:0] dma_araddr;wire [7:0] dma_arlen;wire [2:0] dma_arsize;
wire dma_arvalid,dma_arready,dma_rvalid,dma_rready,dma_rlast;
wire [127:0] dma_rdata;wire [1:0] dma_rresp;
reg scan_enable=SCAN_TRAFFIC;reg [1:0] scan_state=0;reg [5:0] scan_beat=0;
reg [7:0] scan_gap=0;integer scan_bursts=0;
wire scan_ready,scan_rvalid,scan_last;wire [1:0] scan_resp;wire [127:0] scan_data;
wire scan_take=scan_gap[1:0]!=0;
axi_read_mux mux(.clk(clk),.reset(reset),
 .a_addr(dma_araddr),.a_len(dma_arlen),.a_size(dma_arsize),.a_valid(dma_arvalid),.a_ready(dma_arready),
 .a_data(dma_rdata),.a_resp(dma_rresp),.a_last(dma_rlast),.a_rvalid(dma_rvalid),.a_rready(dma_rready),
 .b_addr(32'h00500000),.b_len(8'd31),.b_size(3'd4),.b_valid(scan_state==1),.b_ready(scan_ready),
 .b_data(scan_data),.b_resp(scan_resp),.b_last(scan_last),.b_rvalid(scan_rvalid),.b_rready(scan_take),
 .c_addr(32'h0),.c_len(8'd0),.c_size(3'd0),.c_valid(1'b0),.c_ready(),
 .c_data(),.c_resp(),.c_last(),.c_rvalid(),.c_rready(1'b0),
 .m_addr(sa_araddr),.m_len(sa_arlen),.m_size(sa_arsize),.m_valid(sa_arvalid),.m_ready(sa_arready),
 .m_data(sa_rdata),.m_resp(sa_rresp),.m_last(sa_rlast),.m_rvalid(sa_rvalid),.m_rready(sa_rready),
 .depth_limit_i(4'd0),.cnt_o()); // 0 = legacy DEPTH cap; new probe ports must be tied
always @(posedge clk)if(!reset)begin
 scan_gap<=scan_gap+1;
 case(scan_state)
  0:if(scan_enable&&scan_gap==0)scan_state<=1;
  1:if(scan_ready)begin scan_state<=2;scan_beat<=0;end
  2:if(scan_rvalid&&scan_take)begin
   if(scan_resp!=0||scan_last!=(scan_beat==31))$fatal(1,"scan response misrouted");
   for(integer lane=0;lane<4;lane=lane+1)
    if(scan_data[lane*32+:32]!==32'hfeed0000+scan_beat*4+lane)$fatal(1,"scan pixel corrupted");
   if(scan_last)begin scan_state<=0;scan_bursts=scan_bursts+1;end
   else scan_beat<=scan_beat+1;
  end
 endcase
end
axi_bridge_128 #(.FAST_FILL(FAST_FILL)) bridge(.clk(clk),.reset(reset),
 .e_fill(fast_fill),.e_fill_color(fill_color),
 .e_awaddr(awaddr),.s_awaddr(sa_awaddr),
 .e_awlen(awlen),.s_awlen(sa_awlen),
 .e_awvalid(awvalid),.s_awvalid(sa_awvalid),
 .e_awready(awready),.s_awready(sa_awready),
 .e_wdata(wdata),.s_wdata(sa_wdata),
 .e_wstrb(wstrb),.s_wstrb(sa_wstrb),
 .e_wlast(wlast),.s_wlast(sa_wlast),
 .e_wvalid(wvalid),.s_wvalid(sa_wvalid),
 .e_wready(wready),.s_wready(sa_wready),
 .e_bresp(bresp),.s_bresp(sa_bresp),
 .e_bvalid(bvalid),.s_bvalid(sa_bvalid),
 .e_bready(bready),.s_bready(sa_bready),
 .e_araddr(araddr),.s_araddr(dma_araddr),
 .e_arlen(arlen),.s_arlen(dma_arlen),
 .e_arvalid(arvalid),.s_arvalid(dma_arvalid),
 .e_arready(arready),.s_arready(dma_arready),
 .e_rdata(rdata),.s_rdata(dma_rdata),
 .e_rresp(rresp),.s_rresp(dma_rresp),
 .e_rlast(rlast),.s_rlast(dma_rlast),
 .e_rvalid(rvalid),.s_rvalid(dma_rvalid),
 .e_rready(rready),.s_rready(dma_rready),
 .s_awsize(sa_awsize),.s_arsize(dma_arsize));
// ---------------- behavioural AXI4 slave over a 3 MiB DDR window ----------------
localparam NW=32'hc00000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

reg [31:0] waddr_r; reg [7:0] wlen_r, wcnt; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg [1:0] rstate=0; reg rv=0;
reg [7:0] seed=8'h5a;
integer response_delay=0,delayed_responses=0,overlapped_reads=0;
reg inject_bg_error=0,inject_write_error=0,write_error_sent=0;
integer read_delay=0,write_error_overlaps=0;

function automatic bit stall(); begin seed={seed[6:0],seed[7]^seed[5]^seed[3]}; stall=seed[0]; end endfunction

always @(posedge clk) begin
 if(reset) begin
  wactive<=0; wcnt<=0; sa_bvalid<=0; rstate<=0; rv<=0; rcnt<=0;response_delay<=0;
 end else begin
  // ---- write channel ----
  if(sa_bvalid && sa_bready)begin
   sa_bvalid<=0;
   if(sa_bresp!=0)begin write_error_sent<=1;if(rstate!=0)write_error_overlaps<=write_error_overlaps+1;end
  end
  if(response_delay>0)begin
   response_delay<=response_delay-1;
   if(!u.core.busy||u.core.done||bvalid)$fatal(1,"engine/bridge completes before DDR write response");
   if(response_delay==1)begin sa_bvalid<=1;sa_bresp<=inject_write_error&&!write_error_sent?2'b10:2'b00;delayed_responses<=delayed_responses+1;end
  end
  if(sa_awvalid && sa_awready) begin waddr_r<=sa_awaddr; wlen_r<=sa_awlen; wcnt<=0; wactive<=1; end
  if(wactive && sa_wvalid && sa_wready) begin
   for(integer lane=0;lane<16;lane=lane+1)if(sa_wstrb[lane])mem[idx(waddr_r)+lane/4][(lane%4)*8+:8]<=sa_wdata[lane*8+:8];
   waddr_r<=waddr_r+16;
   if(wcnt==wlen_r) begin wactive<=0; response_delay<=WRITE_LATENCY+ws[5:0]; end
   else wcnt<=wcnt+1;
  end
  // ---- read channel (random stalls) ----
  if(rstate==0) begin
   if(sa_arvalid && sa_arready) begin raddr_r<=sa_araddr; rlen_r<=sa_arlen; rcnt<=0; rstate<=1;read_delay<=(inject_write_error&&sa_araddr<32'h00300000) ? 256 : READ_LATENCY; end
  end else begin
   if(read_delay>0)read_delay<=read_delay-1;
   else if(!rv && !stall()) begin rv<=1; sa_rdata<={mem[idx(raddr_r)+3],mem[idx(raddr_r)+2],mem[idx(raddr_r)+1],mem[idx(raddr_r)]}; sa_rresp<=(inject_bg_error&&raddr_r<32'h00300000)?2'b10:2'b00; end
   else if(rv && sa_rready) begin
    rv<=0; raddr_r<=raddr_r+16;
    if(rcnt==rlen_r) rstate<=0; else rcnt<=rcnt+1;
   end
  end
 end
end
assign sa_awready = !wactive && !sa_bvalid && response_delay==0 && ws[3];
reg [7:0] ws=8'hb7;
always @(posedge clk) ws<={ws[6:0],ws[7]^ws[5]^ws[4]^ws[3]};
assign sa_wready = wactive && ws[0];
assign sa_arready = (rstate==0) && ws[2];
assign sa_rvalid  = rv;
assign sa_rlast   = rv && (rcnt==rlen_r);

// ---------------- golden model ----------------
function automatic [31:0] gold(input [31:0] f, input [31:0] b);
 reg [7:0] a, ia; reg [15:0] s0,s1,s2; reg [7:0] r0,r1,r2;
 begin
  a=f[31:24];
  if(a==8'hff) gold=f;
  else if(a==8'h00) gold=b;
  else begin
   ia=8'hff-a;
   s0=f[23:16]*a + b[23:16]*ia; r0=(s0+(s0>>8)+16'd1)>>8;
   s1=f[15:8]*a  + b[15:8]*ia;  r1=(s1+(s1>>8)+16'd1)>>8;
   s2=f[7:0]*a   + b[7:0]*ia;   r2=(s2+(s2>>8)+16'd1)>>8;
   gold={8'hff,r0,r1,r2};
  end
 end
endfunction

function automatic [31:0] sprpx(input integer x, input integer y);
 reg [7:0] a, r, g, b;
 begin
  if(x<3||y<3||x>=13||y>=13)      sprpx=32'h00000000;   // alpha 0
  else if(x>=6&&x<10&&y>=6&&y<10) sprpx=KEYPX;          // keyed, alpha 0xd0
  else if(x==4&&y==4)             sprpx=32'hffaabbcc;   // alpha 255 fast path
  else begin
   a=(x+y)*7; r=(x*13)&255; g=(y*11)&255; b=(255-x*11)&255;
   sprpx={(32'(a))<<24}|((32'(r))<<16)|((32'(g))<<8)|32'(b);
  end
 end
endfunction
function automatic [31:0] bgpx(input integer x, input integer y);
 begin
  bgpx=(32'hff<<24)|((32'((x*17)&255))<<16)|((32'((y*17)&255))<<8)|32'(((x+y)*9)&255);
 end
endfunction

// ---------------- APB helpers ----------------
task wr(input [15:0] a, input [31:0] d);
 begin
  @(negedge clk); paddr=a; pwdata=(a==16'h44)?(d|(TWO_ROWS?512:0)|(SERIAL_BG?1024:0)|(PIPE_BG?2048:0)|(PIPE_WR?4096:0)):d; psel=1; pwrite=1; penable=0;
  @(negedge clk); penable=1;
  @(posedge clk);
  while(!pready) @(posedge clk);
  @(negedge clk); psel=0; penable=0; pwrite=0;
 end
endtask
task rd(input [15:0] a, output [31:0] d);
 begin
  @(negedge clk); paddr=a; psel=1; pwrite=0; penable=0;
  @(negedge clk); penable=1;
  @(posedge clk); d=prdata;
  @(negedge clk); psel=0; penable=0;
 end
endtask
task wait_done;
 integer t; reg [31:0] st;
 begin
  t=0; st=0;
  // status = {.., ddr_ready(b3), error(b2), done(b1), busy(b0)}
  while(!st[1] && t<200000) begin rd(16'h04,st); t=t+1; end
  if(!st[1]) begin
   for(integer ci=0;ci<4;ci=ci+1)
    $display("CTX%0d occ=%b aw=%b rr=%b dl=%0d nb=%0d wd=%0d cnt=%0d win=%0d head=%0d rp=%0d wp=%0d",
      ci,bridge.r_occ[ci],bridge.r_aw[ci],bridge.r_rr[ci],bridge.r_dl[ci],bridge.r_nb[ci],bridge.r_wd[ci],
      bridge.rf_cnt[ci],bridge.rf_win[ci],bridge.rf_head[ci],bridge.rf_rp[ci],bridge.rf_wp[ci]);
   $display("STATE qn=%0d qh=%0d qt=%0d isel=%0d rsel=%0d dh=%0d d_off=%0d d_hok=%b d_more=%b e_rvalid=%b ar_valid=%b core=%0d",
      bridge.qn,bridge.qh,bridge.qt,bridge.isel,bridge.rsel,bridge.dh,bridge.d_off,bridge.d_hok,bridge.d_more,
      bridge.e_rvalid,bridge.s_arvalid,u.core.state);
   $fatal(1,"timeout");
  end
  else if(st[2]) begin
   rd(16'h34,st); $display("FAIL: blit error_code %h",st); errors=errors+1;
  end
 end
endtask
task start;
 begin wr(16'h08,1); wait_done; #40; end
endtask


integer source_reads=0,bg_reads=0,writes=0,narrow_writes=0;
integer max_wpend=0;         // peak outstanding non-fill write bursts (WRP2)
integer wide_early_wait=0;   // wide AR already presented while previous wide burst still drains
reg held_ar=0;integer narrow_out=0;reg [39:0] ar_payload;
// PIPE_BG lets the affine background reader hold two narrow bursts in flight;
// every other path is strictly single-outstanding, so the bound stays 1 there.
localparam MAX_NARROW_OUT=PIPE_BG?4:1;   // four background-read slots (BG_SLOTS=4)
always @(posedge clk)if(!reset)begin
 if(held_ar&&(!arvalid||{araddr,arlen}!==ar_payload))$fatal(1,"stalled AR changed or cancelled");
 held_ar=arvalid&&!arready;ar_payload={araddr,arlen};
 if(arvalid&&arready)begin
  if(narrow_out>=MAX_NARROW_OUT)$fatal(1,"narrow reads exceeded outstanding bound %0d",MAX_NARROW_OUT);
  narrow_out=narrow_out+1;
 end
 if(rvalid&&rready&&rlast)narrow_out=narrow_out-1;
 if(narrow_out<0||narrow_out>MAX_NARROW_OUT)$fatal(1,"narrow outstanding out of range: %0d",narrow_out);
 if(u.core.done&&narrow_out!=0)$fatal(1,"done before accepted RLAST");
 // WRP2: bound outstanding write B responses at 2; every command drains them to
 // zero before done (cross-command WAR and write-error drain both rely on this).
 if(PIPE_WR&&u.core.w_pend>3'd2)$fatal(1,"write outstanding exceeded 2: %0d",u.core.w_pend);
 if(u.core.w_pend>max_wpend)max_wpend=u.core.w_pend;
 if(u.core.done&&u.core.w_pend!=3'd0)$fatal(1,"done with %0d write B responses outstanding",u.core.w_pend);
 if(u.core.sample_feed&&(u.core.b_busy[u.core.r_buf]||u.core.b_valid[u.core.r_buf]))
  $fatal(1,"sampler overwrote a row owned by the writer");
 if(u.core.busy)total_busy=total_busy+1;
 if(u.core.bg_n>max_bg_n)max_bg_n=u.core.bg_n;
 if(u.core.sample_feed&&u.core.bg_rx_active&&u.core.r_buf!=u.core.bg_rx_buf)
  cross_row_samples=cross_row_samples+1;
 if(u.core.rd_blocks-u.core.wr_blocks>max_blocks)max_blocks=u.core.rd_blocks-u.core.wr_blocks;
 if(u.core.r_buf>(TWO_ROWS?1:3)||u.core.w_buf>(TWO_ROWS?1:3))$fatal(1,"row buffer index exceeded mode");
 if(wvalid&&wready)narrow_writes=narrow_writes+1;
 if(u.core.affine&&arvalid&&arready&&u.core.r_state==u.core.R_SAMPLE&&u.core.sample_received<u.core.r_beats)
  overlapped_reads=overlapped_reads+1;
 for(integer bg_slot=0;bg_slot<4;bg_slot=bg_slot+1)
  if(u.core.affine&&wvalid&&u.core.bg_occ[bg_slot]&&u.core.bg_sbuf[bg_slot]==u.core.w_buf)
   $fatal(1,"writing a row before its background read completed");
 if(arvalid&&arready)begin
  if(araddr>=32'h00300000)source_reads=source_reads+arlen+1;
  else bg_reads=bg_reads+arlen+1;
  if({1'b0,araddr[11:0]}+((arlen+1)*4)>4096)$fatal(1,"AR page crossing");
 end
 // A wide AR waiting while the previous wide burst still drains proves the engine
 // pre-positioned the next request; a real multi-inflight controller hides DRAM
 // latency by accepting it, this serial slave model merely back-pressures it.
 if(sa_arvalid&&!sa_arready&&rstate!=0&&mux.ar_owner==0&&mux.head==0)
  wide_early_wait=wide_early_wait+1;
 // Independent of arready: was a wide AR even PRESENTED while the slave streamed a
 // burst? Distinguishes "never offered" from "offered and accepted immediately".
 if(sa_arvalid&&rstate!=0&&mux.ar_owner==0&&mux.head==0)wide_ar_during_burst=wide_ar_during_burst+1;
 if(sa_arvalid&&sa_arready&&rstate!=0&&mux.ar_owner==0&&mux.head==0)wide_ar_accepted_mid=wide_ar_accepted_mid+1;
 // Slave-side: an AR accepted while another burst is already outstanding is the
 // real proof the engine pre-positioned the next request (independent of rstate).
 if(sa_arvalid&&sa_arready)begin
  if(slv_pending>0)wide_ar_early_accept=wide_ar_early_accept+1;
  slv_pending=slv_pending+1;
 end
 if(sa_rvalid&&sa_rready&&sa_rlast)slv_pending=slv_pending-1;
 // Who holds the second AR? DMA-side view: both slots occupied, and is a slot's AR
 // still unaccepted (bg_ar) while the other slot's read is in flight?
 if(u.core.bg_n>=2)dma_two_slots=dma_two_slots+1;
 if(u.core.bg_ar!=0)dma_ar_waiting=dma_ar_waiting+1;
 if(u.core.bg_n>=2&&u.core.bg_ar!=0)dma_ar_waiting_two=dma_ar_waiting_two+1;
 if(awvalid&&awready)begin
  writes=writes+awlen+1;
  if({1'b0,awaddr[11:0]}+((awlen+1)*4)>4096)$fatal(1,"AW page crossing");
 end
 if(sa_wvalid&&sa_wready&&sa_wlast!=(wcnt==wlen_r))$fatal(1,"WLAST");
end
function automatic [31:0] shade(input [31:0] p,t,a);
 integer c,v;reg [31:0] q;
 begin q=0;for(c=0;c<4;c=c+1)begin
 v=(((p>>(c*8))&255)*((t>>(c*8))&255))/255;
 if(c<3)v=v+((a>>(c*8))&255);
 if(v>255)v=255;q=q|(v<<(c*8));end shade=q;end
endfunction
integer cases=0;
// Golden computes destination pixels independently from per-row hardware sampling.
task affine_case(input integer tw,th,dw,dh,u0,v0,du,dv,ru,rv,
 input [31:0] tint,add,source,flags,input integer pattern);
 integer x,y,u,v,before_src,before_bg,before_wr;reg [31:0] p,expected,st;reg [31:0] dst;
 begin
 dst=(cases%2?BG:32'h00400000)+4080;
 for(y=0;y<dh;y=y+1)for(x=0;x<dw+2;x=x+1)mem[idx(dst+y*2048+x*4)]=bgpx(x,y);
 if(pattern>=0)for(y=0;y<th;y=y+1)for(x=0;x<tw;x=x+1)begin
 p=32'hff000000|((x*47+y*17)&255)<<16|((y*33+x*11)&255)<<8|((x*7+y*43)&255);
 if(pattern==0 && (x<2||y<2||y>=th-2||x==tw-1))p=0;
 if(pattern==1)p=(p&32'hffffff)|(((x*31+y*7)&255)<<24);
 if(pattern==2)p=0;
 mem[idx(source+(y*tw+x)*4)]=p;
 end
 wr('h0c,4);wr('h10,source);wr('h14,dst);wr('h18,dw);wr('h1c,dh);wr('h24,2048);wr('h44,flags);
 wr('h70,(th<<16)|tw);wr('h74,u0);wr('h78,v0);wr('h7c,du);wr('h80,dv);wr('h84,ru);wr('h88,rv);wr('h8c,tint);wr('h90,add);
 before_src=source_reads;before_bg=bg_reads;before_wr=writes;
 rd('h54,st);if(st[0])begin wr('h5c,1);wait_done;end else start;
 for(y=0;y<dh;y=y+1)for(x=0;x<dw+2;x=x+1)begin
 expected=bgpx(x,y);
 if(x<dw)begin
 u=(u0+x*du+y*ru)>>>16;v=(v0+x*dv+y*rv)>>>16;p=0;
 if(u>=0&&v>=0&&u<tw&&v<th)p=mem[idx(source+(v*tw+u)*4)];
 expected=gold(shade(p,tint,add),expected);
 end
 if(mem[idx(dst+y*2048+x*4)]!==expected)begin
 if(errors<12)$display("case %0d %0d,%0d got %h expected %h",cases,x,y,mem[idx(dst+y*2048+x*4)],expected);
 errors=errors+1;
 end
 end
 if(pattern<0&&source_reads!=before_src)$fatal(1,"cache hit read DDR");
 if(pattern==2&&(bg_reads!=before_bg||writes!=before_wr))$fatal(1,"transparent image generated traffic");
 if(pattern==0&&tint[31:24]==255&&bg_reads!=before_bg)$fatal(1,"binary alpha read background");
 if(errors)$fatal(1,"pixel differences %0d",errors);
 cases=cases+1;
 end
endtask
task fill_case(input integer offset,width,height,stride);
 integer x,y,old_narrow;reg [31:0] destination;
 begin
  destination=32'h00400000+offset;
  for(y=0;y<height;y=y+1)for(x=-4;x<width+4;x=x+1)mem[idx(destination+y*stride+x*4)]=32'habc12345;
  wr('h0c,1);wr('h14,destination);wr('h18,width);wr('h1c,height);wr('h24,stride);wr('h28,32'hff781234);
  old_narrow=narrow_writes;start;
  if(FAST_FILL&&narrow_writes!=old_narrow)$fatal(1,"fast fill sent redundant narrow pixels");
  for(y=0;y<height;y=y+1)for(x=-4;x<width+4;x=x+1)
   if(mem[idx(destination+y*stride+x*4)]!==(x>=0&&x<width?32'hff781234:32'habc12345))$fatal(1,"fill edge/row width=%0d x=%0d y=%0d",width,x,y);
 end
endtask
integer k,old_reads,old_writes;reg [31:0] st;
initial begin
 for(k=0;k<128;k=k+1)mem[idx(32'h00500000)+k]=32'hfeed0000+k;
 #200;reset=0;#50;
 wr('h44,0);wr('h48,256);
 if(FAST_FILL)begin
  for(integer lane=0;lane<4;lane=lane+1)begin
   fill_case(4080+lane*4,1,2,16384);fill_case(4080+lane*4,3,2,16384);
   fill_case(4080+lane*4,4,2,16384);fill_case(4080+lane*4,5,2,16384);
   fill_case(4080+lane*4,127,2,16384);fill_case(4080+lane*4,128,2,16384);
   fill_case(4080+lane*4,129,2,16384);fill_case(4080+lane*4,255,2,16384);
   fill_case(4080+lane*4,256,2,16384);fill_case(4080+lane*4,257,2,16384);
   fill_case(4080+lane*4,640,2,16384);fill_case(4080+lane*4,2048,2,16384);
  end
  $display("PASS: 48 direct 128-bit fill cases, all starting lanes, page splits, tails and strides");
 end
 wr('h48,128);
 for(k=0;k<4;k=k+1)affine_case(32,32,32,32,0,0,65536,0,0,65536,'hffffffff,0,SPR+k*4,256,1);
 wr('h48,32);
 affine_case(24,16,24,18,0,0,65536,0,0,65536,'hffffffff,0,SPR,256,0);
 affine_case(24,16,16,24,0,15*65536,0,-65536,65536,0,'hffffffff,0,SPR,0,-1);
 affine_case(24,16,48,32,23*65536,0,-32768,0,0,32768,'hffffffff,0,SPR,0,-1);
 affine_case(24,16,31,28,-3*65536,3*65536,55000,-27000,27000,55000,'ha088ff77,'h002033e0,SPR,0,-1);
 affine_case(48,64,130,70,-65536,-65536,32768,12000,-3000,65536,'hfffedecc,'h00010203,'h00800ff0,256,1);
 affine_case(48,64,24,32,0,0,131072,0,0,131072,'hffffffff,0,'h00800ff0,0,-1);
 affine_case(64,64,64,64,0,0,65536,0,0,65536,'hffffffff,0,'h00800ff0,256,0);
 affine_case(64,64,64,64,0,0,65536,0,0,65536,'hffffffff,0,'h00800ff0,256,2);
 wr('h54,1);wr('h48,128);
 for(k=0;k<18;k=k+1)begin
 affine_case(16+k%3*8,24,67,43,-32768,k*10000,20000+k*3300,6500-k*3700,k*1700-7000,91000-k*4300,'h8033ccff,'h000f2080,SPR+k*4096,0,1);
 affine_case(16+k%3*8,24,67,43,-32768,k*10000,20000+k*3300,6500-k*3700,k*1700-7000,91000-k*4300,'h8033ccff,'h000f2080,SPR+k*4096,0,-1);
 end
 // Queue snapshots: submit different transforms without waiting for completion.
 wr('h54,0);wr('h0c,4);wr('h10,SPR);wr('h70,'h00010001);
 mem[idx(SPR)]=32'hffffffff;wr('h44,256);wr('h18,1);wr('h1c,1);wr('h74,0);wr('h78,0);wr('h7c,0);wr('h80,0);wr('h84,0);wr('h88,0);wr('h90,0);
 wr('h54,1);
 for(k=0;k<12;k=k+1)begin wr('h14,BG+k*4);wr('h8c,32'hff000000+k*65536);wr('h5c,1);end
 wait_done;
 for(k=0;k<12;k=k+1)if(mem[idx(BG+k*4)]!==32'hff000000+k*65536)$fatal(1,"snapshot");
 wr('h54,0);wr('h10,'h00cffffc);wr('h70,'h00010002);wr('h08,1);
 repeat(20)@(negedge clk);rd('h04,st);if(!st[2])$fatal(1,"out of app bound accepted");
 wr('h10,SPR);wr('h70,'h00410001);wr('h08,1);
 repeat(20)@(negedge clk);rd('h04,st);if(!st[2])$fatal(1,"invalid texture accepted");
 // The game center widened the engine's destination aperture to 0x00800000
 // (ECS map windows at 0x00600000/0x006E1000), so the out-of-bound probe has to
 // sit on the new edge, just inside the application image.
 wr('h70,'h00010001);wr('h14,'h00800000);wr('h08,1);
 repeat(20)@(negedge clk);rd('h04,st);if(!st[2])$fatal(1,"out of destination bound accepted");
 scan_enable=0;wait(scan_state==0);
 // A read error can arrive before sampling finishes. Drain the read, reject
 // the incomplete row, and allow a subsequent clean command to recover.
 wr('h14,BG+8192);wr('h18,96);wr('h1c,8);wr('h70,'h00010001);wr('h8c,'h80ffffff);
 old_writes=writes;inject_bg_error=1;wr('h08,1);
 st=0;k=0;while(!st[1]&&k<40000)begin rd('h04,st);k=k+1;end
 if(!st[1]||!st[2])$fatal(1,"background read error not reported");
 rd('h34,st);if(st!=4)$fatal(1,"wrong background error code");
 if(writes!=old_writes||rstate!=0||rv||bridge.qn!=0)$fatal(1,"failed background row published or not drained: writes %0d/%0d rstate=%0d rv=%0d qn=%0d core=%0d bgn=%0d sample=%0d",writes,old_writes,rstate,rv,bridge.qn,u.core.r_state,u.core.bg_n,u.core.sample_received);
 inject_bg_error=0;
 affine_case(8,8,8,8,0,0,65536,0,0,65536,'h80ffffff,0,SPR,256,1);
 // Inject a failed write while the next row's background read is pending.
 mem[idx(SPR)]=32'h80123456;
 wr('h0c,4);wr('h10,SPR);wr('h14,BG+16384);wr('h18,96);wr('h1c,4);wr('h24,2048);
 wr('h70,'h00010001);wr('h74,0);wr('h78,0);wr('h7c,0);wr('h80,0);wr('h84,0);wr('h88,0);wr('h8c,'hffffffff);wr('h44,256);
 inject_write_error=1;wr('h08,1);st=0;k=0;
 while(!st[1]&&k<40000)begin rd('h04,st);k=k+1;end
 if(!st[1]||!st[2])$fatal(1,"write failure not reported");
 rd('h34,st);if(st!=3)$fatal(1,"wrong write error code");
 if(rstate!=0||rv||bridge.qn!=0||wactive||sa_bvalid||response_delay!=0)$fatal(1,"write failure completed before outstanding traffic drained");
 if(write_error_overlaps==0)$fatal(1,"missing write error with concurrent read");
 inject_write_error=0;
 affine_case(8,8,8,8,0,0,65536,0,0,65536,'h80ffffff,0,SPR,256,1);
 $display("Write error overlapping background read drained and recovered");
 if(overlapped_reads<100)$fatal(1,"early background read coverage missing");
 $display("Early background reads overlapped with sampling=%0d; read error drain/recovery checked",overlapped_reads);
 if(delayed_responses<100)$fatal(1,"missing delayed DDR response coverage");
 $display("Delayed DDR responses checked=%0d; third framebuffer and upper bound checked",delayed_responses);
 $display("Row buffers: two_mode=%0d max_inflight=%0d",TWO_ROWS,max_blocks);
 if(SCAN_TRAFFIC&&scan_bursts<100)$fatal(1,"missing competing scan traffic");
 $display("Competing scan bursts=%0d (all pixels verified)",scan_bursts);
 $display("Background pipeline: serial=%0d pipe=%0d cycles=%0d cross_row_samples=%0d max_bg_inflight=%0d wide_early_wait=%0d during=%0d mid=%0d early=%0d",SERIAL_BG,PIPE_BG,total_busy,cross_row_samples,max_bg_n,wide_early_wait,wide_ar_during_burst,wide_ar_accepted_mid,wide_ar_early_accept);
 $display("DMA slots: two_slots=%0d ar_waiting=%0d ar_waiting_two=%0d",dma_two_slots,dma_ar_waiting,dma_ar_waiting_two);
 if(!SERIAL_BG&&cross_row_samples<100)$fatal(1,"missing concurrent later-row sampling");
 if(PIPE_BG&&max_bg_n<2)$fatal(1,"two-slot background read never reached two in flight");
 if(PIPE_BG&&wide_early_wait<100)$fatal(1,"second wide AR never pre-positioned during prior burst");
 if(!PIPE_BG&&wide_early_wait!=0)$fatal(1,"serial reader pre-positioned a wide AR");
 if(max_blocks<(TWO_ROWS?2:3))$fatal(1,"row read-ahead not exercised");
 if(PIPE_WR&&max_wpend<2)$fatal(1,"write pipeline never reached two outstanding");
 $display("Write pipeline: PIPE_WR=%0d max_write_outstanding=%0d",PIPE_WR,max_wpend);
 $display("PASS: affine %0d golden frames, tint/alpha, cache hits/reload, page splits, queue snapshots and bounds",cases);$finish;
end

initial begin #100000000; $fatal(1,"global timeout"); end

blit_queue #(.FAST_FILL(FAST_FILL)) u(
 .m_fill(fast_fill),.m_fill_color(fill_color),
 .clk(clk),.reset(reset),.ddr_ready(1'b1),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
 .prdata(prdata),.pready(pready),.pslverror(pslverr),.irq(irq),
 .m_awaddr(awaddr),.m_awlen(awlen),.m_awvalid(awvalid),.m_awready(awready),
 .m_wdata(wdata),.m_wstrb(wstrb),.m_wlast(wlast),.m_wvalid(wvalid),.m_wready(wready),
 .m_bresp(bresp),.m_bvalid(bvalid),.m_bready(bready),
 .m_araddr(araddr),.m_arlen(arlen),.m_arvalid(arvalid),.m_arready(arready),
 .m_rdata(rdata),.m_rresp(rresp),.m_rlast(rlast),.m_rvalid(rvalid),.m_rready(rready));
endmodule
