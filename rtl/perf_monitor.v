`ifndef PERF_MONITOR_V
`define PERF_MONITOR_V
`timescale 1ns/1ps
// Passive event counters. Start clears all counts; stop freezes a coherent
// snapshot. No monitor signal participates in an AXI handshake.
//
// Storage is split so that 32 x 32 bits do not cost 1024 FFs in a device that
// is at 100 % logic utilisation:
//   * the low byte of every counter is a register, incremented in parallel
//     every cycle -- events really do fire concurrently (the phase report warns
//     their duties must not be summed), so this half stays parallel and exact;
//   * the high 24 bits live in a small memory. A register byte can carry at
//     most once per 256 events and the measured event duty is ~3 per cycle,
//     i.e. ~3 carries per 256 cycles, so one round-robin read-modify-write
//     serviced every two cycles has a large margin.
// A counter read therefore spans one memory latency, and the access is
// stretched with PREADY -- the SoC APB port already supports wait states.
module perf_monitor(
 input wire clk,reset,
 input wire [31:0] events,
 input wire [7:0] paddr,
 input wire psel,penable,pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pready,
 output wire pslverror,
 // Depth probe: 0xF0 is a plain RW slot (outstanding-read pool cap for
 // axi_read_mux). Reset value 0 = legacy default, so existing firmware keeps
 // the old behaviour until something writes the register.
 output wire [3:0] depth_cfg_o,
 // Latency probe readback (pure round-trip beats of the empty-pool AR,
 // computed inside axi_read_mux): 0x94 sum, 0x98 samples, 0x9C max.
 // Latched accumulators; software diffs consecutive reads.
 input wire [27:0] lat_sum_i,
 input wire [19:0] lat_n_i,
 input wire [11:0] lat_max_i
);
reg enabled;
reg [31:0] elapsed;
reg [3:0] depth_cfg;
// Flat register files: 32x8 + 32x24 bits. The old efx_bram chi ate 3 M9K for
// 352 bytes -- pure waste on a device with 14 free blocks.
reg [255:0] pre_flat;          // 32 x 8
reg [767:0] chi_flat;          // 32 x 24
reg [31:0] pend;
reg [4:0] scan,svc;
reg [4:0]  rd_idx;
reg [31:0] rd_q;
reg [7:0] rd_low;
reg rd_carry;
localparam CLEAR=0,IDLE=1,CARRY=2,RADDR=3,READY=4;
reg [2:0] state;

wire control=psel&&penable&&pwrite&&paddr==8'h04;
wire depth_we=psel&&penable&&pwrite&&paddr==8'hF0;
wire is_cnt=psel&&paddr>=8'h10&&paddr<8'h90;
assign pslverror=psel&&penable&&(paddr[1:0]!=0||(pwrite&&paddr!=8'h04&&paddr!=8'hF0));
assign pready=(!is_cnt)||pwrite||state==READY;
wire reading=state==RADDR||state==READY;
wire [4:0] mem_addr=state==CARRY?svc:reading?rd_idx:scan;
wire [23:0] chi_q = chi_flat[mem_addr*24 +: 24];
wire [23:0] rd_high=chi_q+rd_carry; // unused after FSM shrink

always @* begin
 if(paddr==0)prdata=32'h50455231;
 else if(paddr==4)prdata={31'b0,enabled};
 else if(paddr==8)prdata=elapsed;
 else if(paddr==12)prdata=32'h26091801;
 else if(paddr==8'hF0)prdata={28'b0,depth_cfg};
 else if(paddr==8'h94)prdata={4'b0,lat_sum_i};
 else if(paddr==8'h98)prdata={12'b0,lat_n_i};
 else if(paddr==8'h9C)prdata={20'b0,lat_max_i};
 else if(paddr>=8'h10&&paddr<8'h90)prdata=rd_q;
 else prdata=0;
end

wire chi_we = (state==CLEAR) || (state==CARRY);
wire [23:0] chi_wdata = (state==CLEAR) ? 24'b0 : (chi_q + 24'd1);
wire [7:0] pre_byte = pre_flat[mem_addr*8 +: 8];
always @(posedge clk) if(chi_we) chi_flat[mem_addr*24 +: 24] <= chi_wdata;

integer i;
always @(posedge clk)begin
 if(reset||(control&&pwdata[0]))begin
  enabled<=!reset;elapsed<=0;
  depth_cfg<=0;
  pre_flat<=0;
  pend<=0;scan<=0;svc<=0;state<=CLEAR;
  rd_idx<=0;rd_q<=0;rd_low<=0;rd_carry<=0;
 end else begin
  if(control)enabled<=0;
  if(depth_we)depth_cfg<=pwdata[3:0];
  if(enabled)begin
   elapsed<=elapsed+1'b1;
   for(i=0;i<32;i=i+1)if(events[i])begin
    pre_flat[i*8 +: 8]<=pre_flat[i*8 +: 8]+8'd1;
   end
  end
  for(i=0;i<32;i=i+1)
   pend[i]<=(pend[i]&&!(state==CARRY&&svc==i))||
            (enabled&&events[i]&&pre_flat[i*8 +: 8]==8'hff);
  // A full round takes at most 192 clocks, below the 256-clock carry period.
  // Reads snapshot low/pending on the same edge as the addressed RAM word.
  // Adding an unserviced carry makes an immediate stop/read exact.
  case(state)
   CLEAR:begin scan<=scan+1'b1;if(scan==31)state<=IDLE;end
   IDLE:begin
    scan<=scan+1'b1;
    if(pend[scan])begin svc<=scan;state<=CARRY;end
    else if(is_cnt&&!pwrite)begin rd_idx<=(paddr-8'h10)>>2;state<=RADDR;end
   end
   CARRY:state<=IDLE;
   RADDR:begin rd_q<={chi_q+pend[rd_idx],pre_byte};state<=READY;end
   READY:if(!psel||penable)state<=IDLE;
   default:state<=CLEAR;
  endcase
 end
end
assign depth_cfg_o=depth_cfg;
endmodule
`endif
