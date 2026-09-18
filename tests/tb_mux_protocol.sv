`timescale 1ns/1ps
module tb_mux_protocol;
reg clk=0,reset=1;
always #5 clk=~clk;
reg [31:0] a_addr=32'h1000,b_addr=32'h2000;
reg a_valid=0,b_valid=0,m_ready=0;
wire a_ready,b_ready,m_valid;
wire [31:0] m_addr;
wire [7:0] m_len;
wire [2:0] m_size;
axi_read_mux dut(
 .clk(clk),.reset(reset),
 .a_addr(a_addr),.a_len(8'd3),.a_size(3'd4),.a_valid(a_valid),.a_ready(a_ready),.a_rready(1'b1),
 .b_addr(b_addr),.b_len(8'd7),.b_size(3'd4),.b_valid(b_valid),.b_ready(b_ready),.b_rready(1'b1),
 .c_addr(32'b0),.c_len(8'b0),.c_size(3'd4),.c_valid(1'b0),.c_rready(1'b1),
 .m_addr(m_addr),.m_len(m_len),.m_size(m_size),.m_valid(m_valid),.m_ready(m_ready),
 .m_data(128'b0),.m_resp(2'b0),.m_last(1'b0),.m_rvalid(1'b0));
reg stalled=0;
reg [42:0] payload;
always @(posedge clk)begin
 if(!reset)begin
  if(stalled&&(!m_valid||{m_addr,m_len,m_size}!==payload))
   $fatal(1,"AR changed while stalled: got=%h expected=%h",{m_addr,m_len,m_size},payload);
  stalled<=m_valid&&!m_ready;payload<={m_addr,m_len,m_size};
 end
end
always @(negedge clk)begin
 if(a_ready)a_valid<=0;
 if(b_ready)b_valid<=0;
end
initial begin
 repeat(3)@(negedge clk);reset=0;
 @(negedge clk);a_valid=1;
 repeat(4)@(negedge clk);b_valid=1;
 repeat(5)@(negedge clk);m_ready=1;
 repeat(8)@(negedge clk);
 $display("PASS: mux retains stalled AR despite higher-priority arrival");$finish;
end
endmodule
