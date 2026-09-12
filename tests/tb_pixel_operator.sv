`timescale 1ns/1ps
// Directed tests plus a randomized sweep that compares the operator's
// shift-based /255 against an independent arithmetic /255 reference.
module tb_pixel_operator;
 reg clk=0, reset=1, in_valid=0, out_ready=1;
 always #5 clk=~clk;
 reg [1:0] op; reg [31:0] src,dst,solid,key; reg [7:0] alpha; reg in_last=0;
 wire in_ready,out_valid,out_write,out_last; wire [31:0] out_pixel;
 pixel_operator dut(.clk(clk),.reset(reset),.in_valid(in_valid),.in_ready(in_ready),.in_last(in_last),.op(op),.src_pixel(src),.dst_pixel(dst),.solid_pixel(solid),.color_key(key),.global_alpha(alpha),.out_valid(out_valid),.out_ready(out_ready),.out_last(out_last),.out_pixel(out_pixel),.out_write(out_write));
 task automatic send(input [1:0] o,input [31:0] s,input [31:0] d,input [31:0] so,input [31:0] k,input [7:0] a);
  begin @(negedge clk); op=o;src=s;dst=d;solid=so;key=k;alpha=a;in_valid=1; wait(in_ready); @(negedge clk); in_valid=0; wait(out_valid); end
 endtask
 function [31:0] ref_blend(input [31:0] s, input [31:0] d, input [7:0] ga);
  reg [15:0] a, ia; reg [23:0] r,g,b;
  begin
   a=(s[31:24]*ga+16'd127)/16'd255; ia=16'd255-a;
   r=(s[23:16]*a+d[23:16]*ia+16'd127)/16'd255;
   g=(s[15:8] *a+d[15:8] *ia+16'd127)/16'd255;
   b=(s[7:0]  *a+d[7:0]  *ia+16'd127)/16'd255;
   ref_blend={8'hff,r[7:0],g[7:0],b[7:0]};
  end
 endfunction
 integer i; reg [31:0] rs, rd, refv; reg [7:0] rga;
 initial begin
  #20; reset=0;
  send(0,0,0,32'hff112233,0,255); #1;
  if(!out_write || out_pixel!==32'hff112233) $fatal(1,"solid");
  send(2,32'h00123456,32'hff000000,0,32'h00123456,255); #1;
  if(out_write) $fatal(1,"key transparent");
  send(2,32'hff123456,0,0,32'h00123456,255); #1;
  if(!out_write || out_pixel!==32'hff123456) $fatal(1,"key opaque");
  send(3,32'h80ff0000,32'hff0000ff,0,0,255); #1;
  if(!out_write || out_pixel!==ref_blend(32'h80ff0000,32'hff0000ff,255)) $fatal(1,"alpha blend %h",out_pixel);

  // in_last must travel with the pixel through the three pipeline stages.
  @(negedge clk); op=0; src=0; dst=0; solid=32'hff010203; key=0; alpha=255; in_last=1; in_valid=1;
  wait(in_ready); @(negedge clk); in_valid=0; in_last=0; wait(out_valid); #1;
  if(!out_last || out_pixel!==32'hff010203) $fatal(1,"in_last/out_last propagation");

  // Randomized sweep: 4000 alpha cases against the arithmetic /255 reference.
  for(i=0;i<4000;i=i+1) begin
   rs=$random; rd=$random; rga=$random;
   send(3, rs, rd, 0, 0, rga); #1;
   refv=ref_blend(rs,rd,rga);
   if(out_pixel!==refv) $fatal(1,"alpha sweep %0d ga=%0d s=%h d=%h: got %h want %h",i,rga,rs,rd,out_pixel,refv);
  end
  $display("PASS: solid, color-key transparency, ARGB alpha operator, and 4000 randomized alpha cases vs arithmetic /255 reference");
  $finish;
 end
 initial begin #2000000;$fatal(1,"simulation timeout");end
endmodule
