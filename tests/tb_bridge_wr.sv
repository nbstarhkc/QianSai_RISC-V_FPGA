`timescale 1ns/1ps
// Focused test of axi_bridge_128's WRITE path under DDR write backpressure.
//
// Why this exists on its own: the full bridge testbench always accepted writes,
// so it could never catch the case where a sealed 16-byte word is still waiting to
// leave while the next engine beat arrives. Real DDR backpressures wready, and on
// the board that produced a thin vertical bar stuck to a sprite edge (one corrupted
// 16-byte word, at the same beat position in every row, only under load).
//
// The engine side is driven exactly like blit_dma does it: present one beat and
// hold it until the bridge accepts. The slave stalls wready pseudo-randomly and
// records every byte it is told to store; afterwards the stored image is compared
// against what the engine sent.
module tb_bridge_wr;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;

reg  [31:0] e_awaddr=0; reg [7:0] e_awlen=0; reg e_awvalid=0; wire e_awready;
reg  [31:0] e_wdata=0;  reg [3:0] e_wstrb=0; reg e_wlast=0; reg e_wvalid=0; wire e_wready;
wire [1:0]  e_bresp; wire e_bvalid; reg e_bready=1;
reg  [31:0] e_araddr=0; reg [7:0] e_arlen=0; reg e_arvalid=0; wire e_arready;
wire [31:0] e_rdata; wire [1:0] e_rresp; wire e_rlast; wire e_rvalid; reg e_rready=1;

wire [31:0] s_awaddr; wire [7:0] s_awlen; wire [2:0] s_awsize; wire s_awvalid; wire s_awready;
wire [127:0] s_wdata; wire [15:0] s_wstrb; wire s_wlast; wire s_wvalid; wire s_wready;
wire [1:0] s_bresp; wire s_bvalid; wire s_bready;
wire [31:0] s_araddr; wire [7:0] s_arlen; wire [2:0] s_arsize; wire s_arvalid; wire s_arready;
wire [127:0] s_rdata; wire [1:0] s_rresp; wire s_rlast; wire s_rvalid; wire s_rready;

axi_bridge_128 dut(.clk(clk),.reset(reset),
 .e_awaddr(e_awaddr),.e_awlen(e_awlen),.e_awvalid(e_awvalid),.e_awready(e_awready),
 .e_wdata(e_wdata),.e_wstrb(e_wstrb),.e_wlast(e_wlast),.e_wvalid(e_wvalid),.e_wready(e_wready),
 .e_bresp(e_bresp),.e_bvalid(e_bvalid),.e_bready(e_bready),
 .e_araddr(e_araddr),.e_arlen(e_arlen),.e_arvalid(e_arvalid),.e_arready(e_arready),
 .e_rdata(e_rdata),.e_rresp(e_rresp),.e_rlast(e_rlast),.e_rvalid(e_rvalid),.e_rready(e_rready),
 .s_awaddr(s_awaddr),.s_awlen(s_awlen),.s_awsize(s_awsize),.s_awvalid(s_awvalid),.s_awready(s_awready),
 .s_wdata(s_wdata),.s_wstrb(s_wstrb),.s_wlast(s_wlast),.s_wvalid(s_wvalid),.s_wready(s_wready),
 .s_bresp(s_bresp),.s_bvalid(s_bvalid),.s_bready(s_bready),
 .s_araddr(s_araddr),.s_arlen(s_arlen),.s_arsize(s_arsize),.s_arvalid(s_arvalid),.s_arready(s_arready),
 .s_rdata(s_rdata),.s_rresp(s_rresp),.s_rlast(s_rlast),.s_rvalid(s_rvalid),.s_rready(s_rready));

// ------------------------------------------------ slave with write backpressure
localparam DB=1<<16;
reg [7:0]  mem [0:DB-1];
reg [15:0] wstrb_bits [0:DB/16-1];      // which bytes were written in each word
reg [7:0]  wseed=8'h5a;
always @(posedge clk) wseed <= {wseed[6:0], wseed[7]^wseed[5]^wseed[3]};

reg        wact=0;
reg [31:0] waddr;
reg [7:0]  wlen, wcnt;
reg        wpend=0;
// stall the data channel often, and also stall AW randomly, to stress the FSM
wire aw_stall = wseed[0];
wire w_stall  = (wseed[2:1]!=2'b00);
assign s_awready = !wact && !aw_stall;
assign s_wready  = wact && !w_stall;

always @(posedge clk) begin
 if(reset) begin wact<=0; wcnt<=0; wpend<=0; end
 else begin
  if(wpend) wpend<=0;
  if(!wact && s_awvalid && s_awready) begin
   waddr<=s_awaddr; wlen<=s_awlen; wcnt<=0; wact<=1;
  end
  if(wact && s_wvalid && s_wready) begin
   for(integer b=0;b<16;b=b+1) begin
    if(s_wstrb[b]) begin
     mem[waddr+b] <= s_wdata[b*8 +: 8];
     wstrb_bits[waddr[15:4]][b] <= 1'b1;
    end
   end
   waddr<=waddr+32'd16;
   if(wcnt==wlen) begin wact<=0; wpend<=1; end
   else wcnt<=wcnt+1;
  end
 end
end
assign s_bvalid = wpend;
assign s_bresp  = 2'b00;

// ------------------------------------------------------------ engine-side driver
reg [31:0] SRC;
integer k;
reg [7:0] patt [0:255];        // the bytes the engine intends to write
integer off_k, len_k, i;
reg tron=0; reg [31:0] tc=0;
always @(posedge clk) if(tron) begin
 tc<=tc+1;
 if(tc<30) $display("  t=%0t wst=%0d awv=%b awr=%b awd=%b wv=%b wr=%b recv=%0d nbeats=%0d grp=%0d sent=%0d lane=%0d",
  $time,dut.wst,s_awvalid,s_awready,dut.w_awdone,s_wvalid,s_wready,dut.w_recv,dut.w_nbeats,dut.w_groups,dut.w_read_index,dut.w_lane);
end

task drive_write(input integer off, input integer n);
 begin
  SRC = 32'h00000100 + off;
  e_awaddr=SRC; e_awlen=n-1; e_wvalid=0;
  // AW: assert, let exactly one rising edge carry it (awready is high while the
  // bridge is idle), then drop. Do NOT poll awready afterwards - it goes low as
  // soon as the burst starts, so polling spins forever (that was a TB bug).
  @(negedge clk); e_awvalid=1;
  @(posedge clk);
  @(negedge clk); e_awvalid=0;

  for(k=0;k<n;k=k+1) begin
   e_wdata = {patt[k*4+3],patt[k*4+2],patt[k*4+1],patt[k*4+0]};
   e_wstrb = 4'hf; e_wlast=(k==n-1);
   // sample e_wready at the falling edge (setup), transfer on the next rising
   // edge, then withdraw. This is the standard master pattern and works whether
   // or not the bridge is currently presenting a word.
   @(negedge clk); e_wvalid=1;
   while(!e_wready) @(negedge clk);
   @(posedge clk);
   @(negedge clk); e_wvalid=0;
  end
  e_wlast=0;
  // wait for the bridge to return to idle (it does so after the write response)
  while(!e_awready) @(negedge clk);
 end
endtask


initial begin
 for(i=0;i<256;i=i+1) patt[i] = (i*37+11) & 8'hff;
 reset=1; repeat(4) @(posedge clk); reset=0; repeat(2) @(posedge clk);

 // sweep start offsets (every byte lane) and burst lengths
 for(off_k=0; off_k<16; off_k=off_k+4) begin
  for(len_k=1; len_k<=20; len_k=len_k+1) begin
   if(off_k==0&&len_k==1) tron=1;
   for(i=0;i<DB;i=i+1) mem[i]=8'h00;
   for(i=0;i<DB/16;i=i+1) wstrb_bits[i]=0;
      $display("case off=%0d len=%0d", off_k, len_k);
   drive_write(off_k, len_k);
      $display("  done");
   repeat(4) @(posedge clk);
   // every byte the engine sent must be present, and nothing else touched
   for(i=0;i<len_k*4;i=i+1) begin : chk
    integer a;
    a = 16'h0100 + off_k + i;
    if(mem[a] !== patt[i]) begin
     if(errors<15) $display("MISMATCH off=%0d len=%0d byte %0d at %04x got %02x want %02x",
                            off_k,len_k,i,a,mem[a],patt[i]);
     errors=errors+1;
    end
   end
   // bytes before the burst must be untouched
   for(i=0;i<off_k;i=i+1)
    if(mem[16'h0100+i]!==8'h00) begin
     if(errors<15) $display("UNDERRUN off=%0d len=%0d byte %0d = %02x",
                            off_k,len_k,i,mem[16'h0100+i]);
     errors=errors+1;
    end
  end
 end
 if(errors==0) $display("TB_BRIDGE_WR_PASS");
 else          $display("TB_BRIDGE_WR_FAIL errors=%0d",errors);
 $finish;
end
initial begin #2000000; $display("TB_BRIDGE_WR_TIMEOUT errors=%0d",errors); $finish; end
endmodule
