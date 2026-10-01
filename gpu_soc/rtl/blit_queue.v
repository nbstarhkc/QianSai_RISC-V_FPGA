`timescale 1ns/1ps
`include "rtl/efx_bram_sdp.v"
module blit_queue #(parameter FAST_FILL=0, parameter TILE_BUFFER=0)(
 input wire clk, reset, ddr_ready,
 input wire [15:0] paddr,
 input wire psel, penable, pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pready, pslverror, irq,
 /* fe 推人口（2026-10-01）：GPU 前端的描述符经内部 BRAM 队列直接进命令队列,
  * 不再走 AXI 写 DDR(绕开合并器多写主响应缺陷)。取指器空闲时才拉取。 */
 input  wire        fe_vld,
 input  wire [31:0] fe_data,
 input  wire        fe_sof,
 input  wire        fe_eof,
 output wire        fe_rdy,
 output wire [31:0] m_awaddr,
 output wire [7:0] m_awlen,
 output wire m_awvalid, input wire m_awready,
 output wire [31:0] m_wdata,
 output wire [3:0] m_wstrb,
 output wire m_wlast, m_wvalid, input wire m_wready,
 input wire [1:0] m_bresp, input wire m_bvalid, output wire m_bready,
 output wire [31:0] m_araddr,
 output wire [7:0] m_arlen,
 output wire m_arvalid, input wire m_arready,
 input wire [31:0] m_rdata,
 input wire [1:0] m_rresp,
 input wire m_rlast, m_rvalid, output wire m_rready,
 // Independent command-fetch read master (DDR command ring, 128-bit wide).
 // CPU writes 20-word (80 B, 16 B-aligned) descriptors to DDR, then kicks
 // 0xb0=addr / 0xb4=count; this engine bursts each descriptor straight into
 // the same command FIFO the APB staging path feeds, so execution is unchanged.
 output wire [31:0] f_araddr,
 output wire [7:0]  f_arlen,
 output wire [2:0]  f_arsize,
 output wire        f_arvalid,
 input wire         f_arready,
 input wire [127:0] f_rdata,
 input wire [1:0]   f_rresp,
 input wire         f_rlast, f_rvalid,
 output wire        f_rready,
 output wire m_fill,
 output wire [31:0] m_fill_color,
 output wire [15:0] perf_events
);
// Ordered APB command FIFO. Legacy mode at reset preserves the original register
// interface and boot tests. In queued mode configuration writes update staging;
// writing 0x5c snapshots all 20 words, including burst cap. No framebuffer reads
// or CPU writes may cross a queue fence. A failed descriptor stops the queue.
// 50 QBL1 ID, 54 enable (idle only), 58 {fault,active,count}, 5c submit,
// 60 cumulative engine cycles, 64 completed commands, 68 first error code.
localparam Q_IDLE=0,Q_CONFIG=1,Q_START=2,Q_WAIT=3,Q_CYCLES=4,Q_ERROR=5;
reg enabled, fault;
reg [2:0] state;
reg [3:0] wp,rp;reg [4:0] index;
// Count reserves the descriptor being packed; only completed slots may pop.
reg [4:0] count;
reg [639:0] staging, packed_command;
reg packing;
reg [4:0] pack_index;
reg [3:0] read_slot;
// A narrow 512x32 store replaces the shallow 16x640 memory. Snapshot first,
// then serialize, so software may prepare the next descriptor concurrently.
// Official efx_bram SDP (2 x EFX_RAM10 512x16). The IP read port is already
// registered and holds while re=0, so fifo_read is just that output.
reg [31:0] total_cycles,completed,first_error;
// ===========================================================================
// DDR command-ring fetch: burst a 20-word (80 B, 16 B-aligned) descriptor per
// AXI AR (5 x 16 B beats) into the same FIFO the APB staging path uses. Word
// order matches cfg_addr index 0..19, so the downstream Q_CONFIG engine is
// untouched and the two submit paths are pixel equivalent.
//   beat0: op src dst w ; beat1: h ss ds color ; beat2: key flags cap twth ;
//   beat3: u v du dv    ; beat4: ru rv tint add
// ===========================================================================
localparam F_IDLE=3'd0,F_AR=3'd1,F_RCV=3'd2,F_SER=3'd3;
localparam [19:0] F_TIMEOUT=20'd200000;
reg [2:0] f_state;
reg [31:0] f_base;                  /* ring base (16 B aligned), written once */
reg [31:0] f_tail;                  /* absolute #descriptors produced by the CPU */
reg [31:0] f_got;                   /* absolute #descriptors fetched into the FIFO */
reg [2:0] f_beat;
reg [1:0] f_ser;
reg [127:0] f_hold;
reg [19:0] f_to;
/* Continuous circular DMA. The fetcher owns no per-batch kick state: it takes
   the next descriptor whenever the producer tail is ahead, the 16-deep command
   FIFO has room and the APB packer is idle. The slot index is the low bits of
   the absolute fetch count, so the address wraps over the power-of-two ring
   with no CPU join. f_remain below is diagnostic only (read back at 0xb4). */
localparam [11:0] RING_SLOTS_HW=12'd2048;
wire [10:0] f_slot = f_got[10:0];
/* Sparse ring: descriptors are 4 KiB apart so every slot aliases the SAME D-cache
   sets (the CPU D-cache is 4 KiB, 1-way). The streaming ring then occupies only
   its few cache lines instead of evicting the working set; 64 slots*4 KiB =
   256 KiB of DDR address space (only 64*80 B actually hold data).
   Depth is the rRootage fix: with 16 slots the CPU ran 16 commands ahead of
   completion and spent ~5 ms/frame blocked in ring_slot while the ordered engine
   was saturated; the FIFO adds another 16 commands of overlap. */
/* Packed 80 B slots (was 4 KiB apart to dodge the CPU D-cache's 4 KiB
   aliasing). In the new architecture the producer is the GPU front end
   writing over AXI, not the CPU, so packing is free and lets a whole
   1024-descriptor frame be handed over with a single tail write.
   80 B = 5 x 16 B, so every slot stays 16 B aligned. */
wire [31:0] f_next_addr = f_base + {f_slot,6'b0} + {f_slot,4'b0};  /* slot*80 */
wire [7:0]  f_remain = (f_tail!=f_got) ? (f_tail-f_got) : 8'd0;
wire f_busy = f_state!=F_IDLE || f_tail!=f_got;
wire f_rcv_fire  = f_state==F_RCV && f_rvalid;
wire f_ser_last  = f_state==F_SER && f_ser==2'd2;
wire f_push      = f_ser_last && f_beat==3'd4;
wire [4:0] f_idx_rcv = {f_beat,2'b00};
wire [4:0] f_idx_ser = {f_beat,2'b00} + {2'b0,f_ser} + 5'd1;
wire [4:0] f_idx  = (f_state==F_RCV) ? f_idx_rcv : f_idx_ser;
wire [31:0] f_wdata = (f_state==F_RCV) ? f_rdata[31:0]
                    : (f_ser==2'd0)    ? f_hold[63:32]
                    : (f_ser==2'd1)    ? f_hold[95:64] : f_hold[127:96];
wire f_wr = (f_state==F_RCV && f_rvalid) || f_state==F_SER;
wire f_resp_bad = f_state==F_RCV && f_rvalid && f_rresp!=2'b00;
wire f_last_bad = f_rcv_fire && (f_rlast != (f_beat==3'd4));
wire f_to_bad   = f_to>=F_TIMEOUT;
wire f_fetch_fault = f_resp_bad || f_last_bad || f_to_bad;
wire [31:0] f_fetch_ecode = f_resp_bad ? {16'h0600,f_rresp,8'h00}
                          : f_last_bad ? 32'h06020000 : 32'h06010000;
assign f_arvalid = f_state==F_AR;
assign f_araddr  = {f_next_addr[31:4],4'b0};
assign f_arlen   = 8'd4;     // 5 beats
assign f_arsize  = 3'd4;     // 16 bytes/beat
assign f_rready  = f_state==F_RCV;
wire [31:0] core_data;
wire core_error,core_irq;
wire access=psel && penable && pready;
wire extended=(paddr>=16'h0050&&paddr<16'h0070);
wire active=(state!=Q_IDLE);
assign perf_events[14]=active;
assign perf_events[15]=enabled&&active&&state!=Q_WAIT;
reg  fe_active;
wire submit=access && pwrite && paddr==16'h005c && enabled && count<16 && !packing && !fault && !fe_active && !(fe_vld && fe_sof && fe_rdy);
wire push=submit;
wire pop=enabled && state==Q_IDLE && count>(packing?5'd1:5'd0) && !fault;
reg [15:0] core_addr;
reg [31:0] core_wdata;
reg core_sel,core_enable,core_write;
wire idle_safe=!active && !packing && count==0 && !core_irq_busy;
wire core_irq_busy=core_data[0]; // core address is STATUS while queued and idle
function [15:0] cfg_addr;
 input [4:0] n;
 begin case(n)
  0:cfg_addr=16'h0c; 1:cfg_addr=16'h10; 2:cfg_addr=16'h14;
  3:cfg_addr=16'h18; 4:cfg_addr=16'h1c; 5:cfg_addr=16'h20;
  6:cfg_addr=16'h24; 7:cfg_addr=16'h28; 8:cfg_addr=16'h40;
  9:cfg_addr=16'h44; 10:cfg_addr=16'h48;
  11:cfg_addr=16'h70;12:cfg_addr=16'h74;13:cfg_addr=16'h78;14:cfg_addr=16'h7c;
  15:cfg_addr=16'h80;16:cfg_addr=16'h84;17:cfg_addr=16'h88;18:cfg_addr=16'h8c;default:cfg_addr=16'h90;
 endcase end
endfunction
always @* begin
 core_addr=16'h04; core_wdata=0; core_sel=0; core_enable=0; core_write=0;
 if(!enabled && !extended) begin
  core_addr=paddr; core_wdata=pwdata; core_sel=psel;
  core_enable=penable; core_write=pwrite;
 end else if(enabled) begin
  case(state)
   Q_CONFIG: begin
    core_addr=cfg_addr(index); core_wdata=fifo_read;
    core_sel=1; core_enable=1; core_write=1;
   end
   Q_START: begin core_addr=16'h08; core_wdata=1; core_sel=1; core_enable=1; core_write=1; end
   Q_ERROR: core_addr=16'h34;
   Q_CYCLES: core_addr=16'h2c;
   default: core_addr=16'h04;
  endcase
 end
 if(enabled&&!active&&(paddr==16'h94||paddr==16'h98))core_addr=paddr;
 prdata=core_data;
 if(enabled && !extended) begin
  prdata=0;
  case(paddr)
   16'h00:prdata=32'h424c5431;
   16'h04:prdata={28'b0,ddr_ready,fault,(!active && !packing && count==0),(active || packing || count!=0)};
   16'h0c:prdata=staging[31:0]; 16'h10:prdata=staging[63:32];
   16'h14:prdata=staging[95:64]; 16'h18:prdata=staging[127:96];
   16'h1c:prdata=staging[159:128]; 16'h20:prdata=staging[191:160];
   16'h24:prdata=staging[223:192]; 16'h28:prdata=staging[255:224];
   16'h40:prdata=staging[287:256]; 16'h44:prdata=staging[319:288];
   16'h48:prdata=staging[351:320];
   16'h4c:prdata=32'h41464631;16'h94,16'h98:prdata=core_data;
   16'h70:prdata=staging[383:352];16'h74:prdata=staging[415:384];16'h78:prdata=staging[447:416];
   16'h7c:prdata=staging[479:448];16'h80:prdata=staging[511:480];16'h84:prdata=staging[543:512];
   16'h88:prdata=staging[575:544];16'h8c:prdata=staging[607:576];16'h90:prdata=staging[639:608];
   default:prdata=0;
  endcase
 end
 case(paddr)
  16'h50:prdata=32'h51424c31;
  16'h9c:prdata=32'h50495034;
  16'ha0:prdata=32'h42475031;
  16'ha4:prdata=TILE_BUFFER?32'h54494c31:0;
  16'ha8:prdata=32'h52445032;
  16'hac:prdata=32'h57525032;
  16'hfc:prdata=32'h52524231;
  16'h54:prdata={31'b0,enabled};
  16'h58:prdata={22'b0,fault,(active||packing),3'b0,count};
  16'h60:prdata=total_cycles;
  16'h64:prdata=completed;
  16'h68:prdata=first_error;
 16'hb0:prdata=f_base;
 16'hb4:prdata={23'b0,f_busy,f_remain};
 16'hb8:prdata=f_got;
 16'hbc:prdata=32'h46455431;
  default:begin end
 endcase
end
// Standard APB backpressure holds a second submit until its predecessor has
// finished serializing. Configuration reads/writes can proceed meanwhile.
assign pready=!(psel && pwrite && paddr==16'h005c && enabled && packing);
assign pslverror=access && ((paddr[1:0]!=0) ||
 (!enabled && !extended && core_error) ||
 (pwrite && paddr==16'h54 && (!idle_safe || fault)) ||
 (pwrite && paddr==16'h5c && (!enabled || count==16 || fault)));
assign irq=enabled ? (fault || (completed!=0 && !active && !packing && count==0)) : core_irq;
// Select the address before the one synchronous read port. Separate conditional
// array reads prevent this toolchain from inferring a block RAM output register.
wire fifo_read_enable=pop || (state==Q_CONFIG && index<19);
wire [8:0] fifo_read_address=pop ? {rp,5'd0} : {read_slot,index+5'd1};
// Command store: one write port + one synchronous read port (true simple
// dual-port RAM inference). The APB packer and the DDR fetch never submit at
// once (the ring replaces APB submit; f_can also waits on !packing), so the two
// write sources are muxed onto the single write port outside the array. Keeping
// the read port in its own always block is what lets the tool map this to a
// block RAM instead of replicating the 512x32 array into logic registers.
/* fe 推人口:取指器空闲且队列有余量时,整条描述符 20 字串行写入。
 * 提交(APB)与取指的启动都被 fe 挡住,三源不会同时写 FIFO。 */
/* z-order:元素必须排在 CPU 本帧描述符之后,所以等 ring 全部取完(f_tail==f_got)
 * 才放 fe 字进队列;固件在 kick expand 前会先把 tail 发布出去(见 el_flush)。 */
wire fe_word;
wire fe_end;
/* 只在"开始一条新描述符"时要求 ring 取空(fe_active=0);一旦在流中就不再要求,
 * 否则固件在流中途发布 tail 会让 fe_rdy 掉低 → fe_active 卡住 → 取指器被堵 → 死锁。 */
assign fe_rdy  = enabled && !fault && !packing && (f_state==F_IDLE) && (count < 5'd14)
                 && (fe_active || (f_tail == f_got));
assign fe_word = fe_vld && fe_rdy && (fe_active || fe_sof);
assign fe_end  = fe_word && fe_eof;
reg  [4:0] fe_idx;
always @(posedge clk) begin
 if(reset) begin fe_active<=1'b0; fe_idx<=5'd0; end
 else begin
  if(fe_end) begin fe_active<=1'b0; fe_idx<=5'd0; end
  else if(fe_word) begin fe_active<=1'b1; fe_idx<=fe_idx+5'd1; end
 end
end
wire        fifo_wen;
wire [8:0]  fifo_waddr;
wire [31:0] fifo_wdin;
assign fifo_wen   = packing || fe_word || (f_wr && !packing);
assign fifo_waddr = packing ? {wp,pack_index} : fe_word ? {wp,fe_idx} : {wp,f_idx};
assign fifo_wdin  = packing ? packed_command[31:0] : fe_word ? fe_data : f_wdata;
wire [31:0] fifo_read;
efx_bram_sdp #(.WIDTH(32),.AW(9),.COLW(16)) u_cmd_fifo(
 .clk(clk),.rclk(clk),
 .we(fifo_wen),.we_byte(4'hf),.waddr(fifo_waddr),.wdata(fifo_wdin),
 .re(fifo_read_enable),.raddr(fifo_read_address),.rdata(fifo_read)
);
always @(posedge clk) begin
 if(reset) begin
  enabled<=0; fault<=0; state<=Q_IDLE; wp<=0; rp<=0; index<=0; count<=0;
  staging<=0; staging[351:320]<=32; packed_command<=0;packing<=0;pack_index<=0;read_slot<=0;
  total_cycles<=0; completed<=0; first_error<=0;
  f_base<=0; f_tail<=0;
 end else begin
  if(access && pwrite && !pslverror) begin
   case(paddr)
    16'h0c:staging[31:0]<=pwdata; 16'h10:staging[63:32]<=pwdata;
    16'h14:staging[95:64]<=pwdata; 16'h18:staging[127:96]<=pwdata;
    16'h1c:staging[159:128]<=pwdata; 16'h20:staging[191:160]<=pwdata;
    16'h24:staging[223:192]<=pwdata; 16'h28:staging[255:224]<=pwdata;
    16'h40:staging[287:256]<=pwdata; 16'h44:staging[319:288]<=pwdata;
    16'h48:staging[351:320]<=pwdata;
    16'h70:staging[383:352]<=pwdata;16'h74:staging[415:384]<=pwdata;16'h78:staging[447:416]<=pwdata;
    16'h7c:staging[479:448]<=pwdata;16'h80:staging[511:480]<=pwdata;16'h84:staging[543:512]<=pwdata;
    16'h88:staging[575:544]<=pwdata;16'h8c:staging[607:576]<=pwdata;16'h90:staging[639:608]<=pwdata;
    16'h54:enabled<=pwdata[0];
    16'hb0:f_base<=pwdata;
    16'hb4:begin if(pwdata>f_tail) f_tail<=pwdata; end
    default:begin end
   endcase
  end
  // APB submit and DDR-fetch completion both enqueue one descriptor; pop frees
  // one. push and f_push are mutually exclusive, but either may coincide with pop.
  count<=count + ((push||f_push||fe_end)?5'd1:5'd0) - (pop?5'd1:5'd0);
  if(submit)begin packed_command<=staging;packing<=1;pack_index<=0;end
  else if(packing)begin
   packed_command<=packed_command>>32;
   if(pack_index==19)begin packing<=0;wp<=wp+1'b1;end
   else pack_index<=pack_index+1'b1;
  end
  if(f_push)wp<=wp+1'b1;
  if(fe_end)wp<=wp+1'b1;
  if(f_fetch_fault && !fault)begin fault<=1; first_error<=f_fetch_ecode; end
  if(pop) begin read_slot<=rp; rp<=rp+1'b1; index<=0; state<=Q_CONFIG; end
  case(state)
   Q_CONFIG:begin
    if(index==19) state<=Q_START; else index<=index+1'b1;
   end
   Q_START:state<=Q_WAIT;
   Q_WAIT:if(core_data[1]) begin
    if(core_data[2]) begin fault<=1; state<=Q_ERROR; end
    else state<=Q_CYCLES;
   end
   Q_ERROR:begin first_error<=core_data; state<=Q_CYCLES; end
   Q_CYCLES:begin total_cycles<=total_cycles+core_data; completed<=completed+1'b1; state<=Q_IDLE; end
   default:begin end
  endcase
 end
end
// ---------------------------------------------------------------------------
// Command-fetch sequencer (its f_* registers are driven only here). Software
// programs 0xb0=ring base once and then raises the absolute producer tail at
// 0xb4 (monotonic); there is no per-batch kick. The sequencer fetches on its own
// while f_tail>f_got and the 16-deep FIFO has room, wrapping f_got[3:0] over 16
// sparse slots (4 KiB apart). A descriptor is one 5-beat INCR of 16 B beats
// (80 B = 20 words). Each
// beat is widened into four 32-bit FIFO writes because the command FIFO has a
// single write port shared with the APB packer (rready is low during the 3
// serialize cycles). On the last serialize cycle f_push pulses, f_got advances
// and the main block advances wp/count; the FIFO room gate caps in-flight at 16.
// ---------------------------------------------------------------------------
always @(posedge clk) begin
 if(reset) begin
  f_state<=F_IDLE; f_got<=0;
  f_beat<=0; f_ser<=0; f_hold<=0; f_to<=0;
 end else if(f_fetch_fault) begin
  f_state<=F_IDLE; f_to<=0;   // fault/first_error latched in main block
 end else begin
  case(f_state)
   F_IDLE:begin
    f_to<=0;
    if(f_tail!=f_got && count<16 && !packing && !fault && !fe_active && !(fe_vld && fe_sof && fe_rdy)) f_state<=F_AR;
   end
   F_AR:begin
    if(f_arready)begin f_state<=F_RCV; f_beat<=0; f_to<=0; end
    else f_to<=f_to+1'b1;
   end
   F_RCV:begin
    if(f_rvalid)begin f_hold<=f_rdata; f_state<=F_SER; f_ser<=0; f_to<=0; end
    else f_to<=f_to+1'b1;
   end
   F_SER:begin
    if(f_ser==2'd2)begin
     if(f_beat==3'd4)begin
      f_got<=f_got+1'b1;
      f_state<=F_IDLE;
     end else begin
      f_beat<=f_beat+1'b1;
      f_state<=F_RCV;
     end
    end else f_ser<=f_ser+1'b1;
   end
   default:f_state<=F_IDLE;
  endcase
 end
end
blit_dma #(.FAST_FILL(FAST_FILL),.TILE_BUFFER(TILE_BUFFER)) core(
 .m_fill(m_fill),.m_fill_color(m_fill_color),
 .perf_events(perf_events[13:0]),
 .clk(clk),.reset(reset),.ddr_ready(ddr_ready),
 .paddr(core_addr),.psel(core_sel),.penable(core_enable),.pwrite(core_write),
 .pwdata(core_wdata),.prdata(core_data),.pready(),.pslverror(core_error),.irq(core_irq),
 .m_awaddr(m_awaddr),.m_awlen(m_awlen),.m_awvalid(m_awvalid),.m_awready(m_awready),.m_wdata(m_wdata),.m_wstrb(m_wstrb),.m_wlast(m_wlast),.m_wvalid(m_wvalid),.m_wready(m_wready),.m_bresp(m_bresp),.m_bvalid(m_bvalid),.m_bready(m_bready),.m_araddr(m_araddr),.m_arlen(m_arlen),.m_arvalid(m_arvalid),.m_arready(m_arready),.m_rdata(m_rdata),.m_rresp(m_rresp),.m_rlast(m_rlast),.m_rvalid(m_rvalid),.m_rready(m_rready));
endmodule
