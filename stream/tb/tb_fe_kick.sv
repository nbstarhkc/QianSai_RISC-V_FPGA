// tb_fe_kick.sv — 最小台：只验 sprite_batch 的 fe 喂弹协议。
// 16 字 = 4 颗 sprite 连发（slot 0,1,2,3 循环），fe_kick 与第16字同拍——
// 复现队列 Q_SPFEED 的注册时序（index==16 时 fe_we/fe_kick 同时有效）。
// 检查 n_run 是否=4、是否产出 4 条描述符。
`timescale 1ns/1ps
module tb_fe_kick;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;
reg [7:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] prdata; wire pready, pslverr;
wire sb_stb_we; wire [5:0] sb_stb_idx; wire [31:0] sb_stb_data;
wire busy;
reg fe_we=0; reg [1:0] fe_slot=0; reg [31:0] fe_data=0; reg fe_kick=0;
integer n_out=0, n_run_at_kick=0, kicked=0;
sprite_batch #(.NSPR(16),.NCELL(32)) dut(
 .clk(clk), .reset(reset),
 .paddr(paddr), .psel(psel), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata), .pready(pready), .pslverr(pslverr),
 .sb_stb_we(sb_stb_we), .sb_stb_idx(sb_stb_idx), .sb_stb_data(sb_stb_data),
 .sb_go(1'b1),
 .fe_we(fe_we), .fe_slot(fe_slot), .fe_data(fe_data), .fe_kick(fe_kick),
 .busy(busy),
 .sp_push(1'b0), .sp_sx(32'd0), .sp_sy(32'd0), .sp_sc(32'd0), .sp_inv(32'd0),
 .sp_ang(10'd0), .sp_cell(5'd0), .sp_alpha(8'd0), .sp_ready()
);
always @(posedge clk) begin
 if(!reset) begin
  if(sb_stb_we && sb_stb_idx==6'd0) n_out=n_out+1;
  if(fe_kick) begin kicked=kicked+1; n_run_at_kick=dut.n_spr; end
 end
end
task wr(input [7:0] a, input [31:0] d);
begin
 @(negedge clk); paddr=a; pwdata=d; pwrite=1; psel=1; penable=0;
 @(negedge clk); penable=1; wait(pready===1'b1);
 @(negedge clk); psel=0; penable=0; pwrite=0;
end
endtask
integer k;
initial begin
 reset=1; repeat(20) @(posedge clk); reset=0; repeat(5) @(posedge clk);
 wr(8'h10, 32'd0);
 wr(8'h14, 32'h00361000);
 wr(8'h18, {16'd16,16'd16});
 wr(8'h1c, 32'd0);
 // 16 字连发：每字 1 拍，slot=(w&3)；第16字（slot3 第4颗）同拍 fe_kick
 for(k=0;k<16;k=k+1) begin
  @(negedge clk);
  fe_we=1; fe_slot=k[1:0]; fe_kick=(k==15);
  case(k[1:0])
  2'd0: fe_data={16'd200, 16'(100+k*8)};
  2'd1: fe_data=32'd65536;
  2'd2: fe_data=32'd65536;
  2'd3: fe_data=(32'd255<<15)|(32'd0<<10)|32'd128;
  endcase
 end
 @(negedge clk); fe_we=0; fe_kick=0;
 repeat(2000) @(posedge clk);
 $display("FEK n_spr_at_kick=%0d kicked=%0d n_out=%0d busy=%0d n_run=%0d",
   n_run_at_kick, kicked, n_out, busy, dut.n_run);
 if(dut.n_run!=4) begin
  $display("TB_FE_KICK FAIL: n_run = %0d (expected 4 — fe_kick/fe_we coincidence must not drop the last sprite)", dut.n_run);
  errors=errors+1;
 end
 if(n_out!=4) begin
  $display("TB_FE_KICK FAIL: descriptors emitted=%0d (expected 4)", n_out);
  errors=errors+1;
 end
 if(errors==0) $display("TB_FE_KICK PASS");
 $finish;
end
endmodule
