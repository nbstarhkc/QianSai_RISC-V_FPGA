// bullet_unit.v — 多拍 FSM 步进（收时序）：乘积寄存器化，缩短组合锥
// 相位：0 锁字段/查表 → 1 积分 → 2 慢速/出界 → 3 碰撞（分拍乘）→ 4 写回
`timescale 1ns/1ps
`include "sctbl_rom.v"
module bullet_unit #(
  parameter N = 32,
  parameter AW = 5
)(
  input  wire              clk,
  input  wire              reset,
  input  wire              tick,
  input  wire              w_en,
  input  wire [AW-1:0]     w_slot,
  input  wire              w_kill,
  input  wire signed [31:0] w_x, w_y, w_vx, w_vy,
  input  wire [15:0]       w_d, w_spd,
  input  wire signed [31:0] w_xRev,
  input  wire signed [31:0] w_rank_q,
  input  wire [7:0]        w_kind,
  input  wire signed [31:0] ship_x, ship_y,
  input  wire              ship_inv_clr,
  output reg  signed [31:0] ship_inv,
  output reg  signed [31:0] ship_lives,
  output reg               step_busy,
  output reg               done_irq,
  output reg  [AW-1:0]     out_slot,
  output reg  signed [31:0] out_x, out_y,
  output reg               out_valid,
  output reg  [15:0]       n_live,
  output reg  [15:0]       n_hit, n_oob, n_slow
);
  reg signed [31:0] bx [0:N-1];
  reg signed [31:0] by [0:N-1];
  reg signed [31:0] bpx[0:N-1];
  reg signed [31:0] bpy[0:N-1];
  reg signed [31:0] bmx[0:N-1];
  reg signed [31:0] bmy[0:N-1];
  reg signed [31:0] bvx[0:N-1];
  reg signed [31:0] bvy[0:N-1];
  reg signed [31:0] bxr[0:N-1];
  reg signed [31:0] brank[0:N-1];
  reg [15:0] bd [0:N-1];
  reg [15:0] bsp[0:N-1];
  reg [7:0]  bkind[0:N-1];
  reg        blive[0:N-1];
  reg [15:0] bslow[0:N-1];
  reg [AW-1:0] live_idx [0:N-1];

  reg [3:0] phase;
  reg [AW:0] step_i;
  reg [AW-1:0] cur_slot;   // 锁存，避免 kill 改 live_idx 时 slot 跟着变
  wire [AW-1:0] slot = cur_slot;
  wire has = step_i < {1'b0, n_live};

  wire signed [15:0] sc0, sc256;
  wire [10:0] d_idx = bd[cur_slot][10:0];
  sctbl_rom u_sc0(.idx(d_idx + 11'd512), .q(sc0));
  sctbl_rom u_sc1(.idx(d_idx + 11'd768), .q(sc256));

  // 流水寄存器
  reg signed [31:0] x, y, px, py, mx, my, kind_r;
  reg signed [31:0] mx0, my0;
  reg signed [31:0] bmxs, bmys, sxs, sys;
  reg signed [63:0] length, projection, dist2, lhs, rhs;
  reg hit_now, oob_now, slow_die;

  integer ri, k, nn, matched;

  always @(posedge clk) begin
    if (reset) begin
      step_busy <= 0; done_irq <= 0; out_valid <= 0;
      step_i <= 0; phase <= 0;
      n_live = 0; n_hit = 0; n_oob = 0; n_slow = 0;
      ship_inv = 32'sh3fffffff; ship_lives = 32'sd9;
      hit_now = 0; oob_now = 0; slow_die = 0;
      for (ri = 0; ri < N; ri = ri + 1) blive[ri] = 0;
    end else begin
      done_irq <= 0;
      out_valid <= 0;
      if (ship_inv_clr) ship_inv = 0;

      if (w_en) begin
        if (w_kill) begin
          if (blive[w_slot]) begin
            blive[w_slot] = 0;
            nn = n_live;
            matched = 0;
            for (k = 0; k < N; k = k + 1)
              if (!matched && k < nn && live_idx[k] == w_slot) begin
                live_idx[k] = live_idx[nn-1];
                n_live = n_live - 16'd1;
                matched = 1;
              end
          end
        end else if (!blive[w_slot] && n_live < N) begin
          bx[w_slot] = w_x; by[w_slot] = w_y;
          bpx[w_slot] = w_x; bpy[w_slot] = w_y;
          bmx[w_slot] = 0; bmy[w_slot] = 0;
          bvx[w_slot] = w_vx; bvy[w_slot] = w_vy;
          bd[w_slot] = w_d; bsp[w_slot] = w_spd;
          bxr[w_slot] = (w_xRev == 0) ? 32'sd1 : w_xRev;
          brank[w_slot] = (w_rank_q == 0) ? 32'sd256 : w_rank_q;
          bkind[w_slot] = w_kind;
          bslow[w_slot] = 0;
          blive[w_slot] = 1;
          live_idx[n_live] = w_slot;
          n_live = n_live + 16'd1;
        end
      end

      if (tick && !step_busy) begin
        step_busy <= 1;
        step_i <= 0;
        phase <= 0;
      end else if (step_busy) begin
        case (phase)
        3'd0: begin
          if (!has) begin
            step_busy <= 0;
            done_irq <= 1;
          end else if (blive[live_idx[step_i[AW-1:0]]]) begin
            cur_slot = live_idx[step_i[AW-1:0]];
            hit_now = 0; oob_now = 0; slow_die = 0;
            phase <= 3'd1;
          end else begin
            step_i <= step_i + 1'b1;
          end
        end
        3'd1: begin
          x = bx[cur_slot]; y = by[cur_slot];
          px = x; py = y;
          kind_r = {24'b0, bkind[cur_slot]};
          mx0 = (sc0 * $signed({16'b0, bsp[cur_slot]})) >>> 8;
          my0 = -((sc256 * $signed({16'b0, bsp[cur_slot]})) >>> 8);
          phase <= 3'd2;
        end
        3'd2: begin
          begin : integ
            reg signed [31:0] vx, vy, xr, rank, mxi, myi;
            reg signed [63:0] mxq, myq;
            vx = bvx[cur_slot]; vy = bvy[cur_slot]; xr = bxr[cur_slot]; rank = brank[cur_slot];
            if (rank == 32'sd256) begin mxi = mx0 + vx; myi = my0 + vy; end
            else if (rank == 0) begin mxi = 0; myi = 0; end
            else begin
              mxq = (mx0 + vx) * rank;
              myq = (my0 + vy) * rank;
              mxi = mxq >>> 8;
              myi = myq >>> 8;
            end
            mx = mxi * xr; my = myi;
            x = x + mx; y = y + my;
          end
          phase <= 3'd3;
        end
        3'd3: begin
          slow_die = 0;
          if (kind_r != 0) begin
            if (((mx < 0 ? -mx : mx) + (my < 0 ? -my : my)) < 32'sd64) begin
              if (bslow[cur_slot] >= 16'd60) slow_die = 1;
              else bslow[cur_slot] = bslow[cur_slot] + 16'd1;
            end else bslow[cur_slot] = 0;
          end
          oob_now = (px < -32'sd40960 || px >= 32'sd40960 ||
                     py < -32'sd61440 || py >= 32'sd61440);
          bmxs = (x - px) >>> 2; bmys = (y - py) >>> 2;
          sxs = (ship_x - px) >>> 2; sys = (ship_y - py) >>> 2;
          phase <= 3'd4;
        end
        3'd4: begin
          length = bmxs * bmxs + bmys * bmys;
          phase <= 3'd5;
        end
        3'd5: begin
          projection = bmxs * sxs + bmys * sys;
          phase <= 3'd6;
        end
        3'd6: begin
          dist2 = sxs * sxs + sys * sys;
          phase <= 4'd7;
        end
        4'd7: begin
          hit_now = 0;
          lhs = dist2 * length;
          phase <= 4'd8;
        end
        4'd8: begin
          rhs = (64'sd90000 * length) + projection * projection;
          phase <= 4'd9;
        end
        4'd9: begin
          if (kind_r != 0 &&
              (x - ship_x <= 32'sd8000) && (ship_x - x <= 32'sd8000) &&
              (y - ship_y <= 32'sd8000) && (ship_y - y <= 32'sd8000)) begin
            if (projection >= length) begin
              if ((sxs-bmxs)*(sxs-bmxs)+(sys-bmys)*(sys-bmys) < 64'sd90000) hit_now = 1;
            end else if (projection > 0 && length != 0) begin
              if (lhs < rhs) hit_now = 1;
            end else if (dist2 < 64'sd90000) hit_now = 1;
          end
          phase <= 4'd10;
        end
        3'd7: begin
          rhs = (64'sd90000 * length) + projection * projection;
          if (kind_r != 0 &&
              (x - ship_x <= 32'sd8000) && (ship_x - x <= 32'sd8000) &&
              (y - ship_y <= 32'sd8000) && (ship_y - y <= 32'sd8000)) begin
            if (projection >= length) begin
              if ((sxs-bmxs)*(sxs-bmxs)+(sys-bmys)*(sys-bmys) < 64'sd90000) hit_now = 1;
            end else if (projection > 0 && length != 0) begin
              if (lhs < rhs) hit_now = 1;
            end else if (dist2 < 64'sd90000) hit_now = 1;
          end
          phase <= 4'd8;
        end
        default: begin
          if (slow_die && kind_r != 0) begin
            n_slow = n_slow + 16'd1;
            blive[slot] = 0;
            nn = n_live;
            for (k = 0; k < N; k = k + 1)
              if (k < nn && live_idx[k] == slot) begin
                live_idx[k] = live_idx[nn-1];
                n_live = n_live - 16'd1;
              end
          end else if (hit_now) begin
            n_hit = n_hit + 16'd1;
            blive[slot] = 0;
            nn = n_live;
            for (k = 0; k < N; k = k + 1)
              if (k < nn && live_idx[k] == slot) begin
                live_idx[k] = live_idx[nn-1];
                n_live = n_live - 16'd1;
              end
            if (ship_inv <= 0) begin
              ship_lives = ship_lives - 1;
              ship_inv = 240;
            end
          end else if (oob_now && kind_r != 0) begin
            n_oob = n_oob + 16'd1;
            blive[slot] = 0;
            nn = n_live;
            for (k = 0; k < N; k = k + 1)
              if (k < nn && live_idx[k] == slot) begin
                live_idx[k] = live_idx[nn-1];
                n_live = n_live - 16'd1;
              end
          end else begin
            bx[slot] = x; by[slot] = y; bpx[slot] = px; bpy[slot] = py;
            bmx[slot] = mx; bmy[slot] = my;
          end
          out_slot <= slot;
          out_x <= x; out_y <= y;
          out_valid <= 1;
          phase <= 4'd0;
          step_i <= step_i + 1'b1;
        end
        endcase
      end
    end
  end
endmodule
