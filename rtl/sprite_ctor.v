`timescale 1ns/1ps
/* SPC1 - sprite geometry constructor on the CPU's CFU (custom instruction) port.
 *
 * Offloads the integer half of emit_cell_ang(): the 6 mul16 matrix terms, the
 * four-corner bounding box, the frame/clip-window clipping and the u0/v0 source
 * origin. Those are 334 of the 417 instructions the bullet draw path spends per
 * sprite (measured: 14.6 ms/frame of pure compute at ~1000 bullets).
 *
 * The float half stays on the CPU (w2sx/w2sy, sc_fix, inv_fix, cos/sin table
 * lookups), so this unit only has to reproduce integer arithmetic that is
 * exactly copyable:
 *   mul16(x,y) = (int32_t)(((int64_t)x * y) >> 16)      arithmetic shift
 *   corner     = cx + ((a*dx + b*dy) >> 16)             32-bit wrap, then >>16
 * Keeping floats out means there is no rounding difference to reconcile.
 *
 * PIPELINE HISTORY - both earlier versions failed timing:
 *   v1 (purely combinational): r_scfix -> q_v0, 22.66 ns, 98 levels, -11.98 ns.
 *   v2 (4 stages, corners computed in one clock): s1_ay -> s2_p2x, 13.52 ns,
 *      64 levels, -3.77 ns - 16 multiplies plus their sums in a single stage.
 *   v3 (this one, 6 stages) registers the products separately. Only EIGHT
 *      products are distinct, because the four corners share them:
 *        p0 = a*dx0 + b*dy0   p1 = a*dx1 + b*dy0
 *        p2 = a*dx1 + b*dy2   p3 = a*dx0 + b*dy2
 *      so S2 issues 8 multiplies (depth of one), S3 sums pairs.
 *   S1 matrix terms | S2 products | S3 corners | S4 min/max | S5 bbox+clip
 *   | S6 u0/v0.  COMPUTE therefore takes 6 clocks; READ stays single-cycle.
 *
 * CFU protocol (EfxSapphireSoc cpu0_customInstruction_*):
 *   cmd_valid/function_id/inputs_0/inputs_1 -> this unit
 *   rsp_valid/outputs_0                     <- this unit
 * One request at a time (cmd_ready = !rsp_valid).
 *
 * function_id layout follows the CPU: the netlist builds it as
 *   {INSTRUCTION[31:25], INSTRUCTION[14:12]} = {funct7, funct3}
 * so funct3 lands in function_id[2:0] and funct7 in function_id[9:3].
 *
 *   funct3 (op)      0 SET      funct7 (index) 0..4: latch {inputs_1,inputs_0}
 *                              order: cs sn | sc_fix inv_fix | cx cy | w h | ax ay
 *                    1 SETCLIP  inputs_0 = clip x0, inputs_1 = clip x1
 *                    2 COMPUTE  run the pipeline; outputs_0 = 0 (6 clocks)
 *                    3 READ     index 0..7 -> ia, ib, ic, id, u0, v0,
 *                               {y0,x0}, {bh,bw}
 *
 * Signature: READ funct7=15 returns 0x31504353 ("SPC1"), outside the index
 * range above, so the firmware can probe it safely.
 *
 * HANDSHAKE: at most one command is outstanding (busy), and every response is
 * data-before-valid -- outputs_0 is registered one clock before rsp_valid.
 *
 * The CPU enables its response capture with rsp_ready, which is already high
 * while the CFU instruction sits in memory_toWriteBack, and it will not fire a
 * new command while cfu_rsp_valid is high. Raising outputs_0 and rsp_valid in
 * the same clock therefore lets the capture freeze the PREVIOUS payload; for
 * the first READ after a COMPUTE that stale payload is COMPUTE's own
 * outputs_0 of 0, which is exactly the observed "index 0 reads 0 while every
 * other index is correct". Separating payload from valid makes the capture
 * timing-independent.
 */
module sprite_ctor (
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
    localparam signed [31:0] FB_W = 32'sd640;
    localparam signed [31:0] FB_H = 32'sd480;
    localparam [31:0] SIGNATURE = 32'h31504353;   /* "SPC1" */

    localparam [2:0] OP_SET = 3'd0, OP_SETCLIP = 3'd1, OP_COMPUTE = 3'd2, OP_READ = 3'd3;

    wire [2:0] op    = function_id[2:0];   /* funct3 */
    wire [6:0] index = function_id[9:3];   /* funct7 */

    reg        busy;         /* a command is outstanding */
    reg        pend;         /* payload registered, valid not yet raised */
    reg [15:0] dbg_accept;   /* commands accepted, for handshake accounting */

    /* ---- parameter registers (SET / SETCLIP) ---- */
    reg signed [31:0] r_cs, r_sn, r_scfix, r_invfix, r_cx, r_cy;
    reg signed [31:0] r_w, r_h, r_ax, r_ay, r_cli0, r_cli1;

    /* ---- results (written by S6) ---- */
    reg signed [31:0] q_ia, q_ib, q_ic, q_id, q_u0, q_v0;
    reg signed [31:0] q_x0, q_y0, q_bw, q_bh;

    function signed [31:0] mul16(input signed [31:0] x, input signed [31:0] y);
        reg signed [63:0] p;
        begin
            p = $signed(x) * $signed(y);
            mul16 = p[47:16];
        end
    endfunction

    /* ================= S1: matrix terms ================= */
    wire signed [31:0] w_sn_sc = mul16(r_sn, r_scfix);
    wire signed [31:0] w_a  = mul16(r_cs, r_scfix);
    wire signed [31:0] w_cc = w_sn_sc;
    wire signed [31:0] w_d  = w_a;
    wire signed [31:0] w_ia = mul16(r_cs, r_invfix);
    wire signed [31:0] w_ib = mul16(r_sn, r_invfix);

    reg signed [31:0] s1_a, s1_b, s1_cc, s1_d, s1_ia, s1_ib;
    reg signed [31:0] s1_cx, s1_cy, s1_ax, s1_ay, s1_cli0, s1_cli1;
    reg signed [31:0] s1_dx0, s1_dy0, s1_dx1, s1_dy2;
    reg               s1_v;

    /* ================= S2: eight distinct products ================= */
    reg signed [31:0] s2_p_adx0, s2_p_adx1, s2_p_bdy0, s2_p_bdy2;
    reg signed [31:0] s2_p_cdx0, s2_p_cdx1, s2_p_ddy0, s2_p_ddy2;
    reg signed [31:0] s2_ia, s2_ib, s2_ic, s2_id;
    reg signed [31:0] s2_cx, s2_cy, s2_ax, s2_ay, s2_cli0, s2_cli1;
    reg               s2_v;

    /* ================= S3: corners ================= */
    reg signed [31:0] s3_p0x, s3_p0y, s3_p1x, s3_p1y;
    reg signed [31:0] s3_p2x, s3_p2y, s3_p3x, s3_p3y;
    reg signed [31:0] s3_ia, s3_ib, s3_ic, s3_id;
    reg signed [31:0] s3_cx, s3_cy, s3_ax, s3_ay, s3_cli0, s3_cli1;
    reg               s3_v;

    /* ================= S4: bbox min/max ================= */
    function signed [31:0] min4(input signed [31:0] u, v, w_, x);
        begin min4 = (u < v) ? u : v;
              if (w_ < min4) min4 = w_;
              if (x  < min4) min4 = x;  end
    endfunction
    function signed [31:0] max4(input signed [31:0] u, v, w_, x);
        begin max4 = (u > v) ? u : v;
              if (w_ > max4) max4 = w_;
              if (x  > max4) max4 = x;  end
    endfunction

    wire signed [31:0] x0f = min4(s3_p0x, s3_p1x, s3_p2x, s3_p3x);
    wire signed [31:0] x1f = max4(s3_p0x, s3_p1x, s3_p2x, s3_p3x);
    wire signed [31:0] y0f = min4(s3_p0y, s3_p1y, s3_p2y, s3_p3y);
    wire signed [31:0] y1f = max4(s3_p0y, s3_p1y, s3_p2y, s3_p3y);

    reg signed [31:0] s4_x0f, s4_x1f, s4_y0f, s4_y1f;
    reg signed [31:0] s4_ia, s4_ib, s4_ic, s4_id;
    reg signed [31:0] s4_cx, s4_cy, s4_ax, s4_ay, s4_cli0, s4_cli1;
    reg               s4_v;

    /* ================= S5: bbox + clip ================= */
    wire signed [31:0] nx0 = s4_x0f - 32'sd1;
    wire signed [31:0] ny0 = s4_y0f - 32'sd1;
    wire signed [31:0] nbw = s4_x1f + 32'sd2 - nx0;
    wire signed [31:0] nbh = s4_y1f + 32'sd2 - ny0;

    wire signed [31:0] bx0 = (nx0 < 0) ? 32'sd0 : nx0;
    wire signed [31:0] bbw = (nx0 < 0) ? (nbw + nx0) : nbw;
    wire signed [31:0] by0 = (ny0 < 0) ? 32'sd0 : ny0;
    wire signed [31:0] bbh = (ny0 < 0) ? (nbh + ny0) : nbh;

    wire signed [31:0] cx0 = (bx0 + bbw > FB_W) ? (FB_W - bx0) : bbw;
    wire signed [31:0] cy0 = (by0 + bbh > FB_H) ? (FB_H - by0) : bbh;

    wire clip_on = (s4_cli0 > 0) || (s4_cli1 < FB_W);
    wire signed [31:0] cdx    = bx0 < s4_cli0 ? s4_cli0 : bx0;
    wire signed [31:0] cdleft = bx0 < s4_cli0 ? (s4_cli0 - bx0) : 32'sd0;
    wire signed [31:0] cdw    = cx0 - cdleft;
    wire signed [31:0] cdw2   = (cdx + cdw > s4_cli1) ? (s4_cli1 - cdx) : cdw;
    wire signed [31:0] fx0    = clip_on ? cdx  : bx0;
    wire signed [31:0] fbw    = clip_on ? cdw2 : cx0;

    reg signed [31:0] s5_x0, s5_y0, s5_bw, s5_bh;
    reg signed [31:0] s5_cx, s5_cy, s5_ax, s5_ay;
    reg signed [31:0] s5_ia, s5_ib, s5_ic, s5_id;
    reg               s5_v;

    /* ================= S6: u0 / v0 ================= */
    wire signed [31:0] u0 = s5_ia * (s5_x0 - s5_cx) + s5_ib * (s5_y0 - s5_cy)
                          + (s5_ax <<< 16) + 32'sd32768;
    wire signed [31:0] v0 = s5_ic * (s5_x0 - s5_cx) + s5_id * (s5_y0 - s5_cy)
                          + (s5_ay <<< 16) + 32'sd32768;

    assign cmd_ready = !rsp_valid && !busy;

    reg [31:0] read_data;
    always @* begin
        case (index)
            7'd0: read_data = q_ia;
            7'd1: read_data = q_ib;
            7'd2: read_data = q_ic;
            7'd3: read_data = q_id;
            7'd4: read_data = q_u0;
            7'd5: read_data = q_v0;
            7'd6: read_data = {q_y0[15:0], q_x0[15:0]};
            7'd7: read_data = {q_bh[15:0], q_bw[15:0]};
            /* diagnostics, outside the documented range */
            7'd8:  read_data = s1_ia;
            7'd9:  read_data = {31'b0, s1_v};
            7'd10: read_data = {16'b0, dbg_accept};
            7'd11: read_data = {31'b0, busy};
            7'd15: read_data = SIGNATURE;
            default: read_data = 32'd0;
        endcase
    end

    always @(posedge clk) begin
        if (reset) begin
            rsp_valid <= 1'b0; outputs_0 <= 32'd0;
            busy <= 1'b0; pend <= 1'b0; dbg_accept <= 16'd0;
            r_cs <= 0; r_sn <= 0; r_scfix <= 0; r_invfix <= 0;
            r_cx <= 0; r_cy <= 0; r_w <= 0; r_h <= 0; r_ax <= 0; r_ay <= 0;
            r_cli0 <= 0; r_cli1 <= FB_W;
            q_ia <= 0; q_ib <= 0; q_ic <= 0; q_id <= 0; q_u0 <= 0; q_v0 <= 0;
            q_x0 <= 0; q_y0 <= 0; q_bw <= 0; q_bh <= 0;
            s1_v <= 0; s2_v <= 0; s3_v <= 0; s4_v <= 0; s5_v <= 0;
            s1_a <= 0; s1_b <= 0; s1_cc <= 0; s1_d <= 0; s1_ia <= 0; s1_ib <= 0;
            s1_cx <= 0; s1_cy <= 0; s1_ax <= 0; s1_ay <= 0; s1_cli0 <= 0; s1_cli1 <= FB_W;
            s1_dx0 <= 0; s1_dy0 <= 0; s1_dx1 <= 0; s1_dy2 <= 0;
            s2_p_adx0 <= 0; s2_p_adx1 <= 0; s2_p_bdy0 <= 0; s2_p_bdy2 <= 0;
            s2_p_cdx0 <= 0; s2_p_cdx1 <= 0; s2_p_ddy0 <= 0; s2_p_ddy2 <= 0;
            s2_ia <= 0; s2_ib <= 0; s2_ic <= 0; s2_id <= 0;
            s2_cx <= 0; s2_cy <= 0; s2_ax <= 0; s2_ay <= 0; s2_cli0 <= 0; s2_cli1 <= FB_W;
            s3_p0x <= 0; s3_p0y <= 0; s3_p1x <= 0; s3_p1y <= 0;
            s3_p2x <= 0; s3_p2y <= 0; s3_p3x <= 0; s3_p3y <= 0;
            s3_ia <= 0; s3_ib <= 0; s3_ic <= 0; s3_id <= 0;
            s3_cx <= 0; s3_cy <= 0; s3_ax <= 0; s3_ay <= 0; s3_cli0 <= 0; s3_cli1 <= FB_W;
            s4_x0f <= 0; s4_x1f <= 0; s4_y0f <= 0; s4_y1f <= 0;
            s4_ia <= 0; s4_ib <= 0; s4_ic <= 0; s4_id <= 0;
            s4_cx <= 0; s4_cy <= 0; s4_ax <= 0; s4_ay <= 0; s4_cli0 <= 0; s4_cli1 <= FB_W;
            s5_x0 <= 0; s5_y0 <= 0; s5_bw <= 0; s5_bh <= 0;
            s5_cx <= 0; s5_cy <= 0; s5_ax <= 0; s5_ay <= 0;
            s5_ia <= 0; s5_ib <= 0; s5_ic <= 0; s5_id <= 0;
        end else begin
            if (rsp_valid && rsp_ready) begin
                rsp_valid <= 1'b0;
                busy      <= 1'b0;
            end

            /* Data before valid: the CPU enables its response capture with
               rsp_ready, which is already high while the CFU instruction sits
               in flight, so raising outputs_0 and rsp_valid in the same clock
               lets the capture freeze the PREVIOUS payload -- for the first
               READ after a COMPUTE that is COMPUTE's own outputs_0 of 0.
               Registering the payload one clock before its valid makes the
               capture timing-independent. */
            if (pend) begin
                rsp_valid <= 1'b1;
                pend      <= 1'b0;
            end

            /* ---- S1: matrix terms ---- */
            s1_a <= w_a; s1_b <= -w_sn_sc; s1_cc <= w_cc; s1_d <= w_d;
            s1_ia <= w_ia; s1_ib <= w_ib;
            s1_cx <= r_cx; s1_cy <= r_cy; s1_ax <= r_ax; s1_ay <= r_ay;
            s1_cli0 <= r_cli0; s1_cli1 <= r_cli1;
            s1_dx0 <= -r_ax; s1_dy0 <= -r_ay;
            s1_dx1 <= r_w - r_ax; s1_dy2 <= r_h - r_ay;
            s1_v <= (cmd_valid && cmd_ready && op == OP_COMPUTE);

            /* ---- S2: eight products, one multiply deep ---- */
            s2_p_adx0 <= s1_a  * s1_dx0;   s2_p_bdy0 <= s1_b  * s1_dy0;
            s2_p_adx1 <= s1_a  * s1_dx1;   s2_p_bdy2 <= s1_b  * s1_dy2;
            s2_p_cdx0 <= s1_cc * s1_dx0;   s2_p_ddy0 <= s1_d  * s1_dy0;
            s2_p_cdx1 <= s1_cc * s1_dx1;   s2_p_ddy2 <= s1_d  * s1_dy2;
            s2_ia <= s1_ia; s2_ib <= s1_ib; s2_ic <= -s1_ib; s2_id <= s1_ia;
            s2_cx <= s1_cx; s2_cy <= s1_cy; s2_ax <= s1_ax; s2_ay <= s1_ay;
            s2_cli0 <= s1_cli0; s2_cli1 <= s1_cli1;
            s2_v <= s1_v;

            /* ---- S3: corners ---- */
            s3_p0x <= s2_cx + ((s2_p_adx0 + s2_p_bdy0) >>> 16);
            s3_p0y <= s2_cy + ((s2_p_cdx0 + s2_p_ddy0) >>> 16);
            s3_p1x <= s2_cx + ((s2_p_adx1 + s2_p_bdy0) >>> 16);
            s3_p1y <= s2_cy + ((s2_p_cdx1 + s2_p_ddy0) >>> 16);
            s3_p2x <= s2_cx + ((s2_p_adx1 + s2_p_bdy2) >>> 16);
            s3_p2y <= s2_cy + ((s2_p_cdx1 + s2_p_ddy2) >>> 16);
            s3_p3x <= s2_cx + ((s2_p_adx0 + s2_p_bdy2) >>> 16);
            s3_p3y <= s2_cy + ((s2_p_cdx0 + s2_p_ddy2) >>> 16);
            s3_ia <= s2_ia; s3_ib <= s2_ib; s3_ic <= s2_ic; s3_id <= s2_id;
            s3_cx <= s2_cx; s3_cy <= s2_cy; s3_ax <= s2_ax; s3_ay <= s2_ay;
            s3_cli0 <= s2_cli0; s3_cli1 <= s2_cli1;
            s3_v <= s2_v;

            /* ---- S4: bbox min/max ---- */
            s4_x0f <= x0f; s4_x1f <= x1f; s4_y0f <= y0f; s4_y1f <= y1f;
            s4_ia <= s3_ia; s4_ib <= s3_ib; s4_ic <= s3_ic; s4_id <= s3_id;
            s4_cx <= s3_cx; s4_cy <= s3_cy; s4_ax <= s3_ax; s4_ay <= s3_ay;
            s4_cli0 <= s3_cli0; s4_cli1 <= s3_cli1;
            s4_v <= s3_v;

            /* ---- S5: bbox + clip ---- */
            s5_x0 <= fx0; s5_y0 <= by0; s5_bw <= fbw; s5_bh <= cy0;
            s5_cx <= s4_cx; s5_cy <= s4_cy; s5_ax <= s4_ax; s5_ay <= s4_ay;
            s5_ia <= s4_ia; s5_ib <= s4_ib; s5_ic <= s4_ic; s5_id <= s4_id;
            s5_v <= s4_v;

            /* ---- S6: u0 / v0 ---- */
            if (s5_v) begin
                q_ia <= s5_ia; q_ib <= s5_ib; q_ic <= s5_ic; q_id <= s5_id;
                q_u0 <= u0; q_v0 <= v0;
                q_x0 <= s5_x0; q_y0 <= s5_y0; q_bw <= s5_bw; q_bh <= s5_bh;
                outputs_0 <= 32'd0;
                pend <= 1'b1;
            end

            /* ---- command decode ---- */
            if (cmd_valid && cmd_ready) begin
                busy       <= 1'b1;
                dbg_accept <= dbg_accept + 16'd1;
                case (op)
                    OP_SET: begin
                        case (index)
                            7'd0: begin r_cs <= inputs_0; r_sn <= inputs_1; end
                            7'd1: begin r_scfix <= inputs_0; r_invfix <= inputs_1; end
                            7'd2: begin r_cx <= inputs_0; r_cy <= inputs_1; end
                            7'd3: begin r_w <= inputs_0; r_h <= inputs_1; end
                            7'd4: begin r_ax <= inputs_0; r_ay <= inputs_1; end
                            default: ;
                        endcase
                        outputs_0 <= 32'd0;
                        pend <= 1'b1;
                    end
                    OP_SETCLIP: begin
                        r_cli0 <= inputs_0; r_cli1 <= inputs_1;
                        outputs_0 <= 32'd0;
                        pend <= 1'b1;
                    end
                    OP_READ: begin
                        outputs_0 <= read_data;
                        pend <= 1'b1;
                    end
                    default: ;   /* COMPUTE: response comes from S6 */
                endcase
            end
        end
    end
endmodule
