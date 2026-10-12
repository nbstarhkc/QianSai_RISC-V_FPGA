// tb_bullet_unit.sv — 步进核 vs 软件 max_step 同式金标
`timescale 1ns/1ps
`include "stream/rtl/bullet_unit.v"
`include "stream/rtl/irq_ctrl.v"
module tb_bullet_unit;
  localparam N = 32;
  reg clk = 0; always #5 clk = ~clk;
  reg reset = 1;
  reg tick = 0, w_en = 0, w_kill = 0;
  reg [5:0] w_slot = 0;
  reg signed [31:0] w_x=0, w_y=0, w_vx=0, w_vy=0, w_xRev=1;
  reg [15:0] w_d=0, w_spd=0;
  reg signed [31:0] w_rank_q = 32'sd256;
  reg [7:0] w_kind = 2;
  reg signed [31:0] ship_x = 0, ship_y = 100000;
  reg ship_inv_clr = 0;
  wire signed [31:0] ship_inv, ship_lives;
  wire step_busy, done_irq, out_valid;
  wire [5:0] out_slot;
  wire signed [31:0] out_x, out_y;
  wire [15:0] n_live, n_hit, n_oob, n_slow;

  bullet_unit #(.N(N)) dut(
    .clk(clk), .reset(reset), .tick(tick),
    .w_en(w_en), .w_slot(w_slot), .w_kill(w_kill),
    .w_x(w_x), .w_y(w_y), .w_vx(w_vx), .w_vy(w_vy),
    .w_d(w_d), .w_spd(w_spd), .w_xRev(w_xRev), .w_rank_q(w_rank_q), .w_kind(w_kind),
    .ship_x(ship_x), .ship_y(ship_y), .ship_inv_clr(ship_inv_clr),
    .ship_inv(ship_inv), .ship_lives(ship_lives),
    .step_busy(step_busy), .done_irq(done_irq),
    .out_slot(out_slot), .out_x(out_x), .out_y(out_y),
    .out_valid(out_valid), .n_live(n_live), .n_hit(n_hit), .n_oob(n_oob), .n_slow(n_slow)
  );

  wire irq; wire [2:0] pend;
  irq_ctrl irqc(.clk(clk), .reset(reset),
    .en_bullet(done_irq), .en_engine(1'b0), .en_ring_free(1'b0),
    .ack(1'b0), .irq(irq), .pending(pend));

  integer errors = 0;
  integer i, steps, got;

  // 软件金标：d=0,spd=20 → mx0=(sc(0)*20)>>8=0, my0=-((sc(256)*20)>>8)
  // sc(0)=0, sc(256)=256 → my0=-(256*20>>8)=-20
  task spawn_one(input [5:0] sl, input signed [31:0] x, input signed [31:0] y);
  begin
    @(negedge clk);
    w_en = 1; w_slot = sl; w_kill = 0;
    w_x = x; w_y = y; w_vx = 0; w_vy = 0;
    w_d = 0; w_spd = 20; w_xRev = 1; w_rank_q = 32'sd256; w_kind = 2;
    @(negedge clk); w_en = 0;
  end
  endtask

  initial begin
    repeat (4) @(negedge clk); reset = 0;
    // 4 个弹，d=0,spd=20 一步后 y 减 20
    spawn_one(0, 0, -1000);
    spawn_one(1, 5000, -2000);
    spawn_one(2, -5000, -3000);
    spawn_one(3, 20000, -4000);
    if (n_live !== 16'd4) begin $display("FAIL live %0d", n_live); errors=errors+1; end

    @(negedge clk); tick = 1;
    @(negedge clk); tick = 0;
    got = 0;
    while (step_busy || out_valid) begin
      if (out_valid) got = got + 1;
      @(negedge clk);
    end
    // wait done_irq
    steps = 0;
    while (!irq && steps < 200) begin @(negedge clk); steps = steps + 1; end
    if (!irq) begin $display("FAIL no done irq"); errors=errors+1; end
    else $display("ok  step irq after %0d cycles outs=%0d live=%0d", steps, got, n_live);

    // y 应为 y-19（rank=Q8.8 1.0, d=0, spd=20；sc(256)=255 截断与 foe 一致）
    if (dut.by[0] !== -32'sd1019) begin
      $display("FAIL y0 %0d exp -1019", dut.by[0]); errors=errors+1;
    end else $display("ok  integrate y");
    if (dut.by[3] !== -32'sd4019) begin
      $display("FAIL y3 %0d exp -4019", dut.by[3]); errors=errors+1;
    end else $display("ok  integrate y3");

    // 近身命中
    ship_x = 0; ship_y = -1019;
    @(negedge clk); tick = 1; @(negedge clk); tick = 0;
    while (step_busy) @(negedge clk);
    $display("DBG after hit step n_live=%0d n_hit=%0d n_oob=%0d n_slow=%0d", n_live, n_hit, n_oob, n_slow);
    if (n_live !== 16'd3) begin $display("FAIL hit live %0d", n_live); errors=errors+1; end
    else $display("ok  ship hit");

    if (errors == 0) $display("PASS: bullet_unit");
    else $display("FAIL: %0d", errors);
    $finish;
  end
  initial begin #200000; $display("FAIL timeout"); $finish; end
endmodule
