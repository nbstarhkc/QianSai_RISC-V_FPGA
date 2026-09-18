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
 output wire pslverror
);
reg enabled;
reg [31:0] elapsed;
reg [7:0]  pre [0:31];        // low byte per counter: parallel, exact
reg [23:0] chi [0:31];        // high bits: sampled memory
reg [31:0] pend;              // carry pending, one bit per counter
reg [4:0] scan,svc;
reg [23:0] chi_q;
reg [4:0]  rd_idx;
reg [31:0] rd_q;
reg [7:0] rd_low;
reg rd_carry;
localparam CLEAR=0,IDLE=1,CARRY=2,RADDR=3,RDATA=4,READY=5;
reg [2:0] state;

wire control=psel&&penable&&pwrite&&paddr==8'h04;
wire is_cnt=psel&&paddr>=8'h10&&paddr<8'h90;
assign pslverror=psel&&penable&&(paddr[1:0]!=0||(pwrite&&paddr!=8'h04));
// A counter read needs three cycles (address, sample, data); the control and
// identity registers stay combinational, so PREADY stretches only those.
assign pready=(!is_cnt)||pwrite||state==READY;
wire reading=state==RADDR||state==RDATA||state==READY;
wire [4:0] mem_addr=state==CARRY?svc:reading?rd_idx:scan;
wire [23:0] rd_high=chi_q+rd_carry;

always @* begin
 if(paddr==0)prdata=32'h50455231; // PER1
 else if(paddr==4)prdata={31'b0,enabled};
 else if(paddr==8)prdata=elapsed;
 else if(paddr==12)prdata=32'h26091801;
 else if(paddr>=8'h10&&paddr<8'h90)prdata=rd_q;
 else prdata=0;
end

// Dedicated read port: sample the addressed high half every cycle. A read and a
// write in one block made the inferrer demand RE to gate WE; split ports are the
// shape it accepts for a simple dual-port memory.
always @(posedge clk)chi_q<=chi[mem_addr];
// Clear sequentially, preserving block-RAM inference. Counting can start
// immediately: clearing 32 words finishes before a low byte can overflow.
always @(posedge clk)begin
 if(state==CLEAR||state==CARRY)
  chi[mem_addr]<=state==CLEAR?24'b0:chi_q+1'b1;
end

integer i;
always @(posedge clk)begin
 if(reset||(control&&pwdata[0]))begin
  enabled<=!reset;elapsed<=0;
  for(i=0;i<32;i=i+1)pre[i]<=0;
  pend<=0;scan<=0;svc<=0;state<=CLEAR;
  rd_idx<=0;rd_q<=0;rd_low<=0;rd_carry<=0;
 end else begin
  if(control)enabled<=0;
  if(enabled)begin
   elapsed<=elapsed+1'b1;
   for(i=0;i<32;i=i+1)if(events[i])begin
    pre[i]<=pre[i]+1'b1;
   end
  end
  for(i=0;i<32;i=i+1)
   pend[i]<=(pend[i]&&!(state==CARRY&&svc==i))||
            (enabled&&events[i]&&pre[i]==8'hff);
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
   RADDR:begin rd_low<=pre[rd_idx];rd_carry<=pend[rd_idx];state<=RDATA;end
   RDATA:begin rd_q<={rd_high,rd_low};state<=READY;end
   READY:if(!psel||penable)state<=IDLE;
   default:state<=CLEAR;
  endcase
 end
end
endmodule
`endif
