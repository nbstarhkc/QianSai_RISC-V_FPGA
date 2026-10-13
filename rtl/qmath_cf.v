`timescale 1ns/1ps
/* QMC1 — Q16.48 fix_mul / fix_div on the CPU CFU port (funct3 segment 4..7).
 *
 * Kernel transplanted from rtl/qmath.v (bit-exact vs rr_fix_mul/rr_fix_div,
 * round-half-away-from-zero, abs+sign done here). The APB leaf stays in the
 * design: the firmware three-way selftest (software vs APB vs CFU) proves the
 * CFU path bit-exact the same way qmth_selftest proved APB vs software.
 *
 * Motivation (HANDOFF 2026-09-26 (十六)): the APB leaf spends ~82 cycles per
 * mul on bus round-trips and ~283 per div; measured 98.3 ms per 600-step
 * window = 70% of formula evaluation. CFU issue is 1 cycle per instruction:
 *   mul: 2x SET + MUL(2-cycle pipe) + 2x READ  ~= 7 cycles
 *   div: 2x SET + DIV(128-cycle loop) + 2x READ ~= 133 cycles
 *
 * Instruction layout — semantics carried by funct3 alone. Rationale: on this
 * netlist function_id = {INSTRUCTION[31:25], INSTRUCTION[14:12]}, and a probe
 * (2026-09-26) showed INSTRUCTION bit 25 arriving STUCK AT 1 for funct7=0 and
 * funct7=1 alike (funct7=15 was fine), so funct7 low bits cannot be trusted:
 *   funct3=4 SET-a  {inputs_1,inputs_0} -> a_s        response 0
 *   funct3=5 SET-b  {inputs_1,inputs_0} -> b_s        response 0
 *   funct3=6 MUL    2-cycle pipelined -> r_s          response = r_s[31:0]
 *   funct3=7 DIV    128-cycle loop -> r_s             response = r_s[31:0]
 *   funct7=15 (any f3 in 4..7)                        response = SIGNATURE (f3=6)
 *                                                      or r_s[63:32] (f3=7)
 * The firmware reads the result low word straight from the MUL/DIV response
 * and the high word via funct7=15 on f3=7 — no funct7 low-bit decode anywhere.
 * Routing against sprite_ctor (funct3 0..3) happens in ddr3_example_top.v.
 *
 * HANDSHAKE — copied verbatim from sprite_ctor, whose header documents why
 * each rule exists (v1 of this file violated all three and hung the CPU on
 * the first selftest instruction):
 *   1. DATA BEFORE VALID: outputs_0 is registered one clock BEFORE rsp_valid
 *      (pend flag). The CPU freezes its capture of outputs_0 on the cycle
 *      BEFORE rsp_valid rises; same-clock updates lose the payload.
 *   2. rsp_valid is LEVEL-held until rsp_ready (never a one-cycle pulse).
 *   3. busy (and cmd_ready) clear only on the rsp_valid&&rsp_ready handshake,
 *      so a new command can never arrive while a response is in flight.
 *   cmd_ready = !rsp_valid && !busy.
 */
module qmath_cf (
    input  wire        clk,
    input  wire        reset,
    input  wire        cmd_valid,
    output wire        cmd_ready,
    input  wire [9:0]  function_id,
    input  wire [31:0] inputs_0,
    input  wire [31:0] inputs_1,
    output reg         rsp_valid,
    input  wire        rsp_ready,
    output reg  [31:0] outputs_0
);
    localparam [31:0] SIGNATURE = 32'h31434D51;   /* "QMC1" */

    wire [2:0] f3 = function_id[2:0];
    wire [6:0] f7 = function_id[9:3];

    reg        busy;      /* mul pipe or div loop outstanding */
    reg        pend;      /* payload registered, valid not yet raised */
    reg        div_run;
    reg [63:0] a_s, b_s, r_s;

    /* ---- kernel wires (from qmath.v) ---- */
    wire [63:0] a_abs = a_s[63] ? (~a_s + 64'd1) : a_s;
    wire [63:0] b_abs = b_s[63] ? (~b_s + 64'd1) : b_s;
    wire        r_neg = a_s[63] ^ b_s[63];

    /* S1: four 32x32 part products, registered */
    wire [31:0] a0 = a_abs[31:0], a1 = a_abs[63:32];
    wire [31:0] b0 = b_abs[31:0], b1 = b_abs[63:32];
    reg  [63:0] p00, p01, p10, p11;
    reg         m_s1;

    /* S2: fold + round + sign (combinational on registered products) */
    wire [63:0] mid     = (p00 >> 32) + (p01 & 64'hffffffff) + (p10 & 64'hffffffff);
    wire [63:0] prod_lo = {mid[31:0], p00[31:0]};
    wire [63:0] prod_hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    wire [64:0] lo_r    = {1'b0, prod_lo} + 65'h0000_8000_0000_0000;
    wire [63:0] hi_r    = prod_hi + {63'b0, lo_r[64]};
    wire [63:0] mul_q   = {hi_r[47:0], lo_r[63:48]};
    wire [63:0] mul_r   = r_neg ? (~mul_q + 64'd1) : mul_q;
    wire [63:0] div_r   = r_neg ? (~{dql[62:0], dtake} + 64'd1) : {dql[62:0], dtake};

    /* div: n = |a|<<48 + |b|/2 ; 128-step restoring, quotient .lo */
    wire [127:0] n_full = ({{64{1'b0}}, a_abs} << 48) + {{64{1'b0}}, (b_abs >> 1)};
    reg   [127:0] drem;
    reg   [63:0]  dql, dqh;
    reg   [7:0]   dstep;
    wire          dbit  = n_full[8'd127 - dstep];
    wire [127:0]  dnext = {drem[126:0], dbit};
    wire          dtake = (dnext >= {64'b0, b_abs});
    wire [127:0]  dval  = dtake ? (dnext - {64'b0, b_abs}) : dnext;

    assign cmd_ready = !rsp_valid && !busy;

    always @(posedge clk) begin
        if (reset) begin
            rsp_valid <= 1'b0; outputs_0 <= 32'b0;
            busy <= 1'b0; pend <= 1'b0; div_run <= 1'b0; m_s1 <= 1'b0;
            a_s <= 64'b0; b_s <= 64'b0; r_s <= 64'b0;
            p00 <= 0; p01 <= 0; p10 <= 0; p11 <= 0;
            drem <= 128'b0; dql <= 64'b0; dqh <= 64'b0; dstep <= 8'b0;
        end else begin
            /* rule 3: clear valid/busy only on the handshake */
            if (rsp_valid && rsp_ready) begin
                rsp_valid <= 1'b0;
                busy      <= 1'b0;
            end

            /* rule 1/2: payload registered here, valid rises next clock */
            if (pend) begin
                rsp_valid <= 1'b1;
                pend      <= 1'b0;
            end

            if (cmd_valid && cmd_ready) begin
                case (f3)
                    4'd4: begin             /* SET-a */
                        a_s <= {inputs_1, inputs_0};
                        outputs_0 <= 32'b0;
                        pend <= 1'b1;
                    end
                    4'd5: begin             /* SET-b */
                        b_s <= {inputs_1, inputs_0};
                        outputs_0 <= 32'b0;
                        pend <= 1'b1;
                    end
                    4'd6: begin             /* MUL (f7=15: signature probe) */
                        if (f7 == 7'd15) begin
                            outputs_0 <= SIGNATURE;
                            pend <= 1'b1;
                        end else begin
                            p00 <= a0 * b0;
                            p01 <= a0 * b1;
                            p10 <= a1 * b0;
                            p11 <= a1 * b1;
                            m_s1 <= 1'b1;
                            busy <= 1'b1;
                        end
                    end
                    4'd7: begin             /* DIV (f7=15: read hi) */
                        if (f7 == 7'd15) begin
                            outputs_0 <= r_s[63:32];
                            pend <= 1'b1;
                        end else if (b_abs == 0) begin
                            r_s <= 64'b0;
                            outputs_0 <= 32'b0;
                            pend <= 1'b1;
                        end else begin
                            dstep <= 8'd0;
                            drem  <= 128'b0;
                            dql   <= 64'b0;
                            dqh   <= 64'b0;
                            busy    <= 1'b1;
                            div_run <= 1'b1;
                        end
                    end
                    default: begin
                        outputs_0 <= 32'b0;
                        pend <= 1'b1;
                    end
                endcase
            end else if (m_s1) begin        /* MUL S2: fold + sign */
                r_s  <= mul_r;
                outputs_0 <= mul_r[31:0];   /* response payload = result lo */
                m_s1 <= 1'b0;
                pend <= 1'b1;               /* busy clears on the handshake */
            end else if (busy && div_run) begin
                if (dstep == 8'd127) begin
                    r_s  <= div_r;
                    div_run <= 1'b0;
                    outputs_0 <= div_r[31:0]; /* response payload = result lo */
                    pend <= 1'b1;           /* busy clears on the handshake */
                end else begin
                    drem <= dval;
                    if (dstep < 8'd64) dqh <= {dqh[62:0], dtake};
                    else               dql <= {dql[62:0], dtake};
                    dstep <= dstep + 1'b1;
                end
            end
        end
    end
endmodule
