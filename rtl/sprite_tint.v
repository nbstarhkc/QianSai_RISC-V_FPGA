`ifndef SPRITE_TINT_V
`define SPRITE_TINT_V
`timescale 1ns/1ps
// SpriteRenderer/Flame multiplicative RGBA and Character/Enemy additive RGB.
// Three fixed stages, one result per clock; configuration held for the command.
module sprite_tint(
 input wire clk,reset,valid,input wire [31:0] pixel,tint,add,
 output reg out_valid,output reg [31:0] out_pixel
);
reg v1,v2;reg [31:0] p1,t1,a1,a2;
reg [15:0] ar,rr,gr,br;
function [7:0] div255;
 input [15:0] n;reg [15:0] t;
 begin t=n+{8'b0,n[15:8]}+1'b1;div255=t[15:8];end
endfunction
function [7:0] satadd;
 input [7:0] a,b;reg [8:0] sum;
 begin sum={1'b0,a}+{1'b0,b};satadd=sum[8]?8'hff:sum[7:0];end
endfunction
always @(posedge clk)begin
 if(reset)begin v1<=0;v2<=0;out_valid<=0;out_pixel<=0;p1<=0;t1<=0;a1<=0;a2<=0;ar<=0;rr<=0;gr<=0;br<=0;end
 else begin
  v1<=valid;p1<=pixel;t1<=tint;a1<=add;
  v2<=v1;ar<=p1[31:24]*((a1[31]&&a1[26:24]==3'd5)?8'hff:t1[31:24]);rr<=p1[23:16]*t1[23:16];
  gr<=p1[15:8]*t1[15:8];br<=p1[7:0]*t1[7:0];a2<=a1;
  out_valid<=v2;
  out_pixel<={div255(ar+(a2[31]?16'd127:16'd0)),satadd(div255(rr),a2[23:16]),satadd(div255(gr),a2[15:8]),satadd(div255(br),a2[7:0])};
 end
end
endmodule

`endif
