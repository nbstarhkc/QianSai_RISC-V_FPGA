// pixel_pair.v — 同拍 2 像素（even/odd），与 pixel_operator 逐位相同
// 仅 stream/：双 lane 并行，写通路 2px/clock 的算子侧。
`timescale 1ns/1ps
module pixel_pair(
 input  wire        clk,
 input  wire        reset,
 input  wire        in_valid,
 input  wire        in_last0,
 input  wire        in_last1,
 input  wire        en1,          // 0 = 仅低半像素（块尾奇数）
 input  wire [2:0]  op,
 input  wire        key_en,
 input  wire        alpha_key,
 input  wire [31:0] src0, dst0, src1, dst1,
 input  wire [31:0] solid_pixel,
 input  wire [31:0] key_color,
 output wire        in_ready,
 output wire        out_valid,
 output wire        out_last,     // 最后一个有效像素的 last
 output wire [63:0] out_pixel,    // {pix1,pix0}
 output wire [7:0]  out_write,    // {wr1,wr0} 各 4 bit 字节选通语义外的 valid
 output wire        out_en1,
 input  wire        out_ready
);
wire rdy0,rdy1;
wire v0,v1,w0,w1,l0,l1;
wire [31:0] p0,p1;
// Shared advance so the two lanes stay lock-step even when en1=0 on an odd tail.
wire adv = (!v0 && !v1) || out_ready;
pixel_operator u0(
 .clk(clk),.reset(reset),
 .in_valid(in_valid),.in_last(in_last0),.op(op),.key_en(key_en),.alpha_key(alpha_key),
 .src_pixel(src0),.dst_pixel(dst0),.solid_pixel(solid_pixel),.key_color(key_color),
 .in_ready(rdy0),
 .out_valid(v0),.out_last(l0),.out_pixel(p0),.out_write(w0),.out_ready(adv)
);
pixel_operator u1(
 .clk(clk),.reset(reset),
 .in_valid(in_valid&&en1),.in_last(in_last1),.op(op),.key_en(key_en),.alpha_key(alpha_key),
 .src_pixel(src1),.dst_pixel(dst1),.solid_pixel(solid_pixel),.key_color(key_color),
 .in_ready(rdy1),
 .out_valid(v1),.out_last(l1),.out_pixel(p1),.out_write(w1),.out_ready(adv)
);
// out_write encoding for axi_bridge_w2:
//   [3:0] pixel0 byte enables, [7:4] pixel1 enables or pair tag 4'h8.
//   4'h8 marks a 2px beat whose upper pixel is write-suppressed (key hit),
//   so the bridge still advances two pixels without writing pixel1.
wire p0_wr = v0 && w0;
wire p1_wr = v1 && w1;
wire [3:0] hi_be = !v1 ? 4'h0 : (p1_wr ? 4'hf : 4'h8);
assign in_ready=rdy0&&rdy1;
assign out_valid=v0;
assign out_en1=v1;
// last tag must follow the OUTPUT beat's lane mask (v1), not the live issue en1.
assign out_last=v1 ? l1 : l0;
assign out_pixel={p1,p0};
assign out_write={hi_be, p0_wr ? 4'hf : 4'h0};
endmodule
