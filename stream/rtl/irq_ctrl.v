// irq_ctrl.v — maxarch 等待聚合：引擎 B / 环空位 / bullet_unit done
// CPU 侧 WFI 或轮询 pending；线或到 CPU 外设 IRQ 输入。
`timescale 1ns/1ps
module irq_ctrl(
  input  wire clk,
  input  wire reset,
  input  wire en_bullet,      // bullet_unit.done_irq
  input  wire en_engine,      // blit B / WLAST 段完成
  input  wire en_ring_free,   // 命令环空位（可写）
  input  wire ack,            // CPU 写清
  output wire irq,
  output wire [2:0] pending
);
  reg [2:0] p;
  assign pending = p;
  assign irq = |p;
  always @(posedge clk) begin
    if (reset) p <= 3'b000;
    else begin
      if (en_bullet)    p[0] <= 1'b1;
      if (en_engine)    p[1] <= 1'b1;
      if (en_ring_free) p[2] <= 1'b1;
      if (ack)          p <= 3'b000;
    end
  end
endmodule
