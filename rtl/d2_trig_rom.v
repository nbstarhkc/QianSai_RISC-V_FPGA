// Quarter-wave sine/cosine synchronous ROM.
`timescale 1ns/1ps
module d2_trig_rom(
  input  wire clk,
  input  wire [9:0] idx,
  output wire signed [31:0] cs,
  output wire signed [31:0] sn
);
  /* 表宽 18 位足够：16.16 定点里 |cos|/|sin| <= 65536（2^16），17 位幅值 + 1 位符号。
     hex 文件仍是 32 位补码，$readmemh 装进 18 位寄存器即取低 18 位 —— 与本值域的
     18 位补码逐位相同（|v|<=2^16 时截断保号），读出来再符号扩展到 32 位给乘法器。
     这样象限选择/取反/输出寄存器都从 32 位降到 18 位（省 ~90 XLR，板上 XLR 是顶着容量的）。*/
  (* rom_style = "block" *) reg signed [17:0] cos_t [0:255];
  (* rom_style = "block" *) reg signed [17:0] sin_t [0:255];
  initial begin
    $readmemh("rtl/d2_cos.hex", cos_t);
    $readmemh("rtl/d2_sin.hex", sin_t);
  end
  wire [1:0] q = idx[9:8];
  wire [7:0] o = idx[7:0];
  reg signed [17:0] c0, s0, cs_s, sn_s;
  reg [1:0] q_r;
  always @(posedge clk) begin
    c0 <= cos_t[o];
    s0 <= sin_t[o];
    q_r <= q;
  end
  always @(posedge clk) begin
    case (q_r)
      2'd0: begin cs_s <=  c0; sn_s <=  s0; end
      2'd1: begin cs_s <= -s0; sn_s <=  c0; end
      2'd2: begin cs_s <= -c0; sn_s <= -s0; end
      2'd3: begin cs_s <=  s0; sn_s <= -c0; end
    endcase
  end
  assign cs = {{14{cs_s[17]}}, cs_s};
  assign sn = {{14{sn_s[17]}}, sn_s};
endmodule
