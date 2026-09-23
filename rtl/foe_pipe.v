`timescale 1ns/1ps
`include "rtl/efx_bram_sdp.v"
/* FoePipe -- bulk foe mover: pos += vel, field bounds, ship AABB hit flag.
 *
 * APB page 0x05:
 *   0x00 "FEP1"   0x04 ctrl.start   0x08 ship_x   0x0c ship_y
 *   0x10 hit_w    0x14 bound_x      0x18 bound_y  0x1c nrec (1..256, 0 => idle)
 *   0x20 status   0x24 stream idx   0x28 wdata (field auto-inc 0..6)
 *   0x2c rdata    (field auto-inc 0..6)
 *
 * Record (7 x 32b, 2 M9K @ COLW=16):
 *   0 x, 1 y, 2 mx, 3 my, 4 flags[0]=valid [1]=xrev [2]=hw_hit, 5 px, 6 py
 * After start: x,y updated; px,py = old x,y.
 *   valid cleared on oob of the *old* (pre-move) position -- matches software.
 *   hw_hit set when |new-ship| < hit_w on both axes (early reject only).
 *   Hardware never removes on hit: software must still run player_foe_hit
 *   (IKA absorb / GW reflect / swept + player_destroy). Clearing valid here
 *   would delete bullets without destroying the ship -- that changes gameplay.
 */
module foe_pipe (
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
    localparam [31:0] SIGNATURE = 32'h46455031; /* FEP1 */
    localparam NREC = 256;
    localparam NFIELD = 7;

    wire wr = psel && penable && pwrite;
    wire rd = psel && penable && !pwrite;

    reg [31:0] ship_x, ship_y, hit_w, bound_x, bound_y;
    reg [8:0]  nrec;
    reg        busy;
    reg [8:0]  hit_count;
    reg [2:0]  sfield, rfield;
    reg [7:0]  sidx;
    reg [8:0]  m_done;
    reg [7:0]  ridx;

    reg [31:0] r_x, r_y, r_mx, r_my, r_flg;
    reg [7:0]  m_i;
    reg [1:0]  m_st;
    localparam M_IDLE = 2'd0, M_LOAD = 2'd1, M_WB = 2'd2;

    /* same address on every bank => all fields land together one cycle later.
     * Write stream walks sidx; result reads walk ridx. Using sidx for both made
     * every readback hit slot 0 and drop the whole pool. */
    wire [7:0] ra = busy ? m_i : ridx;
    wire [31:0] f0, f1, f2, f3, f4, f5, f6;
    wire wb = (m_st == M_WB);

    wire valid = r_flg[0];
    /* mx already has xReverse applied on the CPU; do not flip again here. */
    wire signed [31:0] nx = $signed(r_x) + $signed(r_mx);
    wire signed [31:0] ny = $signed(r_y) + $signed(r_my);
    /* oob tests the pre-move position, same as software fe->px/fe->py */
    wire oob = ($signed(r_x) < -$signed(bound_x)) || ($signed(r_x) >= $signed(bound_x)) ||
               ($signed(r_y) < -$signed(bound_y)) || ($signed(r_y) >= $signed(bound_y));
    wire signed [31:0] adx = nx - $signed(ship_x);
    wire signed [31:0] ady = ny - $signed(ship_y);
    wire hit = ((adx[31] ? -adx : adx) < $signed(hit_w)) &&
               ((ady[31] ? -ady : ady) < $signed(hit_w));
    /* bit0 valid, bit1 xrev, bit2 hw_hit (software still owns destroy/absorb) */
    wire [31:0] wb_flg = (!valid) ? {r_flg[31:3], 1'b0, r_flg[1:0]} :
                         (oob)    ? {r_flg[31:3], 1'b0, r_flg[1], 1'b0} :
                         (hit)    ? {r_flg[31:3], 1'b1, r_flg[1:0]} :
                                    {r_flg[31:3], 1'b0, r_flg[1:0]};

    genvar gi;
    generate
    for (gi = 0; gi < NFIELD; gi = gi + 1) begin : banks
        wire we_str = wr && (paddr == 8'h28) && (sfield == gi[2:0]);
        wire we_m = wb && (gi == 0 || gi == 1 || gi == 4 || gi == 5 || gi == 6);
        wire [31:0] wd_m = (gi == 0) ? nx     :
                           (gi == 1) ? ny     :
                           (gi == 4) ? wb_flg :
                           (gi == 5) ? r_x    : r_y;
        wire [7:0] wa = we_m ? m_i : sidx;
        wire [31:0] wd = we_m ? wd_m : pwdata;
        wire [31:0] rdo;
        efx_bram_sdp #(.WIDTH(32), .AW(8), .COLW(16)) u_mem (
            .clk(clk), .rclk(clk),
            .we(we_str || we_m), .we_byte(4'hf),
            .waddr(wa), .wdata(wd),
            .re(1'b1), .raddr(ra),
            .rdata(rdo)
        );
        if (gi == 0) assign f0 = rdo;
        if (gi == 1) assign f1 = rdo;
        if (gi == 2) assign f2 = rdo;
        if (gi == 3) assign f3 = rdo;
        if (gi == 4) assign f4 = rdo;
        if (gi == 5) assign f5 = rdo;
        if (gi == 6) assign f6 = rdo;
    end
    endgenerate

    always @(posedge clk) begin
        if (reset) begin
            m_st <= M_IDLE; busy <= 0; hit_count <= 0;
            m_i <= 0; m_done <= 0; sidx <= 0; ridx <= 0; sfield <= 0; rfield <= 0;
            ship_x <= 0; ship_y <= 0; hit_w <= 32'd8000;
            bound_x <= 32'd40960; bound_y <= 32'd61440;
            nrec <= 9'd256;
            pready <= 1; pslverr <= 0;
            r_x <= 0; r_y <= 0; r_mx <= 0; r_my <= 0; r_flg <= 0;
        end else begin
            pready <= 1'b1;
            pslverr <= 1'b0;

            if (wr) begin
                case (paddr)
                    8'h00: ;
                    8'h04: if (!busy && pwdata[0]) begin
                        busy <= 1'b1; m_i <= 0; m_done <= 0;
                        m_st <= M_IDLE; hit_count <= 0;
                    end
                    8'h08: ship_x  <= pwdata;
                    8'h0c: ship_y  <= pwdata;
                    8'h10: hit_w   <= pwdata;
                    8'h14: bound_x <= pwdata;
                    8'h18: bound_y <= pwdata;
                    8'h1c: nrec    <= pwdata[8:0];
                    8'h24: begin
                        sidx <= pwdata[7:0]; sfield <= 0;
                        ridx <= pwdata[7:0]; rfield <= 0;
                    end
                    8'h28: if (sfield == 3'd6) begin
                        sfield <= 0; sidx <= sidx + 1'b1;
                    end else sfield <= sfield + 1'b1;
                    8'h2c: if (rfield == 3'd6) begin
                        rfield <= 0; ridx <= ridx + 1'b1;
                    end else rfield <= rfield + 1'b1;
                    default: ;
                endcase
            end
            if (rd && paddr == 8'h2c) begin
                if (rfield == 3'd6) begin
                    rfield <= 0; ridx <= ridx + 1'b1;
                end else rfield <= rfield + 1'b1;
            end

            case (m_st)
                M_IDLE: if (busy) begin
                    /* nrec is 9-bit so a full 256-record page works (nrec[7:0]
                     * of 256 is 0 and would finish before any work). nrec=0
                     * completes immediately. */
                    if (m_done >= nrec) begin
                        busy <= 1'b0;
                    end else m_st <= M_LOAD;
                end
                M_LOAD: begin
                    r_x   <= f0;
                    r_y   <= f1;
                    r_mx  <= f2;
                    r_my  <= f3;
                    r_flg <= f4;
                    m_st  <= M_WB;
                end
                M_WB: begin
                    if (hit && valid) hit_count <= hit_count + 1'b1;
                    m_done <= m_done + 1'b1;
                    m_i  <= m_i + 1'b1;
                    m_st <= M_IDLE;
                end
                default: m_st <= M_IDLE;
            endcase
        end
    end

    always @* begin
        prdata = 32'b0;
        case (paddr)
            8'h00: prdata = SIGNATURE;
            8'h04: prdata = {31'b0, busy};
            8'h20: prdata = {busy, 6'b0, hit_count[7:0], 8'b0, 7'b0, ~busy};
            8'h24: prdata = {24'b0, sidx};
            8'h2c: case (rfield)
                3'd0: prdata = f0;
                3'd1: prdata = f1;
                3'd2: prdata = f2;
                3'd3: prdata = f3;
                3'd4: prdata = f4;
                3'd5: prdata = f5;
                default: prdata = f6;
            endcase
            default: prdata = 32'b0;
        endcase
    end
endmodule
