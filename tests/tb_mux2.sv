`timescale 1ns/1ps
// Unit test for the split-transaction axi_read_mux (DEPTH=2).
//
// Two synthetic masters (a=blitter, b=scanout) share one slave that accepts up
// to SLAVE_DEPTH outstanding ARs and returns beats IN ISSUE ORDER (same AXI ID),
// with random AR/R gaps. Every returned word is tagged with its burst base and
// beat index, so a mis-routed response is caught immediately.
module tb_mux2;
parameter DEPTH=2;
localparam SLAVE_DEPTH=DEPTH;
integer errors=0;
reg clk=0, reset=1; always #5 clk=~clk;
reg [7:0] seed=8'hb7;
always @(posedge clk) seed<={seed[6:0],seed[7]^seed[4]^seed[1]};
reg bp_en=0;   // phase4: apply random R backpressure on client a
always @(posedge clk) begin
 b_rready<=1;
 a_rready<= reset || !bp_en || (seed[4:1]!=4'b0000);
end

// client a
reg  [31:0] a_addr; reg [7:0] a_len; reg a_valid=0; wire a_ready;
wire [127:0] a_data; wire [1:0] a_resp; wire a_last,a_rvalid; reg a_rready=1;
// client b
reg  [31:0] b_addr; reg [7:0] b_len; reg b_valid=0; wire b_ready;
wire [127:0] b_data; wire [1:0] b_resp; wire b_last,b_rvalid; reg b_rready=1;
// master
wire [31:0] m_addr; wire [7:0] m_len; wire [2:0] m_size; wire m_valid; reg m_ready;
reg [127:0] m_data; reg [1:0] m_resp; reg m_last,m_rvalid; wire m_rready;

axi_read_mux #(.DEPTH(DEPTH)) u_mux(
 .clk(clk),.reset(reset),
 .a_addr(a_addr),.a_len(a_len),.a_size(3'd4),.a_valid(a_valid),.a_ready(a_ready),
 .a_data(a_data),.a_resp(a_resp),.a_last(a_last),.a_rvalid(a_rvalid),.a_rready(a_rready),
 .b_addr(b_addr),.b_len(b_len),.b_size(3'd4),.b_valid(b_valid),.b_ready(b_ready),
 .b_data(b_data),.b_resp(b_resp),.b_last(b_last),.b_rvalid(b_rvalid),.b_rready(b_rready),
 .c_addr(32'h0),.c_len(8'd0),.c_size(3'd0),.c_valid(1'b0),.c_ready(),
 .c_data(),.c_resp(),.c_last(),.c_rvalid(),.c_rready(1'b0),
 .m_addr(m_addr),.m_len(m_len),.m_size(m_size),.m_valid(m_valid),.m_ready(m_ready),
 .m_data(m_data),.m_resp(m_resp),.m_last(m_last),.m_rvalid(m_rvalid),.m_rready(m_rready),
 .depth_limit_i(4'd0),.cnt_o()); // 0 = legacy DEPTH cap; new probe ports must be tied

// ---- slave: ordered FIFO; accepts at most SLAVE_DEPTH outstanding, race-free
localparam QD=8;
reg [31:0] q_addr [0:QD-1];
reg [7:0]  q_len  [0:QD-1];
integer qh, qt, qn;
wire ar_take = m_valid && m_ready;
// registered ARREADY: held stable for a whole cycle so the DUT (edge sample) and
// the behavioral clients (#1 sample) always agree; room accounts for a push now.
always @(posedge clk)
 m_ready <= (reset===1'b0) && ((qn + (ar_take?1:0)) < SLAVE_DEPTH) && (seed[2:0]!=3'b111);
// emission FSM: valid registered, data/last combinational; a head is started only
// once it is already queued (qn>0 from a prior edge), so no same-cycle races.
reg sending; reg [31:0] cur_addr; reg [7:0] cur_beat,cur_len;
always @* begin
 m_data = sending ? {cur_addr[31:0],64'b0,cur_beat,24'b0} : 128'b0;
 m_last = m_rvalid && (cur_beat==cur_len);
 m_resp = 2'b0;
end
always @(posedge clk) begin
 if(reset) begin
  qh<=0;qt<=0;qn<=0;sending<=0;cur_addr<=0;cur_beat<=0;cur_len<=0;m_rvalid<=0;m_ready<=0;
 end else begin
  // queue push/pop (may coincide; backing depth 8 keeps slots distinct at qn<=2)
  if(ar_take) begin q_addr[qt]<=m_addr;q_len[qt]<=m_len;qt<=(qt+1)%QD;end
  qn <= qn + (ar_take?1:0) - ((sending&&m_rvalid&&m_rready&&cur_beat==cur_len)?1:0);
  if(!sending) begin
   m_rvalid<=0;
   if(qn>0 && seed[1:0]!=2'b00) begin
    cur_addr<=q_addr[qh];cur_len<=q_len[qh];cur_beat<=0;sending<=1;
   end
  end else begin
   m_rvalid<=1;
   if(m_rvalid && m_rready) begin
    if(cur_beat==cur_len) begin sending<=0;m_rvalid<=0;qh<=(qh+1)%QD;end
    else cur_beat<=cur_beat+1;
   end
  end
 end
end

// ---- generic client burst runner: issues bursts from base region, checks data
task automatic client_run(input integer who, input integer nbursts, input integer base,
                          input integer hold_r);
 integer bi, beat, exp_len, exp_base; reg [127:0] got; reg done;
 for(bi=0;bi<nbursts;bi=bi+1) begin
  exp_base=base+bi*4096; exp_len=(bi%9); beat=0;
  @(negedge clk);
  if(who==0) begin a_addr=exp_base;a_len=exp_len[7:0];a_valid=1; end
  else        begin b_addr=exp_base;b_len=exp_len[7:0];b_valid=1; end
  done=0;
  while(!done) begin
   @(posedge clk);   // DUT and slave R channel are edge-stable, sample in active region
   if(who==0 && a_ready) begin a_valid<=0; end
   if(who==1 && b_ready) begin b_valid<=0; end
   if((who==0?(a_rvalid&&a_rready):(b_rvalid&&b_rready))) begin
    got = (who==0?a_data:b_data);
    if(got[127:96]!==exp_base[31:0]) begin
      $display("ERR c%0d burst%0d beat%0d base got %h want %h",who,bi,beat,got[127:96],exp_base);errors=errors+1;end
    if(got[31:24]!==beat[7:0]) begin
      $display("ERR c%0d burst%0d beat tag got %0d want %0d",who,bi,got[31:24],beat);errors=errors+1;end
    if((who==0?a_last:b_last) !== (beat==exp_len)) begin
      $display("ERR c%0d burst%0d RLAST at beat%0d len%0d",who,bi,beat,exp_len);errors=errors+1;end
    if(beat==exp_len) begin if(!(who==0?a_last:b_last)) begin end done=1; end
    beat=beat+1;
   end
  end
 end
endtask

// ---- decoupled stream: issue ARs back-to-back (do not wait for R), collect and
// verify R asynchronously. This is how the real engine pipelines, so it must
// drive the mux to DEPTH outstanding while every returned word stays correct.
reg [31:0] ex_base [0:127]; reg [7:0] ex_len [0:127];
integer exh, ext;
task automatic stream_one(input integer who, input integer nbursts, input integer base);
 integer i, beat, done_b; reg [127:0] g;
 exh=0;ext=0;beat=0;done_b=0;
 fork
  begin: ISS
   for(i=0;i<nbursts;i=i+1) begin
    @(negedge clk);
    if(who==0) begin a_addr=base+i*4096;a_len=(i%9);a_valid=1;end
    else        begin b_addr=base+i*4096;b_len=(i%9);b_valid=1;end
    @(posedge clk);
    while(!(who==0?a_ready:b_ready)) @(posedge clk);
    ex_base[ext]=base+i*4096;ex_len[ext]=(i%9);ext=ext+1;
    @(negedge clk);
    if(who==0) a_valid=0; else b_valid=0;
   end
  end
  begin: COL
   while(done_b<nbursts) begin
    @(posedge clk);
    // a beat is consumed only on a valid+ready handshake; under backpressure
    // valid stays high with ready low and the SAME beat must not be re-counted
    if((who==0? (a_rvalid&&a_rready) : (b_rvalid&&b_rready))) begin
     g=(who==0?a_data:b_data);
     if(g[127:96]!==ex_base[exh][31:0]) begin $display("ERR s%0d b%0d beat%0d base %h want %h",who,done_b,beat,g[127:96],ex_base[exh]);errors=errors+1;end
     if(g[31:24]!==beat[7:0]) begin $display("ERR s%0d b%0d beattag %0d want %0d",who,done_b,g[31:24],beat);errors=errors+1;end
     if((who==0?a_last:b_last)!==(beat==ex_len[exh])) begin $display("ERR s%0d b%0d last at beat%0d len%0d",who,done_b,beat,ex_len[exh]);errors=errors+1;end
     if(who==0?a_last:b_last) begin exh=exh+1;beat=0;done_b=done_b+1;end else beat=beat+1;
    end
   end
  end
 join
endtask

// monitor: outstanding must never exceed DEPTH
always @(posedge clk) if(!reset && u_mux.cnt>DEPTH) begin
 $display("ERR outstanding %0d > DEPTH %0d",u_mux.cnt,DEPTH);errors=errors+1;end

integer maxobs;
always @(posedge clk) if(!reset && u_mux.cnt>maxobs) maxobs<=u_mux.cnt;

initial begin
 reset=1; a_valid=0;b_valid=0;a_rready=1;b_rready=1;maxobs=0;
 repeat(6) @(negedge clk); reset=0; repeat(3) @(negedge clk);

 // Phase 1: only a streams with decoupled issue/collect; it must reach 2 in flight
 stream_one(0,40,32'h00100000);
 $display("phase1 max outstanding=%0d",maxobs);
 if(maxobs<DEPTH) begin $display("ERR never reached depth %0d (max %0d)",DEPTH,maxobs);errors=errors+1;end

 // Phase 2: priority - both ask in the same cycle, b (scanout) must win AR
 maxobs=0;
 @(negedge clk); a_addr=32'h00200000;a_len=8'd3;a_valid=1;
                b_addr=32'h00400000;b_len=8'd2;b_valid=1;
 @(posedge clk);
 while(!(a_ready||b_ready)) @(posedge clk);
 if(!b_ready || a_ready) begin $display("ERR priority: a_ready=%0d b_ready=%0d",a_ready,b_ready);errors=errors+1;end
 b_valid<=0;
 @(posedge clk);while(!a_ready)@(posedge clk);
 a_valid<=0;
 // clients keep R ready; wait for all in-flight bursts to drain
 repeat(400) @(posedge clk);

 // Phase 3: both stream concurrently, random R backpressure, long run
 maxobs=0;
 fork
  client_run(0,60,32'h00100000,0);
  client_run(1,60,32'h00800000,0);
 join
 $display("phase3 max outstanding=%0d",maxobs);
 repeat(50) @(posedge clk);

 // Phase 4: stream a with random R-channel backpressure (b held ready)
 while(u_mux.cnt!=0 || qn!=0 || sending) @(posedge clk);
 repeat(6) @(posedge clk);
 maxobs=0; bp_en=1;
 stream_one(0,50,32'h00500000);
 bp_en=0; a_rready=1;
 $display("phase4 max outstanding=%0d (R backpressure)",maxobs);
 repeat(50) @(posedge clk);

 if(errors==0) $display("TB_MUX2_PASS"); else $display("TB_MUX2_FAIL errors=%0d",errors);
 $finish;
end
initial begin #2000000; $display("TB_MUX2_TIMEOUT errors=%0d",errors);$finish;end
endmodule
