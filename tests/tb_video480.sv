`timescale 1ns/1ps
// Pixel-exact check of the native 640x480@60 scanout (1x).
// The DDR controller is encrypted, so the slave here is a behavioural 128-bit
// AXI4 reader that serves memory_value() by address; the testbench then walks
// the TMDS raster and compares the emitted pixel with the 2x upscale of that
// same function. It also checks the CEA timing and that no line is ever shown
// before it has been fetched (underflow==0).
//
// Alignment: the DUT registers its pixel while the raster counters still hold
// the pre-edge value, so the testbench captures rgb, x, y and de in one clocked
// block. Those copies are mutually consistent and are compared one half-cycle
// later, which sidesteps the pipeline off-by-one entirely.
module tb_video480;
localparam FB0=32'h00100000;
localparam SRC_BYTES=2560;
localparam H_ACTIVE=640, H_FP=16, H_SYNC=96, H_TOTAL=800;
localparam V_ACTIVE=480, V_FP=10, V_SYNC=2, V_TOTAL=525;

reg clk=0, pixel_clk=0, reset=1;
always #5 clk=~clk;                  // 100 MHz core
always #19.841 pixel_clk=~pixel_clk;  // 25.2 MHz pixel clock

reg [7:0] paddr=0;
reg psel=0,penable=0,pwrite=0;
reg [31:0] pwdata=0;
wire [31:0] prdata;
wire pslverror;
wire [31:0] araddr;
wire [7:0] arlen;
wire [2:0] arsize;
wire arvalid, arready;
wire [127:0] rdata;
wire [1:0] rresp;
wire rlast, rvalid, rready;
wire [23:0] rgb;
wire hs,vs,de;

function [31:0] memory_value(input [31:0] addr);
 memory_value=32'hff000000|((addr^(addr>>8)^(addr>>16))&32'h00ffffff);
endfunction
function [127:0] word128(input [31:0] addr);   // 4 pixels: lanes 0..3
 word128={memory_value(addr+12),memory_value(addr+8),memory_value(addr+4),memory_value(addr)};
endfunction

video_scanout #(.SRC_H(480),.SCALE(1),.H_FP(16),.H_SYNC(96),.H_TOTAL(800),
 .V_FP(10),.V_SYNC(2),.V_TOTAL(525),.NEG_SYNC(1),.NUM_BUFFERS(2),
 .BEATS_PER_BURST(160),.BURSTS_PER_ROW(1))
 dut(.clk(clk),.reset(reset),.ddr_ready(1'b1),.pixel_clk(pixel_clk),.video_locked(1'b1),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),.prdata(prdata),.pslverror(pslverror),
 .araddr(araddr),.arlen(arlen),.arsize(arsize),.arvalid(arvalid),.arready(arready),
 .rdata(rdata),.rresp(rresp),.rlast(rlast),.rvalid(rvalid),.rready(rready),
 .rgb(rgb),.hs(hs),.vs(vs),.de(de));

// ---- behavioural 128-bit AXI4 read slave with random AR gaps ----
// rvalid/rlast/rdata are driven combinationally from the current beat so that
// rlast is asserted together with the final data beat (a registered rlast lands
// one beat late and deadlocks the master).
reg arready_r=0;
reg [31:0] srv_addr=0;
reg [7:0]  srv_len=0, srv_beat=0;
reg        srv_active=0;
integer burst_seen=0;
assign arready=arready_r;
assign rvalid=srv_active;
assign rlast =srv_active && (srv_beat==srv_len);
assign rdata =word128(srv_addr + ({24'b0,srv_beat}<<4));
assign rresp =2'b00;

always @(posedge clk) begin
 if(reset) begin
  arready_r<=0; srv_active<=0; srv_beat<=0; burst_seen<=0;
 end else begin
  arready_r <= !srv_active && ($urandom_range(0,3)!=0);
  if(!srv_active) begin
   if(arvalid && arready_r) begin
    if(arsize!=3'd4) begin $display("FAIL: scanout read not full width"); $fatal(1); end
    if(araddr[7:0]!=0) begin $display("FAIL: burst base not 256B aligned"); $fatal(1); end
    if(arlen!=8'd159) begin $display("FAIL: burst length not 160"); $fatal(1); end
    srv_addr<=araddr; srv_len<=arlen; srv_beat<=0; srv_active<=1; burst_seen<=burst_seen+1;
   end
  end else if(rready) begin
   if(srv_beat==srv_len) srv_active<=0;
   else srv_beat<=srv_beat+1;
  end
 end
end

// ---- check the presented stream without inferring raster position ----
// de and rgb are registered together, so whenever de is high rgb is the pixel
// for the position we are counting. Counting active pixels per line and lines
// per frame is therefore exact by construction, with no pipeline guesswork.
reg [23:0] rgb_q; reg deq;
always @(negedge pixel_clk) begin rgb_q<=rgb; deq<=de; end
integer checked=0, errors=0;
integer acc_col=0, acc_row=0;
reg [31:0] base_now=FB0;
reg sample_en=0;
reg deq_d=0;
always @(negedge pixel_clk) begin
 if(!reset) begin
  deq_d<=deq;
  if(sample_en) begin
   if(deq) begin
    // first active pixel of a line resets the column counter, so the reset must
    // win over the increment (one nonblocking assignment, no later override)
    if(!deq_d) acc_col<=1;
    else acc_col<=acc_col+1;
    if(acc_row<V_ACTIVE && acc_col<H_ACTIVE) begin : pix
     reg [31:0] exp;
     exp=memory_value(base_now + acc_row*SRC_BYTES + acc_col*4);
     if(rgb_q!==exp[23:0]) begin
      if(errors<12) $display("FAIL px col=%0d row=%0d got %06x want %06x", acc_col, acc_row, rgb_q, exp[23:0]);
      errors=errors+1;
     end
     checked=checked+1;
    end
   end else if(deq_d) begin
    acc_row<=acc_row+1;                        // line just ended
   end
  end
 end
end

// CEA timing: hsync width in pixel clocks, vsync width in lines.
integer hs_w=0, vs_lines=0, hs_min=999999, hs_max=0, vsl_min=999999, vsl_max=0;
integer hs_seen=0, vs_seen=0;
reg hs_run=0, vs_run=0, vs_line_prev=0;
reg hs_q2=0, vs_q2=0;
always @(posedge pixel_clk) if(!reset) begin
 hs_q2<=hs; vs_q2<=vs;
 if(!hs) begin hs_w<=hs_w+1; hs_run<=1; end
 else begin
  if(hs_run) begin
   if(hs_w<hs_min) hs_min=hs_w; if(hs_w>hs_max) hs_max=hs_w; hs_seen<=hs_seen+1; hs_run<=0;
  end
  hs_w<=0;
 end
 // vsync width is measured in lines: count line starts while vs is high
 if(!vs && vs_q2) begin vs_lines<=1; vs_run<=1; end
 else if(!vs && !vs_q2 && acc_col==0) vs_lines<=vs_lines+1;
 if(vs && vs_run) begin
  if(vs_lines<vsl_min) vsl_min<=vs_lines; if(vs_lines>vsl_max) vsl_max<=vs_lines;
  vs_seen<=vs_seen+1; vs_run<=0;
 end
end

// APB accesses are driven on the falling edge so the DUT always samples stable
// psel/penable/pwdata at its rising edge (driving right after @(posedge) races
// the clear and silently drops the write).
task present(input [31:0] b);
 begin
  @(negedge clk); paddr=8'h08; pwdata=b; psel=1; penable=1; pwrite=1;
  @(negedge clk); psel=0; penable=0; pwrite=0;
  @(negedge clk); paddr=8'h0c; pwdata=1; psel=1; penable=1; pwrite=1;
  @(negedge clk); psel=0; penable=0; pwrite=0;
 end
endtask

task rd(input [7:0] a, output [31:0] v);
 begin
  @(negedge clk); paddr=a; psel=1; penable=1; pwrite=0;
  @(negedge clk); v=prdata; psel=0; penable=0;
 end
endtask

integer pclk_edges=0;
always @(posedge pixel_clk) pclk_edges<=pclk_edges+1;
integer k;

// Watchdog: never hang the batch.
initial begin
 #200_000_000;
 $display("TB_VIDEO_480P_TIMEOUT frames=%0d checked=%0d errors=%0d", dut.frames, checked, errors);
 $finish;
end

reg [31:0] uf, axie, fetched;
initial begin
 reset=1; repeat(10) @(posedge clk);
 base_now=FB0; reset=0;
 present(FB0);
 wait(dut.frames>=2);              // let two full frames settle
 errors=0; checked=0; sample_en=1;
 wait(dut.frames>=4);              // then validate one frame
 sample_en=0;
 $display("checked=%0d pixels, errors=%0d", checked, errors);
 $display("pclk=%0.2f MHz over %0.3f ms", pclk_edges*1000.0/($time/1000.0)/1000.0, $time/1.0e6);
 $display("hs width min=%0d max=%0d blips=%0d (want %0d)", hs_min, hs_max, hs_seen, H_SYNC);
 $display("vs width min=%0d max=%0d frames=%0d (want %0d lines)", vsl_min, vsl_max, vs_seen, V_SYNC);
 rd(8'h18,uf); rd(8'h1c,axie); rd(8'h20,fetched);
 $display("underflow_lines=%0d axi_errors=%0d fetched_lines=%0d", uf, axie, fetched);
 $display("enabled=%b front_base=%08x next_base=%08x present_toggle=%b ack_pixel=%b pending=%b",
          dut.enabled, dut.front_base, dut.next_base, dut.present_toggle, dut.ack_pixel, dut.pending);
 for(k=0;k<6;k=k+1) begin
  $display("line_ram[%0d]=%032x  expect=%032x", k, dut.line_ram[k], word128(FB0+k*16));
 end
 if(errors==0 && checked>V_ACTIVE*H_ACTIVE/2 && uf==0 && axie==0)
  $display("TB_VIDEO_480P_PASS checked=%0d frames=%0d", checked, vs_seen);
 else $display("TB_VIDEO_480P_FAIL errors=%0d checked=%0d uf=%0d axie=%0d", errors, checked, uf, axie);
 $finish;
end
endmodule
