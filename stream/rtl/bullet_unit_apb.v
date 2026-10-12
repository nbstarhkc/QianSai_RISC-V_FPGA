// bullet_unit_apb.v — 完整 APB：spawn 写口 + tick + 状态
// 0x00 ID 'BU32' | 0x04 {done, busy, n_live} | 0x08 ctrl {tick, ack}
// 0x0c hit | 0x10 oob | 0x14 slow | 0x18 out_x | 0x1c out_y
// 0x20 inv | 0x24 lives
// 0x30 slot | 0x34 x | 0x38 y | 0x3c vx | 0x40 vy | 0x44 d|spd | 0x48 xRev
// 0x4c rank_q | 0x50 kind | 0x54 commit {kill}
`timescale 1ns/1ps
module bullet_unit_apb #(
  parameter N = 32,
  parameter AW = 5
)(
  input  wire clk, reset,
  input  wire [7:0] paddr,
  input  wire psel, penable, pwrite,
  input  wire [31:0] pwdata,
  output reg  [31:0] prdata,
  output wire pready, pslverr
);
  wire bu_busy, bu_irq, bu_ov;
  wire [AW-1:0] bu_oslot;
  wire signed [31:0] bu_ox, bu_oy, bu_sinv, bu_slives;
  wire [15:0] bu_nlive, bu_nhit, bu_noob, bu_nslow;

  reg tick_r, ack_r, w_en_r, w_kill_r;
  reg [AW-1:0] w_slot_r;
  reg signed [31:0] w_x, w_y, w_vx, w_vy, w_xrev, w_rankq;
  reg [15:0] w_d, w_spd;
  reg [7:0] w_kind;
  reg done_sticky;

  bullet_unit #(.N(N),.AW(AW)) u_bu(
    .clk(clk), .reset(reset), .tick(tick_r),
    .w_en(w_en_r), .w_slot(w_slot_r), .w_kill(w_kill_r),
    .w_x(w_x), .w_y(w_y), .w_vx(w_vx), .w_vy(w_vy),
    .w_d(w_d), .w_spd(w_spd), .w_xRev(w_xrev), .w_rank_q(w_rankq), .w_kind(w_kind),
    .ship_x(32'sd0), .ship_y(32'sd100000), .ship_inv_clr(ack_r),
    .ship_inv(bu_sinv), .ship_lives(bu_slives),
    .step_busy(bu_busy), .done_irq(bu_irq),
    .out_slot(bu_oslot), .out_x(bu_ox), .out_y(bu_oy), .out_valid(bu_ov),
    .n_live(bu_nlive), .n_hit(bu_nhit), .n_oob(bu_noob), .n_slow(bu_nslow)
  );

  wire access = psel && penable;
  assign pready = 1'b1;
  assign pslverr = access && (paddr[1:0] != 0);

  always @(posedge clk) begin
    if (reset) begin
      tick_r <= 0; ack_r <= 0; w_en_r <= 0; w_kill_r <= 0; done_sticky <= 0;
      w_slot_r <= 0; w_x <= 0; w_y <= 0; w_vx <= 0; w_vy <= 0;
      w_xrev <= 1; w_rankq <= 256; w_d <= 0; w_spd <= 0; w_kind <= 2;
    end else begin
      tick_r <= 0; ack_r <= 0; w_en_r <= 0; w_kill_r <= 0;
      if (bu_irq) done_sticky <= 1;
      if (access && pwrite) begin
        case (paddr)
          8'h08: begin
            tick_r <= pwdata[0];
            if (pwdata[1]) begin done_sticky <= 0; ack_r <= 1; end
          end
          8'h30: w_slot_r <= pwdata[AW-1:0];
          8'h34: w_x <= pwdata;
          8'h38: w_y <= pwdata;
          8'h3c: w_vx <= pwdata;
          8'h40: w_vy <= pwdata;
          8'h44: begin w_d <= pwdata[15:0]; w_spd <= pwdata[31:16]; end
          8'h48: w_xrev <= pwdata;
          8'h4c: w_rankq <= pwdata;
          8'h50: w_kind <= pwdata[7:0];
          8'h54: begin
            w_en_r <= 1'b1;
            w_kill_r <= pwdata[0];
          end
          default: ;
        endcase
      end
    end
  end

  always @* begin
    case (paddr)
      8'h00: prdata = 32'h42553332;
      8'h04: prdata = {done_sticky, bu_busy, 14'b0, bu_nlive};
      8'h0c: prdata = {16'b0, bu_nhit};
      8'h10: prdata = {16'b0, bu_noob};
      8'h14: prdata = {16'b0, bu_nslow};
      8'h18: prdata = bu_ox;
      8'h1c: prdata = bu_oy;
      8'h20: prdata = bu_sinv;
      8'h24: prdata = bu_slives;
      8'h28: prdata = {27'b0, bu_oslot};
      default: prdata = 0;
    endcase
  end
endmodule
