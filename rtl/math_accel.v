`timescale 1ns/1ps
/* Small APB helper for the CPU-side survivor simulation.  One operation
   normalizes (x,y) and scales it by speed: vx=x*speed/length, vy=y*speed/length.
   The firmware already supplies post-clamp integer direction components, so the
   inputs fit in signed 16-bit ranges.  The result is the same floor division
   used by the RV32 software fallback; no floating point or inferred RAM.

   APB page 0x0300:
     0x300 signature "VEC1"; 0x304 packed {y,x}; 0x30c speed (starts op).
     0x310 status[0]; 0x314 packed {vy,vx}.  A result read stalls APB until
     done and also returns the FSM to idle, so one call is two writes plus one read.
*/
module math_accel (
    input wire clk,
    input wire reset,
    input wire [7:0] paddr,
    input wire psel,
    input wire penable,
    input wire pwrite,
    input wire [31:0] pwdata,
    output reg [31:0] prdata,
    output reg pready,
    output reg pslverr
);
    localparam [1:0] S_IDLE=2'd0, S_SQRT=2'd1, S_DIV=2'd2, S_DONE=2'd3;
    localparam [31:0] SIGNATURE=32'h56454331; /* VEC1 */

    reg [31:0] packed_in, speedin;
    reg signed [15:0] result_x, result_y;
    reg [1:0] state;
    reg [5:0] step;

    /* 34-bit sum of two signed 16-bit squares; sqrt is 17 bits. */
    reg [33:0] sqrt_n;
    reg [19:0] sqrt_rem;
    reg [16:0] sqrt_root;

    /* Products stay well inside 33 bits for the supplied game ranges. */
    reg [32:0] num_x, num_y;
    reg [31:0] quotient_x, quotient_y;
    reg [19:0] remainder_x, remainder_y;
    reg sign_x, sign_y;

    wire access=psel && penable;
    wire read=access && !pwrite;
    wire start=access && pwrite && paddr==8'h0c && state==S_IDLE;
    wire [15:0] xabs=packed_in[15] ? (~packed_in[15:0]+1'b1) : packed_in[15:0];
    wire [15:0] yabs=packed_in[31] ? (~packed_in[31:16]+1'b1) : packed_in[31:16];
    wire [15:0] speedabs=speedin[15] ? (~speedin[15:0]+1'b1) : speedin[15:0];
    wire [32:0] product_x={17'b0,xabs}*{17'b0,speedabs};
    wire [32:0] product_y={17'b0,yabs}*{17'b0,speedabs};
    wire [33:0] square_sum={17'b0,xabs}*{17'b0,xabs} + {17'b0,yabs}*{17'b0,yabs};

    /* Square-root datapath: two input bits per iteration. The pair is rem*4+2
       bits, so the trial value must be 4*root+1 ({root,2'b01}); 2*root+1 made
       almost every length too large (isqrt(10000)=120), slowing all hardware-
       normalised vectors by up to ~17% versus the exact software fallback. */
    wire [19:0] sqrt_pair={sqrt_rem[17:0],sqrt_n[2*step+1 -:2]};
    wire [19:0] sqrt_test={1'b0,sqrt_root,2'b01};
    wire sqrt_take=sqrt_pair>=sqrt_test;

    /* Restoring division for both output axes in parallel. */
    wire [19:0] div_x={remainder_x[18:0],num_x[step]};
    wire [19:0] div_y={remainder_y[18:0],num_y[step]};
    wire [16:0] divisor=sqrt_root;
    wire take_x=div_x>=divisor, take_y=div_y>=divisor;
    wire [15:0] final_x={quotient_x[30:0],take_x};
    wire [15:0] final_y={quotient_y[30:0],take_y};

    always @(posedge clk) begin
        if(reset) begin
            packed_in<=0; speedin<=0; result_x<=0; result_y<=0;
            state<=S_IDLE; step<=0; sqrt_n<=0; sqrt_rem<=0; sqrt_root<=0;
            num_x<=0; num_y<=0; quotient_x<=0; quotient_y<=0;
            remainder_x<=0; remainder_y<=0; sign_x<=0; sign_y<=0;
        end else begin
            case(state)
                S_IDLE: begin
                    if(access && pwrite) begin
                        case(paddr)
                                8'h04: packed_in<=pwdata;
                            8'h0c: speedin<=pwdata[15:0];
                            default: ;
                        endcase
                    end
                    if(start) begin
                        sqrt_n<=square_sum;
                        sqrt_rem<=0; sqrt_root<=0; step<=6'd16; state<=S_SQRT;
                        sign_x<=packed_in[15]; sign_y<=packed_in[31];
                    end
                end
                S_SQRT: begin
                    if(sqrt_take) begin
                        sqrt_rem<=sqrt_pair-sqrt_test;
                        sqrt_root<={sqrt_root[15:0],1'b1};
                    end else begin
                        sqrt_rem<=sqrt_pair;
                        sqrt_root<={sqrt_root[15:0],1'b0};
                    end
                    if(step==0) begin
                        num_x<=product_x; num_y<=product_y;
                        remainder_x<=0; remainder_y<=0;
                        quotient_x<=0; quotient_y<=0; step<=6'd32; state<=S_DIV;
                    end else step<=step-1'b1;
                end
                S_DIV: begin
                    if(take_x) begin
                        remainder_x<=div_x-divisor;
                        quotient_x<={quotient_x[30:0],1'b1};
                    end else begin
                        remainder_x<=div_x;
                        quotient_x<={quotient_x[30:0],1'b0};
                    end
                    if(take_y) begin
                        remainder_y<=div_y-divisor;
                        quotient_y<={quotient_y[30:0],1'b1};
                    end else begin
                        remainder_y<=div_y;
                        quotient_y<={quotient_y[30:0],1'b0};
                    end
                    if(step==0) begin
                        result_x<=sqrt_root==0 ? 16'sd0 :
                            (sign_x ? -$signed(final_x) : $signed(final_x));
                        result_y<=sqrt_root==0 ? 16'sd0 :
                            (sign_y ? -$signed(final_y) : $signed(final_y));
                        state<=S_DONE;
                    end else step<=step-1'b1;
                end
                S_DONE: begin
                    if(access && pwrite && paddr==8'h04) begin
                        packed_in<=pwdata;
                        state<=S_IDLE;
                    end
                end
            endcase
            if(access && !pwrite && paddr==8'h14 && state==S_DONE) state<=S_IDLE;
        end
    end

    always @* begin
        prdata=32'b0; pready=1'b0; pslverr=1'b0;
        if(access) begin
            pslverr=paddr[1:0]!=2'b00;
            if(!pwrite) begin
                case(paddr)
                    8'h00: begin prdata=SIGNATURE; pready=1'b1; end
                    8'h10: begin prdata={31'b0,state==S_DONE}; pready=1'b1; end
                    8'h14: begin prdata={result_y,result_x}; pready=(state==S_DONE); end
                    default: begin prdata=32'b0; pready=1'b1; end
                endcase
            end else pready=1'b1;
        end
    end
endmodule
