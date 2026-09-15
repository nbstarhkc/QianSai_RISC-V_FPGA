// pixel_operator v2: three-stage ARGB8888 operator with the full 2D blend set.
//
// v1 semantics (unchanged): solid / copy / color-key / src-over blend, where the
// blend factor is per-pixel src alpha times the command's global alpha.
// v2 adds the two blend modes rRootage's glow rendering needs (and any 2D game
// using the SDL/GL blend model):
//   ADD (op 4): out = min(255, src*a/255 + dst)      [GL_SRC_ALPHA, GL_ONE]
//   MOD (op 5): out = src*dst/255                    [GL_DST_COLOR, GL_ZERO]
//   MAX (op 6): out = max(dst, src*a/255)            lighten blending: overlapping
//               glows stay at the brighter of the two instead of summing to white
// The multiply levels stay split across pipeline stages so the Titanium DSP
// interface registers (P/O) can be used; a single global advance signal shifts
// every stage so one downstream stall holds coordinates and data together.
module pixel_operator_v2(
 input  wire        clk,
 input  wire        reset,
 input  wire        in_valid,
 output wire        in_ready,
 input  wire        in_last,
 input  wire [2:0]  op,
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
localparam OP_SOLID=3'd0, OP_COPY=3'd1, OP_KEY=3'd2, OP_ALPHA=3'd3,
           OP_ADD=3'd4,   OP_MOD=3'd5,   OP_MAX=3'd6;

// Exact floor(n/255) for 0<=n<=65535 using shifts (identical to v1; the
// divider form did not close timing at 100 MHz).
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

// Additive: the rounded src contribution then a saturating add of dst.
// src*a <= 65025 so the div255 input always fits 16 bits; the sum needs clamping.
function [7:0] mix_add;
 input [7:0] sv;
 input [7:0] dv;
 input [7:0] a;
 reg [15:0] t; reg [8:0] sum;
 begin t = sv*a + 16'd127; sum = {1'b0,div255(t)} + {8'b0,dv}; mix_add = sum[8] ? 8'hff : sum[7:0]; end
endfunction

// Lighten/max: the rounded src contribution is saturated AT dst instead of summed
// onto it, so overlapping glows cannot blow out to white (dst + src*a hits 255 as
// soon as a few sprites overlap). Same src term as ADD, then a compare.
function [7:0] mix_max;
 input [7:0] sv;
 input [7:0] dv;
 input [7:0] a;
 reg [15:0] t;
 reg [7:0]  c;
 begin t = sv*a + 16'd127; c = div255(t); mix_max = (c > dv) ? c : dv; end
endfunction

// Modulate: per-channel src*dst, no alpha factors.
function [7:0] mix_mod;
 input [7:0] sv;
 input [7:0] dv;
 reg [15:0] n;
 begin n = sv*dv + 16'd127; mix_mod = div255(n); end
endfunction

// Stage 1 registers: raw command/operands.
reg        s1_v;
reg        s1_last;
reg [2:0]  s1_op;
reg [31:0] s1_src, s1_dst, s1_solid, s1_key;
reg [7:0]  s1_ga;

// Stage 2 registers: alpha resolved, operands still needed by stage 3.
reg        s2_v;
reg        s2_last;
reg [2:0]  s2_op;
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

// Stage 1 -> 2: one multiply plus the exact /255 fold. Shared by ALPHA and ADD.
wire [7:0] a_c  = div255(s1_src[31:24] * s1_ga + 16'd127);
wire [7:0] ia_c = 8'd255 - a_c;

// Stage 2 -> 3: per-channel products. Three ops share the same two products
// per channel, so synthesizer can reuse them across the mux.
wire [31:0] blend_c = {8'hff,
                       mix(s2_src[23:16], s2_dst[23:16], s2_a, s2_ia),
                       mix(s2_src[15:8],  s2_dst[15:8],  s2_a, s2_ia),
                       mix(s2_src[7:0],   s2_dst[7:0],   s2_a, s2_ia)};
wire [31:0] add_c = {8'hff,
                     mix_add(s2_src[23:16], s2_dst[23:16], s2_a),
                     mix_add(s2_src[15:8],  s2_dst[15:8],  s2_a),
                     mix_add(s2_src[7:0],   s2_dst[7:0],   s2_a)};
wire [31:0] max_c = {8'hff,
                     mix_max(s2_src[23:16], s2_dst[23:16], s2_a),
                     mix_max(s2_src[15:8],  s2_dst[15:8],  s2_a),
                     mix_max(s2_src[7:0],   s2_dst[7:0],   s2_a)};
wire [31:0] mod_c = {8'hff,
                     mix_mod(s2_src[23:16], s2_dst[23:16]),
                     mix_mod(s2_src[15:8],  s2_dst[15:8]),
                     mix_mod(s2_src[7:0],   s2_dst[7:0])};

always @(posedge clk) begin
 if(reset) begin
  s1_v<=1'b0; s1_last<=1'b0; s1_op<=3'd0; s1_src<=0; s1_dst<=0; s1_solid<=0; s1_key<=0; s1_ga<=8'd0;
  s2_v<=1'b0; s2_last<=1'b0; s2_op<=3'd0; s2_src<=0; s2_dst<=0; s2_solid<=0; s2_key<=0; s2_ga<=8'd0; s2_a<=8'd0; s2_ia<=8'd0;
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
   // Additive with a==0 contributes nothing: skip the write (and the dst read
   // is wasted only for that pixel, same trade-off as OP_ALPHA).
   OP_ADD:   begin s3_pix<=add_c;    s3_wr<=(s2_a!=0); end
   // Modulate writes gate on src alpha so soft sprites stamp only where drawn.
   OP_MOD:   begin s3_pix<=mod_c;    s3_wr<=(s2_src[31:24]!=0); end
   // Lighten/max for bullet barrages: write gate matches ADD (contribution != 0).
   OP_MAX:   begin s3_pix<=max_c;    s3_wr<=(s2_a!=0); end
   default:  begin s3_pix<=32'b0;    s3_wr<=1'b0; end
  endcase
 end
end
endmodule
