`timescale 1ns/1ps
/* QMTH — Q16.48 fix_mul / fix_div leaf (BulletML formula ALU).
 *
 * Bit-exact vs rr_fix_mul / rr_fix_div (round-half-away-from-zero).
 * Signed int64 in/out; abs+sign done here.
 *
 * MUL 两拍（2026-09-29）：原单拍 MUL（abs -> DSP 级联 -> 舍入加法链 -> r_s）
 * 是 80 级组合路径，P&R 在 10ns 边缘反复抽签（三个 seed -0.06/-0.41/-0.12ns）。
 * 改成与 qmath_cf.v 同形的 S1（部分积寄存）/ S2（折叠+舍入+符号）两拍；
 * 算术与顺序不变 -> 逐位等价；APB 驱动 rr_qmth_op 本就轮询 busy（0x18），
 * 多一拍无协议影响。游戏热路径走 CFU（qmath_cf，本来就是两拍），本叶子
 * 只服务三方自检与 'l' 键诊断。
 *
 * APB page 0x05:
 *   0x00 "QMT1"   0x04 op (1=mul,2=div, write starts)
 *   0x08 a_lo     0x0c a_hi
 *   0x10 b_lo     0x14 b_hi
 *   0x18 status[0]=busy
 *   0x1c r_lo     0x20 r_hi
 */
module qmath (
    input  wire        clk,
    input  wire        reset,
    input  wire [7:0]  paddr,
    input  wire        psel,
    input  wire        penable,
    input  wire        pwrite,
    input  wire [31:0] pwdata,
    output reg  [31:0] prdata,
    output reg         pready,
    output reg         pslverr
);
    localparam [31:0] SIGNATURE = 32'h31544D51;
    localparam [1:0] OP_MUL = 2'd1, OP_DIV = 2'd2;

    wire wr = psel && penable && pwrite;

    reg [63:0] a_s, b_s;
    reg [1:0]  op;
    reg        busy;
    reg [63:0] r_s;

    wire [63:0] a_abs = a_s[63] ? (~a_s + 64'd1) : a_s;
    wire [63:0] b_abs = b_s[63] ? (~b_s + 64'd1) : b_s;
    wire        r_neg = a_s[63] ^ b_s[63];
    wire [63:0] r_wrap = (~r_s + 64'd1);

    /* ---- 64x64 -> 128 unsigned, +2^47, >>48（S1 寄存部分积，S2 折叠） ---- */
    wire [31:0] a0 = a_abs[31:0], a1 = a_abs[63:32];
    wire [31:0] b0 = b_abs[31:0], b1 = b_abs[63:32];
    reg  [63:0] p00, p01, p10, p11;
    reg         mul_s1;
    wire [63:0] mid  = (p00 >> 32) + (p01 & 64'hffffffff) + (p10 & 64'hffffffff);
    wire [63:0] prod_lo = {mid[31:0], p00[31:0]};
    wire [63:0] prod_hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    wire [64:0] lo_r = {1'b0, prod_lo} + 65'h0000_8000_0000_0000;
    wire [63:0] hi_r = prod_hi + {63'b0, lo_r[64]};
    wire [63:0] mul_q = {hi_r[47:0], lo_r[63:48]};

    /* ---- n = |a|<<48 + |b|/2 ; 128-step restoring, return q.lo ---- */
    wire [127:0] n_full = ({{64{1'b0}}, a_abs} << 48) + {{64{1'b0}}, (b_abs >> 1)};

    reg  [127:0] drem;
    reg  [63:0]  dql, dqh;
    reg  [7:0]   dstep;

    wire         dbit  = n_full[8'd127 - dstep];
    wire [127:0] dnext = {drem[126:0], dbit};
    wire         dtake = (dnext >= {64'b0, b_abs});
    wire [127:0] dval  = dtake ? (dnext - {64'b0, b_abs}) : dnext;

    always @(posedge clk) begin
        if (reset) begin
            a_s <= 0; b_s <= 0; op <= 0; busy <= 0; r_s <= 0;
            p00 <= 0; p01 <= 0; p10 <= 0; p11 <= 0; mul_s1 <= 0;
            drem <= 0; dql <= 0; dqh <= 0; dstep <= 0;
            pready <= 1; pslverr <= 0;
        end else begin
            pready <= 1'b1;
            pslverr <= 1'b0;

            if (wr) begin
                case (paddr)
                    8'h08: a_s[31:0]  <= pwdata;
                    8'h0c: a_s[63:32] <= pwdata;
                    8'h10: b_s[31:0]  <= pwdata;
                    8'h14: b_s[63:32] <= pwdata;
                    8'h04: if (!busy && (pwdata[1:0] == OP_MUL || pwdata[1:0] == OP_DIV)) begin
                        op    <= pwdata[1:0];
                        dstep <= 8'd0;
                        drem  <= 128'b0;
                        dql   <= 64'b0;
                        dqh   <= 64'b0;
                        if (pwdata[1:0] == OP_MUL) begin
                            /* S1：部分积进寄存器；S2 下一拍折叠舍入后落 r_s */
                            p00 <= a0 * b0;
                            p01 <= a0 * b1;
                            p10 <= a1 * b0;
                            p11 <= a1 * b1;
                            mul_s1 <= 1'b1;
                            busy   <= 1'b1;
                        end else if (b_abs == 0) begin
                            r_s  <= 64'b0;
                            busy <= 1'b0;
                        end else begin
                            busy <= 1'b1;
                        end
                    end
                    default: ;
                endcase
            end else if (mul_s1) begin
                /* S2：折叠+舍入+符号（对已寄存的部分积组合） */
                r_s    <= r_neg ? (~mul_q + 64'd1) : mul_q;
                mul_s1 <= 1'b0;
                busy   <= 1'b0;
            end else if (busy && op == OP_DIV) begin
                if (dstep == 8'd127) begin
                    /* last bit consumed this cycle via dql/dqh update below */
                    r_s  <= r_neg ? (~{dql[62:0], dtake} + 64'd1) : {dql[62:0], dtake};
                    busy <= 1'b0;
                end else begin
                    drem <= dval;
                    if (dstep < 8'd64) dqh <= {dqh[62:0], dtake};
                    else               dql <= {dql[62:0], dtake};
                    dstep <= dstep + 1'b1;
                end
            end
        end
    end

    always @* begin
        prdata = 32'b0;
        case (paddr)
            8'h00: prdata = SIGNATURE;
            8'h18: prdata = {31'b0, busy};
            8'h1c: prdata = r_s[31:0];
            8'h20: prdata = r_s[63:32];
            default: prdata = 32'b0;
        endcase
    end
endmodule
