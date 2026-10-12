`ifndef PIXEL_OPERATOR_V
`define PIXEL_OPERATOR_V
`timescale 1ns/1ps
// Three-stage ARGB8888 pixel operator used by blit_dma, carrying main's exact
// per-pixel semantics:
//   op 0 solid fill -> out = solid_pixel, always written
//   op 1 block copy -> out = src_pixel, write suppressed on key hit
//   op 2 alpha blend -> out = floor((fg*a + bg*(255-a))/255), bit-exact with the
//       old inline blend_px (the a==0 / a==255 shortcuts emerge from the
//       arithmetic), write suppressed on key hit
// Keying compares the low 24 bits only and is optional per blit; because the
// decision rides through the pipeline with the pixel, keying and blending stay
// combinable in one operation.
//
// The multiplies sit between stage registers so synthesis maps them onto the
// Titanium DSP input registers instead of a long combinational m_wdata path.
// One global advance signal shifts all three stages, so a downstream stall
// holds the whole line and pixels never separate from their in_last tag.
module pixel_operator(
 input  wire        clk,
 input  wire        reset,
 input  wire        in_valid,
 input  wire        in_last,
 input  wire [2:0]  op,           // 0 solid, 1 copy, 2 floor blend; 3 rounded blend, 4 add, 5 mod, 6 max
 input  wire        key_en,
 input  wire        alpha_key, // affine copy suppresses alpha-zero samples
 input  wire [31:0] src_pixel,
 input  wire [31:0] dst_pixel,
 input  wire [31:0] solid_pixel,
 input  wire [31:0] key_color,
 output wire        in_ready,
 output wire        out_valid,
 output wire        out_last,
 output wire [31:0] out_pixel,
 output wire        out_write,
 input  wire        out_ready
);
localparam OP_SOLID=2'd0, OP_COPY=2'd1, OP_BLEND=2'd2;

// floor(n/255) exactly, for every n this unit can produce (n<=65025):
// n + floor(n/256) + 1 always lands in the upper byte.
function [7:0] div255;
 input [15:0] n;
 reg [15:0] t;
 begin t = n + {8'b0,n[15:8]} + 16'd1; div255 = t[15:8]; end
endfunction

// stage 1: raw command and operands
reg        s1_v, s1_last, s1_key, s1_alpha_key;
reg [2:0]  s1_op;
reg [31:0] s1_src, s1_dst, s1_solid;
// stage 2: registered products, key decision, pass-through operands
reg        s2_v, s2_last, s2_keyhit;
reg [2:0]  s2_op;
reg [31:0] s2_src, s2_solid, s2_dst;
reg [15:0] s2_pr, s2_pg, s2_pb;   // fg channel * a
reg [15:0] s2_qr, s2_qg, s2_qb;   // bg channel * (255-a)
// stage 3: final pixel and write strobe
reg        s3_v, s3_last, s3_wr;
reg [31:0] s3_pix;

wire advance = !s3_v || out_ready;
assign in_ready  = advance;
assign out_valid = s3_v;
assign out_last  = s3_last;
assign out_pixel = s3_pix;
assign out_write = s3_wr;

// stage 1 -> 2: the six 8x8 products plus the key decision
wire [7:0]  a1    = s1_op==3'd5 ? s1_dst[23:16] : s1_src[31:24];
wire [7:0]  ia1   = 8'hff - a1;
wire [15:0] pr1   = s1_src[23:16] * a1;
wire [15:0] pg1   = s1_src[15:8]  * (s1_op==3'd5 ? s1_dst[15:8] : a1);
wire [15:0] pb1   = s1_src[7:0]   * (s1_op==3'd5 ? s1_dst[7:0] : a1);
wire [15:0] qr1   = s1_dst[23:16] * ia1;
wire [15:0] qg1   = s1_dst[15:8]  * ia1;
wire [15:0] qb1   = s1_dst[7:0]   * ia1;
wire        hit1  = (s1_key && (s1_op != OP_SOLID) && (s1_src[23:0] == key_color[23:0])) || (s1_alpha_key && s1_src[31:24]==0);

// stage 2 -> 3: per-channel combine with main's rounding
wire [15:0] rounding = s2_op>=3 ? 16'd127 : 16'd0;
wire [15:0] sr      = s2_pr + s2_qr + rounding;
wire [15:0] sg      = s2_pg + s2_qg + rounding;
wire [15:0] sb      = s2_pb + s2_qb + rounding;
wire [31:0] blend3  = {8'hff, div255(sr), div255(sg), div255(sb)};
wire [7:0] mr=div255(s2_pr+rounding), mg=div255(s2_pg+rounding), mb=div255(s2_pb+rounding);
wire [8:0] ar={1'b0,mr}+{1'b0,s2_dst[23:16]}, ag={1'b0,mg}+{1'b0,s2_dst[15:8]}, ab={1'b0,mb}+{1'b0,s2_dst[7:0]};
wire [31:0] add3={8'hff, ar[8]?8'hff:ar[7:0], ag[8]?8'hff:ag[7:0], ab[8]?8'hff:ab[7:0]};
wire [31:0] max3={8'hff, mr>s2_dst[23:16]?mr:s2_dst[23:16], mg>s2_dst[15:8]?mg:s2_dst[15:8], mb>s2_dst[7:0]?mb:s2_dst[7:0]};

always @(posedge clk) begin
 if(reset) begin
  s1_alpha_key<=0; s1_v<=1'b0; s1_last<=1'b0; s1_key<=1'b0; s1_op<=2'd0; s1_src<=0; s1_dst<=0; s1_solid<=0;
  s2_v<=1'b0; s2_last<=1'b0; s2_keyhit<=1'b0; s2_op<=2'd0; s2_src<=0; s2_solid<=0;
  s2_dst<=0; s2_pr<=0; s2_pg<=0; s2_pb<=0; s2_qr<=0; s2_qg<=0; s2_qb<=0;
  s3_v<=1'b0; s3_last<=1'b0; s3_wr<=1'b0; s3_pix<=0;
 end else if(advance) begin
  s1_alpha_key<=alpha_key; s1_v<=in_valid; s1_last<=in_last; s1_key<=key_en; s1_op<=op;
  s1_src<=src_pixel; s1_dst<=dst_pixel; s1_solid<=solid_pixel;

  s2_v<=s1_v; s2_last<=s1_last; s2_keyhit<=hit1; s2_op<=s1_op;
  s2_src<=s1_src; s2_solid<=s1_solid; s2_dst<=s1_dst;
  s2_pr<=pr1; s2_pg<=pg1; s2_pb<=pb1; s2_qr<=qr1; s2_qg<=qg1; s2_qb<=qb1;

  s3_v<=s2_v; s3_last<=s2_last;
  case(s2_op)
   OP_SOLID: begin s3_pix<=s2_solid;  s3_wr<=1'b1;      end
   OP_COPY:  begin s3_pix<=s2_src;    s3_wr<=!s2_keyhit; end
   3'd4: begin s3_pix<=add3; s3_wr<=!s2_keyhit; end
   3'd5: begin s3_pix<={8'hff,mr,mg,mb}; s3_wr<=!s2_keyhit; end
   3'd6: begin s3_pix<=max3; s3_wr<=!s2_keyhit; end
   default:  begin s3_pix<=blend3;    s3_wr<=!s2_keyhit; end
  endcase
 end
end
endmodule
`endif
