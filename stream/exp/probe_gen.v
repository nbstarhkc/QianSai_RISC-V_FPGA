`timescale 1ns/1ps
// probe_gen — standalone traffic generator for the DDR latency-probe branch.
// Two independent masters:
//   * read side  -> axi_read_mux port a (engine-like: variable-length bursts,
//     address sweeping a fixed window, two traffic modes)
//   * write side -> io_ddrMasters_0 write channel (AXI B-response timing is
//     accumulated here: sum/n/max of AW-accept -> B-accept beats)
// Mode & stats live on APB page 0x01 (0x100 mode, 0x104 read count,
// 0x108 read beats, 0x10c write count, 0x110.. write-lat sum/n/max).
module probe_gen(
 input clk, reset,
 input cal_done,
 // read master (mux port a)
 output reg  [31:0] araddr,
 output reg  [7:0]  arlen,
 output reg  [2:0]  arsize,
 output reg         arvalid,
 input              arready,
 input [127:0]      rdata,
 input [1:0]        rresp,
 input              rlast,
 input              rvalid,
 output reg         rready,
 // write master (io_ddrMasters_0 write channel)
 output reg  [31:0] awaddr,
 output reg  [7:0]  awlen,
 output reg         awvalid,
 input              awready,
 output reg  [127:0] wdata,
 output reg  [15:0] wstrb,
 output         wlast,
 output reg         wvalid,
 input              wready,
 input [1:0]        bresp,
 input              bvalid,
 output reg         bready,
 // APB page 0x01
 input  [7:0]  paddr,
 input         psel, penable, pwrite,
 input  [31:0] pwdata,
 output reg [31:0] prdata,
 output        pready
);
reg [1:0] mode;         // 0 idle, 1 sparse, 2 burst
wire mode_we = psel && penable && pwrite && paddr==8'h00;

integer seed = 32'h5eed_0003;
function integer rnd(input integer m);
 begin
  seed = seed*32'h41c64e6d + 32'h3039;
  rnd = ((seed>>>16) & 32'h7fff) % m;
 end
endfunction

// ---- read master ----
reg [31:0] gap;
reg [2:0]  burst_left;
reg [5:0]  len_sel;
wire r_beat = rvalid && rready;
reg [31:0] r_beats;
reg [31:0] r_issued;
always @(posedge clk) begin
 if(reset) begin
  arvalid<=0; araddr<=32'h0010_0000; arlen<=8'd4; arsize<=3'd4;
  gap<=100; burst_left<=0; len_sel<=0; r_beats<=0; r_issued<=0; rready<=1;
 end else begin
  rready <= 1'b1;
  if(r_beat) r_beats <= r_beats+32'd1;
  if(!arvalid && cal_done) begin
   if(gap==0) begin
    arvalid<=1;
    len_sel <= len_sel+3'd1;
    case(len_sel[1:0])
     2'd0: arlen<=8'd4;
     2'd1: arlen<=8'd8;
     default: arlen<=8'd31;
    endcase
    arsize<=3'd4;
    araddr <= (araddr > 32'h0030_0000) ? 32'h0010_0000 : araddr + ((8'd31-arlen+8'd1)<<4);
   end else gap<=gap-1;
  end else if(arvalid && arready) begin
   arvalid<=0;
   r_issued <= r_issued+32'd1;
   case(mode)
    2'd1: gap <= 30+rnd(40);
    2'd2: begin
     if(burst_left==0) begin burst_left<=3'd7; gap<=300; end
     else begin burst_left<=burst_left-3'd1; gap<=0; end
    end
    default: gap <= 32'h7FFFFFFF;  /* mode 0: fully silent */
   endcase
  end
 end
end

// ---- write master + B latency ----
reg [31:0] w_gap;
reg [7:0]  w_beat;
reg [31:0] w_issued;
reg [27:0] wb_sum_r;
reg [19:0] wb_n_r;
reg [11:0] wb_max_r;
reg        b_pend;
reg [11:0] b_age;
wire aw_acc = awvalid && awready;
wire r_beat_unused = 1'b0;
always @(posedge clk) begin
 if(reset) begin
  awvalid<=0; awaddr<=32'h0050_0000; awlen<=8'd3; wvalid<=0; wdata<=128'h0;
  wstrb<=16'hFFFF; w_beat<=0; w_gap<=500; w_issued<=0;
  wb_sum_r<=0; wb_n_r<=0; wb_max_r<=0; b_pend<=0; b_age<=0;
 end else begin
  bready <= 1'b1;
  // B latency: AW accepted -> B accepted
  if(aw_acc) b_age <= 0;
  else if(b_pend || aw_acc) b_age <= (b_age==12'hFFF) ? b_age : b_age+12'd1;
  if(bvalid && bready) begin
   wb_sum_r <= wb_sum_r + {16'h0, b_age};
   wb_n_r   <= wb_n_r + 20'd1;
   if(b_age > wb_max_r) wb_max_r <= b_age;
   b_pend <= 0;
  end
  if(mode==2'd0) begin
   w_gap <= 500;
  end else if(!awvalid && !wvalid && cal_done) begin
   if(w_gap==0) begin
    awvalid<=1; awlen<=8'd3; awaddr <= (awaddr>32'h0070_0000) ? 32'h0050_0000 : awaddr+64;
   end else w_gap<=w_gap-1;
  end else if(awvalid && awready) begin
   awvalid<=0; wvalid<=1; w_beat<=0;
  end else if(wvalid && wready) begin
   wdata <= wdata+128'd1;
   if(w_beat==3) begin
    wvalid<=0; w_issued<=w_issued+32'd1; w_gap<=200;
   end else w_beat<=w_beat+8'd1;
  end
 end
end
// wlast is combinational: asserted on the final W beat
assign wlast = wvalid && (w_beat==3'd3);

// ---- APB page 0x01 ----
always @* begin
 case(paddr[7:0])
  8'h00: prdata = {30'b0, mode};
  8'h04: prdata = r_issued;
  8'h08: prdata = r_beats;
  8'h0c: prdata = w_issued;
  8'h10: prdata = {4'b0, wb_sum_r};
  8'h14: prdata = {12'b0, wb_n_r};
  8'h18: prdata = {20'b0, wb_max_r};
  default: prdata = 32'h0;
 endcase
end
assign pready = 1'b1;
always @(posedge clk) begin
 if(reset) mode<=2'd0;
 else if(mode_we) mode<=pwdata[1:0];
end
assign wlast = wvalid && (w_beat==3'd3);
endmodule
