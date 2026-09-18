`timescale 1ns/1ps
module tb_target_pipeline;
parameter TILE_BUFFER=0;
reg clk=0,reset=1;
always #5 clk=~clk;
reg [31:0] e_araddr=32'h100000;
reg e_arvalid=0,e_rready=0;
wire e_arready,e_rvalid,e_rlast,s_arvalid,s_rready;
wire [31:0] e_rdata,s_araddr;
wire [7:0] s_arlen;
reg [127:0] s_rdata=0;
reg s_rvalid=0;
axi_render_target #(.TILE_BUFFER(TILE_BUFFER)) dut(
 .clk(clk),.reset(reset),.e_fill(1'b0),.e_fill_color(32'b0),
 .e_awaddr(32'b0),.e_awlen(8'b0),.e_awvalid(1'b0),
 .e_wdata(32'b0),.e_wstrb(4'b0),.e_wlast(1'b0),.e_wvalid(1'b0),.e_bready(1'b1),
 .e_araddr(e_araddr),.e_arlen(8'd3),.e_arvalid(e_arvalid),.e_arready(e_arready),
 .e_rdata(e_rdata),.e_rlast(e_rlast),.e_rvalid(e_rvalid),.e_rready(e_rready),
 .s_awready(1'b1),.s_wready(1'b1),.s_bresp(2'b0),.s_bvalid(1'b0),
 .s_araddr(s_araddr),.s_arlen(s_arlen),.s_arvalid(s_arvalid),.s_arready(1'b1),
 .s_rdata(s_rdata),.s_rresp(2'b0),.s_rlast(1'b1),.s_rvalid(s_rvalid),.s_rready(s_rready));
integer issued=0,i,j,waited,received=0;
always @(posedge clk)if(!reset&&s_arvalid)begin
 if(s_araddr!==32'h100000+issued*16||s_arlen!==0)$fatal(1,"wide AR order");
 issued<=issued+1;
end
always @(posedge clk)if(!reset&&e_rvalid&&e_rready)begin
 if(e_rdata!==received||e_rlast!==((received%4)==3))$fatal(1,"narrow data/order beat=%0d data=%h",received,e_rdata);
 received<=received+1;
end
initial begin
 repeat(3)@(negedge clk);reset=0;
 for(i=0;i<4;i=i+1)begin
  @(negedge clk);e_araddr=32'h100000+i*16;e_arvalid=1;waited=0;
  @(posedge clk);
  while(!e_arready)begin
   @(posedge clk);waited=waited+1;
   if(waited>16)$fatal(1,"target serializes reads: accepted=%0d",i);
  end
  @(negedge clk);e_arvalid=0;
 end
 repeat(4)@(negedge clk);
 if(issued!=4)$fatal(1,"wide AR not pipelined: %0d",issued);
 for(i=0;i<4;i=i+1)begin
  for(j=0;j<4;j=j+1)s_rdata[j*32+:32]=i*4+j;
  s_rvalid=1;
  @(posedge clk);while(!s_rready)@(posedge clk);
  @(negedge clk);s_rvalid=0;
 end
 e_rready=1;
 wait(received==16);repeat(4)@(negedge clk);
 if(!e_arready)$fatal(1,"contexts not retired");
 $display("PASS: production target bypass issues four reads before any data and preserves all lanes");$finish;
end
initial begin #20000;$fatal(1,"target timeout");end
endmodule
