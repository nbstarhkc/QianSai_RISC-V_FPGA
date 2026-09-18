`timescale 1ns/1ps
// Verifies axi_bridge_128 against a slave that models the REAL SoC behaviour:
// the 128-bit port ignores awsize/arsize and advances the address by 16 bytes
// per beat. That is the behaviour the board exposed (the engine's 4-byte beats
// landed only on every fourth word). The bridge must turn consecutive 32-bit
// engine beats into full-width 16-byte beats, and unpack incoming 16-byte beats
// back into the addressed 32-bit lanes - including bursts that start and end
// mid-word.
module tb_bridge;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;

reg  [31:0] e_awaddr=0; reg [7:0] e_awlen=0; reg e_awvalid=0;
wire e_awready;
reg  [31:0] e_wdata=0; reg [3:0] e_wstrb=0; reg e_wlast=0; reg e_wvalid=0;
wire e_wready;
wire [1:0] e_bresp; wire e_bvalid; reg e_bready=1;
reg  [31:0] e_araddr=0; reg [7:0] e_arlen=0; reg e_arvalid=0;
wire e_arready;
wire [31:0] e_rdata; wire [1:0] e_rresp; wire e_rlast; wire e_rvalid; reg e_rready=0;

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

// ---- slave: 64 KiB backing store, address += 16 per beat regardless of size ----
localparam NB=65536;
reg [7:0] mem[0:NB-1];
reg [7:0] wrb[0:NB-1];
function [15:0] widx(input [31:0] a); widx=a[15:0]; endfunction

reg [31:0] aw_a, ar_a;
reg [7:0] aw_n, ar_n, aw_c, ar_c;
reg wact=0;
always @(posedge clk) begin
 if(reset) begin wact<=0;aw_c<=0;ar_c<=0; end
 else begin
  if(s_awvalid && s_awready) begin aw_a<=s_awaddr; aw_n<=s_awlen; aw_c<=0; wact<=1; end
  if(wact && s_wvalid && s_wready) begin
   // store 16 bytes, honouring the strobe, at aw_a (advances 16/beat)
   for(integer b=0;b<16;b=b+1) if(s_wstrb[b]) mem[widx(aw_a)+b]<=s_wdata[b*8 +: 8];
   aw_a<=aw_a+16;
   if(aw_c==aw_n) wact<=0; else aw_c<=aw_c+1;
  end
 end
end
// read side: simple, one outstanding, address += 16 per beat
reg r_act=0;
reg [127:0] r_word;
reg r_v=0;
always @(posedge clk) begin
 if(reset) begin r_act<=0; r_v<=0; end
 else begin
  if(!r_act) begin
   if(s_arvalid && s_arready) begin ar_a<=s_araddr; ar_n<=s_arlen; ar_c<=0; r_act<=1; end
  end else begin
   if(!r_v) begin
    r_word <= {mem[widx(ar_a)+15],mem[widx(ar_a)+14],mem[widx(ar_a)+13],mem[widx(ar_a)+12],
               mem[widx(ar_a)+11],mem[widx(ar_a)+10],mem[widx(ar_a)+9],mem[widx(ar_a)+8],
               mem[widx(ar_a)+7],mem[widx(ar_a)+6],mem[widx(ar_a)+5],mem[widx(ar_a)+4],
               mem[widx(ar_a)+3],mem[widx(ar_a)+2],mem[widx(ar_a)+1],mem[widx(ar_a)]};
    r_v<=1;
   end else if(s_rready) begin
    r_v<=0; ar_a<=ar_a+16;
    if(ar_c==ar_n) r_act<=0; else ar_c<=ar_c+1;
   end
  end
 end
end
// Real DDR backpressures the write data channel. The original test never did,
// which hid a bridge bug that destroyed an assembled 16-byte word whenever the
// next engine beat arrived while the sealed word was still waiting to leave.
reg [7:0] wseed=8'h3c;
always @(posedge clk) wseed <= {wseed[6:0], wseed[7]^wseed[5]^wseed[2]};
assign s_awready = !wact;
assign s_wready  = wact && (wseed[1:0]!=2'b00);   // ~25% stall
assign s_bresp   = 2'b00;
assign s_arready = !r_act;
assign s_rvalid  = r_v;
assign s_rdata   = r_word;
assign s_rlast   = (r_v && ar_c==ar_n);
assign s_rresp   = 2'b00;

// write response: pulse bvalid for one cycle when a write burst drains
reg wact_d=0; reg bv=0;
always @(posedge clk) begin
 wact_d<=wact;
 if(wact_d && !wact) bv<=1; else if(s_bready) bv<=0;
end
assign s_bvalid = bv;
// ---- drive one engine write burst then one read burst, at a chosen misalign ----
integer i, base_off, nbeats;
integer off_k, len_k;
reg [31:0] BASE, SRC;   // SRC = pattern base in the backing store
task run_write(input integer off, input integer n);
 begin
  BASE = 32'h00000100 + off;
  // AW: drive on the falling edge, hold until an edge accepts it
  @(negedge clk); e_awaddr=BASE; e_awlen=n-1; e_awvalid=1;
  @(posedge clk);
  while(!e_awready) @(posedge clk);
  @(negedge clk); e_awvalid=0;

  // W: one beat at a time, each presented for exactly one transfer
  for(i=0;i<n;i=i+1) begin
   @(negedge clk); e_wdata = 32'ha0000000 + i; e_wstrb = 4'hf; e_wlast=(i==n-1); e_wvalid=1;
   @(posedge clk);
   while(!e_wready) @(posedge clk);   // holds e_wvalid across the accepting edge
   @(negedge clk); e_wvalid=0;
  end
  e_wlast=0;
  // wait for the bridge (and its B handshake) to return to idle
  @(posedge clk);
  while(!e_awready) @(posedge clk);
 end
endtask

initial begin
 for(i=0;i<NB;i=i+1) mem[i]=8'h00;
 reset=1; repeat(4) @(posedge clk); reset=0; repeat(2) @(posedge clk);
 // sweep start offsets (all four byte lanes) x burst lengths, including 1 and
 // lengths that end mid-word, which is where the partial strobes matter
 for(off_k=0; off_k<16; off_k=off_k+4) begin
  for(len_k=1; len_k<=17; len_k=len_k+1) begin
   // fresh pattern store per case
   for(i=0;i<NB;i=i+1) mem[i]=8'h00;
   run_write(off_k, len_k);
   repeat(24) @(posedge clk);
   // verify the slave actually stored what the engine sent, byte for byte
   for(i=0;i<len_k;i=i+1) begin : wchk
    integer bi; integer wa; reg [31:0] word; reg [7:0] want;
    word = 32'ha0000000 + i;
    for(bi=0;bi<4;bi=bi+1) begin
     wa=16'h0100+off_k+i*4+bi;
     want = word[bi*8 +: 8];
     if(mem[wa]!==want) begin
      if(errors<12) $display("WSTORE off=%0d len=%0d beat=%0d byte=%0d got %02x want %02x",
        off_k,len_k,i,bi,mem[wa],want);
      errors=errors+1;
     end
    end
   end
   // AR: assert, carry it on one rising edge (arready is high while idle), drop.
   @(negedge clk); e_araddr=32'h00000100+off_k; e_arlen=len_k-1; e_arvalid=1;
   @(posedge clk);
   while(!e_arready)@(posedge clk);
   @(negedge clk); e_arvalid=0;
   for(i=0;i<len_k;i=i+1) begin
    @(negedge clk); e_rready=1;
    while(!e_rvalid) @(negedge clk);
    @(posedge clk);
    if(e_rdata !== (32'ha0000000+i)) begin
     $display("MISMATCH off=%0d len=%0d beat %0d got %08x want %08x",
              off_k, len_k, i, e_rdata, 32'ha0000000+i);
     errors=errors+1;
    end
   end
   @(negedge clk); e_rready=0;
   repeat(4) @(posedge clk);
  end
 end
 if(errors==0) $display("TB_BRIDGE_PASS");
 else $display("TB_BRIDGE_FAIL errors=%0d",errors);
 $finish;
end

initial begin #200000; $display("TB_BRIDGE_TIMEOUT"); $finish; end
endmodule
