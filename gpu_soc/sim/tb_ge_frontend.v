`timescale 1ns/1ps
// tb_ge_frontend -- P3 front-end verification.
// Uploads the Python-generated stimulus (sim/*.hex), runs one motion step and
// one expand frame, dumps: element readback (sim_motion.txt), popped events
// (sim_events.txt), captured AXI descriptor bursts (sim_expand.txt).
module tb_ge_frontend;
  reg clk = 1'b0;
  always #5 clk = ~clk;
  reg reset = 1'b1;

  reg psel = 0, penable = 0, pwrite = 0;
  reg [7:0] paddr = 0;
  reg [7:0] paddr_hi = 8'h00;
  reg [31:0] pwdata = 0;
  wire [31:0] prdata;
  wire pready, pslverr;
  wire fe_vld, fe_sof, fe_eof;
  wire [31:0] fe_data;
  reg fe_rdy = 1'b1;
  wire [31:0] m_awaddr;
  wire [7:0] m_awlen;
  wire [2:0] m_awsize;
  wire m_awvalid;
  wire [127:0] m_wdata;
  wire [15:0] m_wstrb;
  wire m_wlast, m_wvalid;
  wire [1:0] m_bresp = 2'b00;
  reg m_bvalid = 1'b0;

  ge_frontend dut(
   .clk(clk), .reset(reset),
   .paddr({paddr_hi, paddr}), .psel(psel), .penable(penable), .pwrite(pwrite),
   .pwdata(pwdata), .prdata(prdata), .pready(pready), .pslverror(pslverr),
   .fe_vld(fe_vld), .fe_data(fe_data), .fe_sof(fe_sof), .fe_eof(fe_eof), .fe_rdy(fe_rdy),
   .m_awaddr(m_awaddr), .m_awlen(m_awlen), .m_awsize(m_awsize),
   .m_awvalid(m_awvalid), .m_awready(1'b1),
   .m_wdata(m_wdata), .m_wstrb(m_wstrb), .m_wlast(m_wlast), .m_wvalid(m_wvalid), .m_wready(1'b1),
   .m_bresp(m_bresp), .m_bvalid(m_bvalid), .m_bready()
  );

  integer mfd, efdf, dfd;
  reg [31:0] ang_mem [0:1023];
  reg [31:0] elem_mem [0:255];
  reg [31:0] shape_mem [0:11];
  reg [31:0] pal_mem [0:255];
  integer i;
  reg [31:0] st, d0, d1, d3;

  task apb_wr(input [7:0] a, input [31:0] d);
   begin
    @(posedge clk); psel <= 1'b1; paddr <= a; pwdata <= d; pwrite <= 1'b1; penable <= 1'b0;
    @(posedge clk); penable <= 1'b1;
    @(posedge clk); #1; psel <= 1'b0; penable <= 1'b0; pwrite <= 1'b0;
   end
  endtask
  task apb_rd(input [7:0] a, output [31:0] d);
   begin
    @(posedge clk); psel <= 1'b1; paddr <= a; pwrite <= 1'b0; penable <= 1'b0;
    @(posedge clk); penable <= 1'b1;
    @(posedge clk); #1; d = prdata; psel <= 1'b0; penable <= 1'b0;
   end
  endtask

  integer trace_cnt = 0;
  integer tail_cnt = 0;
  integer hand_cnt = 0;
  integer probe_cnt = 0;
  reg probe_on = 1'b0;
  reg [9:0] ang_rd_last = 10'h3ff;
  reg [9:0] ang_probe;
  always @(posedge clk) begin
   if (dut.w_state != 2'd0 && trace_cnt < 60) begin
    trace_cnt <= trace_cnt + 1;
    $display("W t=%0t st=%0d beat=%0d awv=%b awrd=%b wv=%b wrdy=%b bval=%b last=%b wdata[127:96]=%h",
             $time, dut.w_state, dut.w_beat, dut.m_awvalid, dut.m_awready,
             dut.m_wvalid, dut.m_wready, dut.m_bvalid, dut.m_wlast, dut.m_wdata[127:96]);
   end
  end

  // FSM trace for the expand fetch loop (first elements after the kick)
  always @(posedge clk) begin
   if (probe_on && probe_cnt < 30) begin
    probe_cnt <= probe_cnt + 1;
    $display("FSM st=%0d idx=%0d e3q=%h xe3=%h s1q=%h xs1=%h wst=%0d hand=%b sts=%h ecnt=%h ovf=%b df=%b",
             dut.x_state, dut.x_idx, dut.e3_q, dut.xe3, dut.s1_q, dut.xs1,
             dut.w_state, dut.x_hand, dut.status, dut.ev_count, dut.ev_ovf, dut.w_fault);
   end
  end

  // AXI write slave: log AW address (first beat of a descriptor only), then the
  // five beats, newline on the descriptor's final wlast; one B per wlast.
  // (2026-10-01: the DUT now issues five single-beat transactions per
  // descriptor; the log stays burst-shaped for golden comparison.)
  integer acc_n = 0;
  always @(posedge clk) begin
   if (fe_vld && fe_rdy) begin
    acc_n = acc_n + 1;
    if (acc_n < 60) $display("ACC %0d t=%0t wst=%0d wb=%0d xidx=%0d sof=%b eof=%b xstate=%0d",
        acc_n, $time, dut.w_state, dut.w_beat, dut.x_idx, fe_sof, fe_eof, dut.x_state);
    if (fe_sof) $fwrite(dfd, "D 00000000 ");
    if (fe_eof) $fwrite(dfd, "%08x%c", fe_data, 8'd10);
    else $fwrite(dfd, "%08x ", fe_data);
   end
  end
  initial begin
   $readmemh("sim/angle.hex", ang_mem);
   $readmemh("sim/elem.hex", elem_mem);
   $readmemh("sim/shape.hex", shape_mem);
   $readmemh("sim/palette.hex", pal_mem);
   mfd = $fopen("sim/sim_motion.txt", "w");
   efdf = $fopen("sim/sim_events.txt", "w");
   dfd = $fopen("sim/sim_expand.txt", "w");
   repeat (4) @(posedge clk);
   reset <= 1'b0;
   @(posedge clk);

   for (i = 0; i < 1024; i = i + 1) begin
    apb_wr(8'h80, i[31:0]); apb_wr(8'h84, ang_mem[i]);
   end
   apb_wr(8'h80, 32'd0); apb_rd(8'h84, d0);
   $display("ANG0 readback=%h expected=%h", d0, ang_mem[0]);
   for (i = 0; i < 3; i = i + 1) begin
    apb_wr(8'h60, i[31:0]);
    apb_wr(8'h64, shape_mem[4*i]); apb_wr(8'h68, shape_mem[4*i+1]);
    apb_wr(8'h6c, shape_mem[4*i+2]); apb_wr(8'h70, shape_mem[4*i+3]);
   end
   for (i = 0; i < 256; i = i + 1) begin
    /* palette index is paddr[9:2], so the 1 KiB window spans slots 0x09..0x0C */
    paddr_hi = 8'h09 + (i >> 6);
    apb_wr(i[5:0] << 2, pal_mem[i]);
    paddr_hi = 8'h00;
   end
   for (i = 0; i < 64; i = i + 1) begin
    apb_wr(8'h40, i[31:0]);
    apb_wr(8'h44, elem_mem[4*i]); apb_wr(8'h48, elem_mem[4*i+1]);
    apb_wr(8'h4c, elem_mem[4*i+2]); apb_wr(8'h50, elem_mem[4*i+3]);
   end
   // shape table readback sanity for all three entries
   for (i = 0; i < 3; i = i + 1) begin
    apb_wr(8'h60, i[31:0]);
    apb_rd(8'h64, d0); apb_rd(8'h68, d1); apb_rd(8'h6c, st); apb_rd(8'h70, d3);
    $display("SHAPE%0d rb: %h %h %h %h", i, d0, d1, st, d3);
   end

   apb_wr(8'h0c, 32'h01400000);           // player_x = 320 << 16
   apb_wr(8'h10, 32'h00b40000);           // player_y = 180 << 16
   apb_wr(8'h14, 32'h00080000);           // hit half extents
   apb_wr(8'h18, 32'h00080000);
   apb_wr(8'h1c, 32'h02800000);           // bounds 640 << 16
   apb_wr(8'h20, 32'h01680000);           // bounds 360 << 16
   apb_wr(8'h24, 32'h00400000);           // fb base
   apb_wr(8'h28, 32'h00e80000);           // out base
   apb_wr(8'h38, 32'h0);                  // descriptor flags: golden is the no-flag reference
   apb_wr(8'h08, 32'd64);                 // n_elem

   apb_wr(8'h2c, 32'd1);                  // motion kick
   st = 32'd0;
   begin : wait_m integer g; st = 32'd0;
    for (g = 0; g < 100000 && !st[9]; g = g + 1) apb_rd(8'h04, st);
    if (!st[9]) begin $display("HANG: motion never done, status=%08x", st); $finish; end
   end
   for (i = 0; i < 64; i = i + 1) begin
    apb_wr(8'h40, i[31:0]);
    apb_rd(8'h44, d0); apb_rd(8'h48, d1); apb_rd(8'h50, d3);
    $fwrite(mfd, "M %0d %08x %08x %08x\n", i, d0, d1, d3);
   end
   apb_rd(8'h04, st);
   for (i = 0; i < st[8:0]; i = i + 1) begin
    apb_rd(8'h30, d0); $fwrite(efdf, "E %08x\n", d0);
   end

   probe_on = 1'b1;
   apb_wr(8'h2c, 32'd2);                  // expand kick
   st = 32'd0;
   begin : wait_x integer g2; st = 32'd0;
    for (g2 = 0; g2 < 100000 && !st[10]; g2 = g2 + 1) apb_rd(8'h04, st);
    if (!st[10]) begin $display("HANG: expand st=%08x wst=%0d xidx=%0d xstate=%0d", st, dut.w_state, dut.x_idx, dut.x_state); $finish; $finish; end
   end

   $fclose(mfd); $fclose(efdf); $fclose(dfd);
   $display("TB DONE emitted-check status=%08x", st);
   $finish;
  end
endmodule
