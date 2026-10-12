// tb_mux_depth_ext — depth-probe clamp & parameter-combination cases that the
// main tb does not cover:
//   A. depth_limit_i > DEPTH_MAX clamps to DEPTH (saturation peak == DEPTH).
//   B. DEPTH_MAX=6 instance: limit=6 saturates at 6; limit=8 clamps to DEPTH=4.
// Same random-backpressure style as tb_mux_depth; only the saturation
// invariant is checked here (owner FIFO ordering is covered by tb_mux_depth).
`timescale 1ns/1ps
module tb_mux_depth_ext;
 localparam CLOCK = 10;
 reg clk=0, reset=1;
 always #(CLOCK/2) clk=~clk;

 reg  [31:0] a_addr=32'h1000_0000, b_addr=32'h2000_0000, c_addr=32'h3000_0000;
 reg  [7:0]  a_len=4, b_len=8, c_len=3;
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

 // DUT A: DEPTH=4, DEPTH_MAX=8 (the shipped configuration)
 axi_read_mux #(.DEPTH(4),.DEPTH_MAX(8)) dutA(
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

 // DUT B: DEPTH=4, DEPTH_MAX=6 (parameter-combination case)
 reg [3:0] depth_limit_b=4'd0;
 wire [3:0] cnt_b;
 axi_read_mux #(.DEPTH(4),.DEPTH_MAX(6)) dutB(
  .clk(clk),.reset(reset),
  .a_addr(a_addr),.a_len(a_len),.a_size(a_size),.a_valid(a_valid),.a_ready(),
  .a_data(),.a_resp(),.a_last(),.a_rvalid(),.a_rready(a_rready),
  .b_addr(b_addr),.b_len(b_len),.b_size(b_size),.b_valid(b_valid),.b_ready(),
  .b_data(),.b_resp(),.b_last(),.b_rvalid(),.b_rready(b_rready),
  .c_addr(c_addr),.c_len(c_len),.c_size(c_size),.c_valid(c_valid),.c_ready(),
  .c_data(),.c_resp(),.c_last(),.c_rvalid(),.c_rready(c_rready),
  .m_addr(),.m_len(),.m_size(),.m_valid(),.m_ready(m_ready),
  .m_data(m_data),.m_resp(m_resp),.m_last(m_last),.m_rvalid(m_rvalid),.m_rready(),
  .depth_limit_i(depth_limit_b),.cnt_o(cnt_b)
 );

 integer errors=0;
 integer seed=32'h5eed_0002;
 initial begin $value$plusargs("seed=%d", seed); end
 function integer rnd(input integer m);
  begin
   seed = seed*32'h41c64e6d + 32'h3039;
   rnd = ((seed>>>16) & 32'h7fff) % m;
  end
 endfunction

 // simple ordered slow slave (single R stream, random backpressure on AR)
 integer q_beats[0:63]; integer q_head=0, q_tail=0, q_cnt=0;
 reg r_busy=0; integer gap=0, beat=0, beats_total=0;
 reg [3:0] dl_eff_a, dl_eff_b;
 always @(posedge clk) m_ready <= (rnd(4)!=0);
 always @(posedge clk) a_rready <= (rnd(3)!=0);
 always @(posedge clk) b_rready <= (rnd(8)!=0);
 always @(posedge clk) c_rready <= (rnd(6)!=0);
 wire ar_acc = m_valid && m_ready;
 wire r_ret  = r_busy && m_rvalid && m_rready && (beat==beats_total-1);
 always @(posedge clk) begin
  if(reset) begin q_head<=0; q_tail<=0; q_cnt<=0; r_busy<=0; gap<=0; end
  else begin
   if(ar_acc) begin q_beats[q_tail%64] <= m_len+1; q_tail <= q_tail+1; end
   if(!r_busy) begin
    if(q_cnt>0) begin
     if(gap==0) begin r_busy<=1; beat<=0; beats_total<=q_beats[q_head%64]; end
     else gap<=gap-1;
    end
    if(gap==0 && q_cnt>0) gap <= 5+rnd(45);
   end else begin
    if(m_rvalid && m_rready) begin
     if(beat==beats_total-1) begin r_busy<=0; q_head<=q_head+1; gap<=5+rnd(45); end
     else beat<=beat+1;
    end
   end
   q_cnt <= q_cnt + (ar_acc?1:0) - (r_ret?1:0);
  end
 end
 assign m_rvalid = r_busy;
 assign m_last   = r_busy && (beat==beats_total-1);
 assign m_data   = 128'h0;
 assign m_resp   = 2'd0;

 // drivers: engine saturating, others quiet
 reg drv_stop=0; integer a_gap=0;
 always @(posedge clk) begin
  if(reset) begin a_valid<=0; b_valid<=0; c_valid<=0; end
  else if(drv_stop) begin a_valid<=0; b_valid<=0; c_valid<=0; end
  else begin
   if(!a_valid && a_gap==0) begin a_valid<=1; a_len<=rnd(9); end
   else if(a_valid && a_ready) begin a_valid<=0; end
  end
 end

 integer cnt_peak_a=0, cnt_peak_b=0;
 always @(negedge clk) if(!reset) begin
  if(cnt_o>cnt_peak_a) cnt_peak_a=cnt_o;
  if(cnt_b>cnt_peak_b) cnt_peak_b=cnt_b;
  // DUT B with limit=6 must never exceed 6
  if(depth_limit_b==4'd6 && cnt_b>4'd6) begin
   errors=errors+1; $display("ERR dutB cnt=%0d > cap 6", cnt_b);
  end
 end

 task run(input integer n); begin repeat(n) @(posedge clk); end endtask
 task drain;
  integer g;
  begin
   drv_stop=1; a_gap=999999;
   g=0;
   while((cnt_o!=0 || cnt_b!=0 || q_cnt!=0) && g<5000) begin @(posedge clk); g=g+1; end
   drv_stop=0; a_gap=0;
  end
 endtask

 initial begin
  repeat(10) @(posedge clk);
  reset=0;
  run(500);
  drain;
  // A: limit=12 (>DEPTH_MAX=8) must clamp to DEPTH=4
  depth_limit=4'd12;
  run(4000);
  if(cnt_peak_a != 4) begin
   errors=errors+1; $display("ERR clamp: peak=%0d want 4", cnt_peak_a);
  end else $display("INFO A clamp 12->4 peak=4 ok");
  cnt_peak_a=0;
  drain;
  // B: limit=6 saturates at DEPTH_MAX=6
  depth_limit_b=4'd6;
  run(4000);
  if(cnt_peak_b < 6) begin
   errors=errors+1; $display("ERR dutB saturation: peak=%0d want 6", cnt_peak_b);
  end else $display("INFO B limit=6 peak=%0d ok", cnt_peak_b);
  drain;
  depth_limit_b=4'd0;
  cnt_peak_b=0;
  // B: limit=8 (>DEPTH_MAX=6) clamps to DEPTH=4
  depth_limit_b=4'd8;
  run(4000);
  if(cnt_peak_b > 4) begin
   errors=errors+1; $display("ERR dutB clamp: peak=%0d want <=4", cnt_peak_b);
  end else $display("INFO B clamp 8->4 peak=%0d ok", cnt_peak_b);
  drain;
  depth_limit=4'd0; depth_limit_b=4'd0;
  run(1000);
  if(errors==0) $display("TB_MUX_DEPTH_EXT PASS");
  else $display("TB_MUX_DEPTH_EXT FAIL errors=%0d", errors);
  $finish;
 end
 initial begin #3_000_000; $display("TB_MUX_DEPTH_EXT FAIL watchdog"); $finish; end
endmodule
