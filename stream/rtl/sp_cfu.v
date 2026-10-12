// sp_cfu.v — CPU 自定义指令 → sprite_batch 紧凑 sprite
// 2 条 CUSTOM0 R 型指令推一颗弹（function_id = {func7,func3}）：
//   fn=0: rs1={sy[15:0],sx[15:0]}  rs2=sc_fix     → 暂存
//   fn=1: rs1={alpha,cell,ang}     rs2=inv_fix    → commit
// 同拍应答（组合 rsp），避免 CfuPlugin 握手死锁。
`timescale 1ns/1ps
module sp_cfu (
  input  wire        clk,
  input  wire        reset,
  input  wire        cmd_valid,
  output wire        cmd_ready,
  input  wire [9:0]  cmd_function_id,
  input  wire [31:0] cmd_inputs_0,
  input  wire [31:0] cmd_inputs_1,
  output wire        rsp_valid,
  input  wire        rsp_ready,
  output wire [31:0] rsp_outputs_0,
  // → sprite_batch 宽推入口
  output reg         sp_push,
  output reg signed [31:0] sp_sx, sp_sy, sp_sc, sp_inv,
  output reg [9:0]   sp_ang,
  output reg [5:0]   sp_cell,
  output reg [7:0]   sp_alpha,
  input  wire        sp_ready
);
  // 标准 CFU 握手：收一条、回一条、再收下一条（与 TEA 例程同式）
  reg rsp_v;
  assign cmd_ready = !rsp_v;
  assign rsp_valid = rsp_v;
  assign rsp_outputs_0 = 32'd0;

  always @(posedge clk) begin
    if (reset) rsp_v <= 1'b0;
    else if (cmd_valid && cmd_ready) rsp_v <= 1'b1;
    else if (rsp_valid && rsp_ready) rsp_v <= 1'b0;
  end

  reg signed [31:0] t_sx, t_sy, t_sc;
  wire [2:0] fn = cmd_function_id[2:0];
  wire fire = cmd_valid && cmd_ready;

  always @(posedge clk) begin
    if (reset) begin
      sp_push <= 0;
    end else begin
      sp_push <= 0;
      if (fire) begin
        case (fn)
        3'd0: begin
          t_sx <= {{16{cmd_inputs_0[15]}}, cmd_inputs_0[15:0]};
          t_sy <= {{16{cmd_inputs_0[31]}}, cmd_inputs_0[31:16]};
          t_sc <= cmd_inputs_1;
        end
        3'd1: begin
          sp_sx <= t_sx;
          sp_sy <= t_sy;
          sp_sc <= t_sc;
          sp_inv <= cmd_inputs_1;
          sp_ang <= cmd_inputs_0[9:0];
          sp_cell <= {cmd_inputs_0[23], cmd_inputs_0[14:10]};
          sp_alpha <= cmd_inputs_0[22:15];
          sp_push <= 1;
        end
        default: ;
        endcase
      end
    end
  end
endmodule
