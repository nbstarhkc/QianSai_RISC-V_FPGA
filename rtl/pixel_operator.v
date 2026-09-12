// Three-stage ARGB8888 pixel operator (solid / copy / color key / alpha).
//
// The multiply levels are deliberately split across pipeline stages so the
// compiler can use the Titanium DSP interface registers (P/O) instead of
// running both multiplies combinationally. A single global advance signal
// shifts every stage, so one downstream stall holds the whole pipeline and
// pixels never separate from their coordinates. in_last/out_last travel with
// the data so the DMA does not have to model the operator latency.
module pixel_operator(
 input  wire        clk,
 input  wire        reset,
 input  wire        in_valid,
 output wire        in_ready,
 input  wire        in_last,
 input  wire [1:0]  op,
 input  wire [31:0] src_pixel,
 input  wire [31:0] dst_pixel,
 input  wire [31:0] solid_pixel,
 input  wire [31:0] color_key,
 input  wire [7:0]  global_alpha,
 output wire        out_valid,
 input  wire        out_ready,
 output wire        out_last,
 output wire [31:0] out_pixel,
 output wire        out_write
);
localparam OP_SOLID=2'd0, OP_COPY=2'd1, OP_KEY=2'd2, OP_ALPHA=2'd3;

// Exact floor(n/255) for 0<=n<=65535 using shifts. The divider form did not
// close timing at 100 MHz; this form is numerically identical for every value
// used here and is verified against an arithmetic /255 reference in the unit
// test.
function [7:0] div255;
 input [15:0] n;
 reg [15:0] t;
 begin t = n + {8'b0,n[15:8]} + 16'd1; div255 = t[15:8]; end
endfunction

function [7:0] mix;
 input [7:0] sv;
 input [7:0] dv;
 input [7:0] a;
 input [7:0] ia;
 reg [15:0] n;
 begin n = sv*a + dv*ia + 16'd127; mix = div255(n); end
endfunction

// Stage 1 registers: raw command/operands.
reg        s1_v;
reg        s1_last;
reg [1:0]  s1_op;
reg [31:0] s1_src, s1_dst, s1_solid, s1_key;
reg [7:0]  s1_ga;

// Stage 2 registers: alpha resolved, operands still needed by stage 3.
reg        s2_v;
reg        s2_last;
reg [1:0]  s2_op;
reg [31:0] s2_src, s2_dst, s2_solid, s2_key;
reg [7:0]  s2_ga, s2_a, s2_ia;

// Stage 3 registers: final pixel and write strobe decision.
reg        s3_v;
reg        s3_last;
reg [31:0] s3_pix;
reg        s3_wr;

wire advance = !s3_v || out_ready;
assign in_ready  = advance;
assign out_valid = s3_v;
assign out_last  = s3_last;
assign out_pixel = s3_pix;
assign out_write = s3_wr;

// Stage 1 -> 2: one multiply plus the exact /255 fold.
wire [7:0] a_c  = div255(s1_src[31:24] * s1_ga + 16'd127);
wire [7:0] ia_c = 8'd255 - a_c;

// Stage 2 -> 3: per-channel two-product blend.
wire [31:0] blend_c = {8'hff,
                       mix(s2_src[23:16], s2_dst[23:16], s2_a, s2_ia),
                       mix(s2_src[15:8],  s2_dst[15:8],  s2_a, s2_ia),
                       mix(s2_src[7:0],   s2_dst[7:0],   s2_a, s2_ia)};

always @(posedge clk) begin
 if(reset) begin
  s1_v<=1'b0; s1_last<=1'b0; s1_op<=2'd0; s1_src<=0; s1_dst<=0; s1_solid<=0; s1_key<=0; s1_ga<=8'd0;
  s2_v<=1'b0; s2_last<=1'b0; s2_op<=2'd0; s2_src<=0; s2_dst<=0; s2_solid<=0; s2_key<=0; s2_ga<=8'd0; s2_a<=8'd0; s2_ia<=8'd0;
  s3_v<=1'b0; s3_last<=1'b0; s3_pix<=32'b0; s3_wr<=1'b0;
 end else if(advance) begin
  s1_v<=in_valid; s1_last<=in_last; s1_op<=op; s1_src<=src_pixel; s1_dst<=dst_pixel;
  s1_solid<=solid_pixel; s1_key<=color_key; s1_ga<=global_alpha;

  s2_v<=s1_v; s2_last<=s1_last; s2_op<=s1_op; s2_src<=s1_src; s2_dst<=s1_dst;
  s2_solid<=s1_solid; s2_key<=s1_key; s2_ga<=s1_ga; s2_a<=a_c; s2_ia<=ia_c;

  s3_v<=s2_v; s3_last<=s2_last;
  case(s2_op)
   OP_SOLID: begin s3_pix<=s2_solid; s3_wr<=1'b1; end
   OP_COPY:  begin s3_pix<=s2_src;   s3_wr<=1'b1; end
   OP_KEY:   begin s3_pix<=s2_src;   s3_wr<=(s2_src!=s2_key); end
   OP_ALPHA: begin s3_pix<=blend_c;  s3_wr<=(s2_src[31:24]!=0) && (s2_ga!=0); end
   default:  begin s3_pix<=32'b0;    s3_wr<=1'b0; end
  endcase
 end
end
endmodule
