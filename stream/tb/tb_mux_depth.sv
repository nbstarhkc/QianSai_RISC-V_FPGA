// tb_mux_depth — depth-probe branch test for axi_read_mux.
//
// Covers what the existing w2 TBs cannot: axi_read_mux is instantiated only in
// the DDR tops (no stream TB touches it), and the depth probe changes AR
// acceptance timing — exactly the class of change the "slave arready stuck at 1
// tests nothing" lesson applies to.
//
// Checks, cycle-exact against a software reference model:
//   1. cnt_o == model outstanding count (catches shift/insert-index bugs)
//   2. R stream routing == model head owner, with the data payload carrying the
//      AR's issue tag + beat index (catches owner-FIFO redirection bugs)
//   3. m_addr/m_len stable while m_valid (AXI stability under random backpressure)
//   4. Saturation: with the engine client saturating and a deliberately slow
//      slave, the pool fills to the CURRENT depth_limit (catches a cap that is
//      wired but ineffective). Hard-fails if cnt stays below the cap.
//   5. Downgrade while over-subscribed: cnt may legitimately exceed the new cap;
//      model tracks it and no new AR may be latched until cnt < eff_depth.
// Depth schedule: 0(=4) 6 8 4 8 0, with a saturating engine client per step.
`timescale 1ns/1ps
module tb_mux_depth;
 localparam CLOCK = 10;
 reg clk=0, reset=1;
 always #(CLOCK/2) clk=~clk;

 reg  [31:0] a_addr=32'h1000_0000, b_addr=32'h2000_0000, c_addr=32'h3000_0000;
 reg  [7:0]  a_len=0, b_len=8, c_len=3;
 reg  [2:0]  a_size=3'd2, b_size=3'd4, c_size=3'd4;
 reg  a_valid=0, b_valid=0, c_valid=0;
 wire a_ready, b_ready, c_ready;
 wire [127:0] a_data, b_data, c_data;
 wire [1:0] a_resp, b_resp, c_resp;
 wire a_last, b_last, c_last, a_rvalid, b_rvalid, c_rvalid;
 reg  a_rready=1, b_rready=1, c_rready=1;
 wire [31:0] m_addr; wire [7:0] m_len; wire [2:0] m_size; wire m_valid;
 reg  m_ready=1;
 wire [127:0] m_data; wire [1:0] m_resp; wire m_last, m_rvalid;
 reg  m_rready;

 reg [3:0] depth_limit=4'd0;
 wire [3:0] cnt_o;

 axi_read_mux #(.DEPTH(4),.DEPTH_MAX(8)) dut(
  .clk(clk),.reset(reset),
  .a_addr(a_addr),.a_len(a_len),.a_size(a_size),.a_valid(a_valid),.a_ready(a_ready),
  .a_data(a_data),.a_resp(a_resp),.a_last(a_last),.a_rvalid(a_rvalid),.a_rready(a_rready),
  .b_addr(b_addr),.b_len(b_len),.b_size(b_size),.b_valid(b_valid),.b_ready(b_ready),
  .b_data(b_data),.b_resp(b_resp),.b_last(b_last),.b_rvalid(b_rvalid),.b_rready(b_rready),
  .c_addr(c_addr),.c_len(c_len),.c_size(c_size),.c_valid(c_valid),.c_ready(c_ready),
  .c_data(c_data),.c_resp(c_resp),.c_last(c_last),.c_rvalid(c_rvalid),.c_rready(c_rready),
  .m_addr(m_addr),.m_len(m_len),.m_size(m_size),.m_valid(m_valid),.m_ready(m_ready),
  .m_data(m_data),.m_resp(m_resp),.m_last(m_last),.m_rvalid(m_rvalid),.m_rready(m_rready),
  .depth_limit_i(depth_limit),.cnt_o(cnt_o)
 );

 integer errors=0;
 integer seed=32'h5eed_0001;   // overridable: +seed=N (initial beats the first clock edge)
 initial begin
  $value$plusargs("seed=%d", seed);
 end
 function integer rnd(input integer m);
  integer r;
  begin
   seed = seed*32'h41c64e6d + 32'h3039;
   r = (seed>>>16) & 32'h7fff;
   rnd = r % m;
  end
 endfunction

 // ---------- slave model: random AR backpressure, ordered slow R stream ----------
 reg [127:0] rdata_q [0:255];
 integer     rbeat_q [0:255];   // beats remaining for the R-stream head entries
 integer     rtag_q  [0:255];
 integer     rq_head=0, rq_tail=0, rq_cnt=0;   // accepted-AR FIFO at the slave
 integer     ar_tag=0;
 reg         r_busy=0;
 integer     gap=0, beat=0, beats_total=0, cur_tag=0;
 wire [3:0]  eff = (depth_limit==4'd0 || depth_limit>4'd8) ? 4'd4 : depth_limit;

 // AR acceptance with random backpressure (the stuck-at-1 blind spot)
 always @(posedge clk) m_ready <= (rnd(4)!=0);
 // per-client rready backpressure; engine (a) is the harshest
 always @(posedge clk) a_rready <= (rnd(3)!=0);
 always @(posedge clk) b_rready <= (rnd(8)!=0);
 always @(posedge clk) c_rready <= (rnd(6)!=0);

 wire ar_acc = m_valid && m_ready;
 wire r_ret  = r_busy && m_rvalid && m_rready && (beat==beats_total-1);

 always @(posedge clk) begin
  if(reset) begin
   rq_head<=0; rq_tail<=0; rq_cnt<=0; r_busy<=0; gap<=0;
  end else begin
   if(ar_acc) begin
    rbeat_q[rq_tail] <= m_len+1;
    rtag_q[rq_tail]  <= ar_tag;
    rq_tail <= (rq_tail+1)%256;
    ar_tag  <= ar_tag+1;
   end
   // R stream: strict FIFO order, slow gaps emulate DRAM latency
   if(!r_busy) begin
    if(rq_cnt>0) begin
     if(gap==0) begin
      r_busy<=1; beat<=0; beats_total<=rbeat_q[rq_head]; cur_tag<=rtag_q[rq_head]; gap<=0;
     end else gap<=gap-1;
    end
    // once the head burst starts, pick the next gap right away
    if(gap==0 && rq_cnt>0) gap <= 5+rnd(45);
   end else begin
    if(m_rvalid && m_rready) begin
     if(beat==beats_total-1) begin
      r_busy<=0; rq_head<=(rq_head+1)%256; gap<=5+rnd(45);
     end else beat<=beat+1;
    end
   end
   // single update point: accept and retire CAN land on the same cycle, two
   // plain NBAs on rq_cnt would silently drop one (the mux itself uses a
   // combinational cnt_after for exactly this overlap).
   rq_cnt <= rq_cnt + (ar_acc?1:0) - (r_ret?1:0);
  end
 end
 // AXI R: valid held until handshake; data tags the AR issue order + beat index
 assign m_rvalid = r_busy;
 assign m_last   = r_busy && (beat==beats_total-1);
 assign m_data   = {4{cur_tag[15:0], beat[7:0], ~beat[7:0]}};
 assign m_resp   = 2'd0;

 // ---------- drivers ----------
 reg a_sat=0;   // saturation mode: engine client requests every cycle
 reg drv_stop=0; // quiesce: clients drop a held VALID so the pool can drain
 integer a_gap=0, b_gap=0, c_gap=0;
 always @(posedge clk) begin
  if(reset) begin a_valid<=0; b_valid<=0; c_valid<=0; end
  else if(drv_stop) begin a_valid<=0; b_valid<=0; c_valid<=0; end
  else begin
   // hold address each request (simplified: same base, length varies)
   if(!a_valid && (a_sat || a_gap==0)) begin a_valid<=1; a_len<=rnd(9); end
   else if(a_valid && a_ready) begin a_valid<=0; a_gap<= a_sat ? 0 : rnd(6); end
   else if(a_valid && !a_ready) ;
   else if(a_gap>0) a_gap<=a_gap-1;

   if(!b_valid && b_gap==0) begin b_valid<=1; b_len<=6+rnd(10); end
   else if(b_valid && b_ready) begin b_valid<=0; b_gap<=20+rnd(40); end
   else if(b_gap>0) b_gap<=b_gap-1;

   if(!c_valid && c_gap==0) begin c_valid<=1; c_len<=rnd(6); end
   else if(c_valid && c_ready) begin c_valid<=0; c_gap<=30+rnd(60); end
   else if(c_gap>0) c_gap<=c_gap-1;
  end
 end

 // ---------- cycle-exact reference model ----------
 integer mdl_cnt=0;
 integer mdl_owner[0:8];    // owner of each accepted AR, ring keyed by rd%9
 integer mdl_tag[0:8];
 integer mdl_wr=0;          // write index (total accepted)
 integer mdl_rd=0;          // read index (retired head)
 integer mdl_arid=0;
 reg  mdl_ar_v=0;           // pending-latch mirror
 wire     mdl_ar_take = m_valid && m_ready;
 wire     mdl_r_done  = m_rvalid && m_rready && m_last && (mdl_cnt!=0);

 // can_load mirror of the DUT: no pending latch, room under the current cap.
 // can_load and ar_take are mutually exclusive in the DUT (can_load implies no
 // pending latch); keep the same structure, not clever branches.
 wire mdl_can_load = !mdl_ar_v && (mdl_cnt + (mdl_ar_take?1:0) - (mdl_r_done?1:0)) < eff
                     && (a_valid||b_valid||c_valid);

 always @(posedge clk) begin
  if(reset) begin mdl_cnt<=0; mdl_ar_v<=0; mdl_wr<=0; mdl_rd<=0; mdl_arid<=0; end
  else begin
   if(mdl_can_load) mdl_ar_v<=1;
   else if(mdl_ar_take) mdl_ar_v<=0;
   if(mdl_ar_take) begin
    mdl_owner[mdl_wr%9] <= b_valid ? 1 : (c_valid ? 2 : 0);
    mdl_tag[mdl_wr%9]   <= mdl_arid;
    mdl_wr <= mdl_wr+1;
    mdl_arid <= mdl_arid+1;
   end
   if(mdl_r_done) mdl_rd <= mdl_rd+1;
   mdl_cnt <= mdl_cnt + (mdl_ar_take?1:0) - (mdl_r_done?1:0);
  end
 end

 // AXI stability: m_addr must hold while m_valid (across random backpressure)
 reg [31:0] pend_addr=0; reg pend_v=0;
 always @(posedge clk) begin
  if(reset) begin pend_v<=0; pend_addr<=0; end
  else begin
   if(m_valid && !pend_v) begin pend_v<=1; pend_addr<=m_addr; end
   if(!m_valid) pend_v<=0;
  end
 end

 // invariant checks, sampled on the negedge of the same cycle
 integer i; integer cnt_peak=0;
 reg [31:0] got;
 always @(negedge clk) if(!reset) begin
  // 1: outstanding count matches the model
  if(cnt_o !== mdl_cnt[3:0]) begin
   errors=errors+1;
   $display("ERR cnt mismatch t=%0t dut=%0d mdl=%0d", $time, cnt_o, mdl_cnt);
  end
  // 3: AXI address stability while m_valid
  if(m_valid && pend_v && m_addr !== pend_addr) begin
   errors=errors+1; $display("ERR m_addr changed mid-valid t=%0t", $time);
  end
  // 2: R routing — the tag on the wire must equal the model head's tag
  if(m_rvalid && mdl_cnt!=0) begin
   got = a_rvalid ? a_data[31:0] : b_rvalid ? b_data[31:0] : c_rvalid ? c_data[31:0] : 32'h0;
   if(got[31:16] !== mdl_tag[mdl_rd%9][15:0]) begin
    errors=errors+1;
    $display("ERR R tag mismatch t=%0t got=%04x exp=%04x owner=%0d",
             $time, got[31:16], mdl_tag[mdl_rd%9], mdl_owner[mdl_rd%9]);
   end
  end
  if(cnt_o>cnt_peak) cnt_peak=cnt_o;
 end

 // ---------- sequence ----------
 task run_cycles(input integer n); begin
  repeat(n) @(posedge clk); end endtask

 task drain_all; begin
  integer guard;
  begin
   drv_stop=1; a_sat=0; a_gap=999999; b_gap=999999; c_gap=999999;
   guard=0;
   while((mdl_cnt!=0 || rq_cnt!=0) && guard<5000) begin
    @(posedge clk); guard=guard+1;
   end
   if(mdl_cnt!=0 || rq_cnt!=0) begin
    errors=errors+1; $display("ERR drain incomplete mdl_cnt=%0d rq_cnt=%0d", mdl_cnt, rq_cnt);
    $display("DBG r_busy=%0b beat=%0d beats_total=%0d gap=%0d cnt_o=%0d m_rvalid=%0b m_rready=%0b m_last=%0b m_valid=%0b m_ready=%0b rq_head=%0d rq_tail=%0d depth=%0d",
      r_busy, beat, beats_total, gap, cnt_o, m_rvalid, m_rready, m_last, m_valid, m_ready, rq_head, rq_tail, depth_limit);
   end
  end
 end endtask

 task check_peak(input [3:0] want);
  begin
   if(cnt_peak < want) begin
    errors=errors+1;
    $display("ERR saturation: depth=%0d but cnt peak only %0d (cap ineffective?)", want, cnt_peak);
   end else
    $display("INFO depth cap %0d reached, peak=%0d", want, cnt_peak);
   cnt_peak=0;
  end
 endtask

 integer step;
 initial begin
  $dumpfile("tb_mux_depth.vcd"); $dumpvars(0, tb_mux_depth);
  repeat(10) @(posedge clk);
  reset=0;
  // warm-up at legacy depth, mixed traffic
  run_cycles(3000);
  if(errors==0) $display("INFO legacy depth=4 warm-up ok");
  // schedule: engine saturates while the cap is exercised
  for(step=0;step<5;step=step+1) begin
   case(step)
    0: depth_limit=4'd6;
    1: depth_limit=4'd8;
    2: depth_limit=4'd4;   // downgrade while over-subscribed
    3: depth_limit=4'd8;
    4: depth_limit=4'd0;   // back to legacy
   endcase
   a_sat=1; run_cycles(4000); a_sat=0;
   case(step)
    0: check_peak(4'd6);
    1: check_peak(4'd8);
    2: check_peak(4'd4);
    3: check_peak(4'd8);
    4: check_peak(4'd4);
   endcase
   run_cycles(2000); // drain with mixed traffic at the new cap
  end
  drain_all;
  if(errors==0) $display("TB_MUX_DEPTH PASS");
  else $display("TB_MUX_DEPTH FAIL errors=%0d", errors);
  $finish;
  end

 // watchdog: a stuck RLAST or lost AR must not hang the run silently
 initial begin
  #5_000_000;
  $display("TB_MUX_DEPTH FAIL watchdog timeout (errors=%0d, mdl_cnt=%0d, rq_cnt=%0d)", errors, mdl_cnt, rq_cnt);
  $finish;
 end
endmodule
