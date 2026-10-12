`timescale 1ns/1ps
// INTEGRATION test: the WHOLE display datapath on one DDR port.
//
// Check framebuffer reads/writes while scanout reads the front buffer through
// the same mux. The render-target bypass is tested separately.
//
//   blit_dma --(32-bit AXI)--> axi_bridge_128 --(128-bit AXI)--> axi_read_mux.a
//   video_scanout -----------------------(128-bit AXI)--------> axi_read_mux.b
//   axi_read_mux -------------------------------------------> DDR slave
//   blit_dma writes ----------------------------------------> DDR slave (AW/W)
//
// The DDR slave deliberately models the REAL SoC quirk discovered on board:
// it ignores awsize/arsize and advances the address a full 16 bytes per beat, so
// the bridge must be the only thing doing the width conversion.
//
// The check: fill a framebuffer with a known background, then blend a 32x32
// sprite at a series of x positions while the scanout streams. The scanout's
// emitted pixels are compared, through the 2x upscale, against an exact software
// model of the same blend. Any corruption from the arbitration/interleaving shows
// up as a specific wrong pixel, reported with its column.
module tb_integration;
localparam W=640, H=360, STRIDE=2560;
localparam FB0=32'h00100000, FB1=32'h00200000;
localparam BG=32'hff0e1218;

integer errors=0;
reg clk=0, pixel_clk=0, reset=1;
always #5 clk=~clk;                  // 100 MHz core
always #6.734 pixel_clk=~pixel_clk;  // 74.25 MHz pixel clock

// ------------------------------------------------------------------ DDR slave
localparam DB=1<<22;                 // 4 MiB includes both buffers and TILES
reg [127:0] dmem [0:DB/16-1];

// read side
reg [1:0]  r_state=0;
reg [31:0] r_addr;
reg [7:0]  r_beats, r_left;
reg [127:0] r_word;
reg        r_valid;
// write side
reg        w_active=0;
reg [31:0] w_addr;
reg [7:0]  w_beats, w_left;
reg [127:0] w_data;
reg [15:0]  w_strb;
reg        w_pend;

// mux side
wire [31:0] m_addr; wire [7:0] m_len; wire [2:0] m_size;
wire m_valid; reg m_ready; wire [127:0] m_data; wire [1:0] m_resp;
wire m_last; wire m_rvalid; wire m_rready;

// blit engine side
wire [31:0] d_awaddr; wire [7:0] d_awlen; wire d_awvalid; wire d_awready;
wire [31:0] d_wdata; wire [3:0] d_wstrb; wire d_wlast, d_wvalid; wire d_wready;
wire [1:0] d_bresp; wire d_bvalid; wire d_bready;
wire [31:0] d_araddr; wire [7:0] d_arlen; wire d_arvalid; wire d_arready;
wire [31:0] d_rdata; wire [1:0] d_rresp; wire d_rlast, d_rvalid; wire d_rready;
// bridge side (full width)
wire [31:0] b_awaddr; wire [7:0] b_awlen; wire [2:0] b_awsize; wire b_awvalid; wire b_awready;
wire [127:0] b_wdata; wire [15:0] b_wstrb; wire b_wlast, b_wvalid; wire b_wready;
wire [1:0] b_bresp; wire b_bvalid; wire b_bready;
wire [31:0] b_araddr; wire [7:0] b_arlen; wire [2:0] b_arsize; wire b_arvalid; wire b_arready;
wire [127:0] b_rdata; wire [1:0] b_rresp; wire b_rlast, b_rvalid; wire b_rready;

// scanout AXI
wire [31:0] v_araddr; wire [7:0] v_arlen; wire [2:0] v_arsize;
wire v_arvalid; wire v_arready;
wire [127:0] v_rdata; wire [1:0] v_rresp; wire v_rlast, v_rvalid; wire v_rready;

// APB
reg  [15:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] d_prdata, v_prdata;
wire d_pslverr, v_pslverr, d_irq;
wire video_sel = paddr[15:8]==8'h01;

// scanout video out
wire [23:0] rgb; wire hs, vs, de;

blit_dma u_dma(
 .clk(clk),.reset(reset),.ddr_ready(1'b1),
 .paddr(paddr),.psel(psel && !video_sel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
 .prdata(d_prdata),.pready(),.pslverror(d_pslverr),.irq(d_irq),
 .m_awaddr(d_awaddr),.m_awlen(d_awlen),.m_awvalid(d_awvalid),.m_awready(d_awready),
 .m_wdata(d_wdata),.m_wstrb(d_wstrb),.m_wlast(d_wlast),.m_wvalid(d_wvalid),.m_wready(d_wready),
 .m_bresp(d_bresp),.m_bvalid(d_bvalid),.m_bready(d_bready),
 .m_araddr(d_araddr),.m_arlen(d_arlen),.m_arvalid(d_arvalid),.m_arready(d_arready),
 .m_rdata(d_rdata),.m_rresp(d_rresp),.m_rlast(d_rlast),.m_rvalid(d_rvalid),.m_rready(d_rready));

axi_bridge_128 u_bridge(
 .clk(clk),.reset(reset),
 .e_awaddr(d_awaddr),.e_awlen(d_awlen),.e_awvalid(d_awvalid),.e_awready(d_awready),
 .e_wdata(d_wdata),.e_wstrb(d_wstrb),.e_wlast(d_wlast),.e_wvalid(d_wvalid),.e_wready(d_wready),
 .e_bresp(d_bresp),.e_bvalid(d_bvalid),.e_bready(d_bready),
 .e_araddr(d_araddr),.e_arlen(d_arlen),.e_arvalid(d_arvalid),.e_arready(d_arready),
 .e_rdata(d_rdata),.e_rresp(d_rresp),.e_rlast(d_rlast),.e_rvalid(d_rvalid),.e_rready(d_rready),
 .s_awaddr(b_awaddr),.s_awlen(b_awlen),.s_awsize(b_awsize),.s_awvalid(b_awvalid),.s_awready(b_awready),
 .s_wdata(b_wdata),.s_wstrb(b_wstrb),.s_wlast(b_wlast),.s_wvalid(b_wvalid),.s_wready(b_wready),
 .s_bresp(b_bresp),.s_bvalid(b_bvalid),.s_bready(b_bready),
 .s_araddr(b_araddr),.s_arlen(b_arlen),.s_arsize(b_arsize),.s_arvalid(b_arvalid),.s_arready(b_arready),
 .s_rdata(b_rdata),.s_rresp(b_rresp),.s_rlast(b_rlast),.s_rvalid(b_rvalid),.s_rready(b_rready));

axi_read_mux u_mux(
 .clk(clk),.reset(reset),
 .a_addr(b_araddr),.a_len(b_arlen),.a_size(b_arsize),.a_valid(b_arvalid),.a_ready(b_arready),
 .a_data(b_rdata),.a_resp(b_rresp),.a_last(b_rlast),.a_rvalid(b_rvalid),.a_rready(b_rready),
 .b_addr(v_araddr),.b_len(v_arlen),.b_size(v_arsize),.b_valid(v_arvalid),.b_ready(v_arready),
 .b_data(v_rdata),.b_resp(v_rresp),.b_last(v_rlast),.b_rvalid(v_rvalid),.b_rready(v_rready),
 .c_addr(32'h0),.c_len(8'd0),.c_size(3'd0),.c_valid(1'b0),.c_ready(),
 .c_data(),.c_resp(),.c_last(),.c_rvalid(),.c_rready(1'b0),
 .m_addr(m_addr),.m_len(m_len),.m_size(m_size),.m_valid(m_valid),.m_ready(m_ready),
 .m_data(m_data),.m_resp(m_resp),.m_last(m_last),.m_rvalid(m_rvalid),.m_rready(m_rready),
 .depth_limit_i(4'd0),.cnt_o()); // 0 = legacy DEPTH cap; new probe ports must be tied

video_scanout u_video(
 .clk(clk),.reset(reset),.ddr_ready(1'b1),
 .pixel_clk(pixel_clk),.video_locked(1'b1),
 .paddr(paddr[7:0]),.psel(psel && video_sel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
 .prdata(v_prdata),.pslverror(v_pslverr),
 .araddr(v_araddr),.arlen(v_arlen),.arsize(v_arsize),.arvalid(v_arvalid),.arready(v_arready),
 .rdata(v_rdata),.rresp(v_rresp),.rlast(v_rlast),.rvalid(v_rvalid),.rready(v_rready),
 .rgb(rgb),.hs(hs),.vs(vs),.de(de));

// ---------------- DDR slave: 16 B/beat regardless of size, with latency --------
integer rlat=0;
assign m_ready = (r_state==0);
assign m_data  = r_word;
assign m_resp  = 2'b00;
assign m_last  = r_valid && (r_left==8'd1);
assign m_rvalid= r_valid;

always @(posedge clk) begin
 if(reset) begin r_state<=0; r_valid<=0; rlat<=0; w_active<=0; w_pend<=0; end
 else begin
  if(rlat<3) rlat<=rlat+1;
  case(r_state)
   0: if(m_valid && m_ready) begin
       r_addr<=m_addr; r_beats<=m_len; r_left<=m_len+8'd1; r_state<=1; rlat<=0;
      end
   1: if(rlat>=2) begin r_word<=dmem[(r_addr>>4)%(DB/16)]; r_valid<=1; r_state<=2; end
   2: if(m_rvalid && m_rready) begin
       r_addr<=r_addr+32'd16;              // full width per beat: the real quirk
       if(r_left==8'd1) begin r_valid<=0; r_state<=0; end
       else begin r_left<=r_left-8'd1;r_word<=dmem[((r_addr+16)>>4)%(DB/16)];end
      end
  endcase
  // write: model the real port, 16 B per accepted beat
  if(!w_active && b_awvalid) begin w_addr<=b_awaddr; w_beats<=b_awlen; w_left<=b_awlen+8'd1; w_active<=1; end
  if(w_active && b_wvalid && b_wready) begin
   w_data<=b_wdata; w_strb<=b_wstrb;
   begin : mwrite
    reg [127:0] cur; reg [127:0] nw;
    cur = dmem[(w_addr>>4)%(DB/16)];
    for(integer i=0;i<16;i=i+1) if(b_wstrb[i]) cur[i*8 +: 8] = b_wdata[i*8 +: 8];
    dmem[(w_addr>>4)%(DB/16)] <= cur;
   end
   w_addr<=w_addr+32'd16;
   if(w_left==8'd1) begin w_active<=0; w_pend<=1; end
   else w_left<=w_left-8'd1;
  end
  if(w_pend) w_pend<=0;
 end
end
assign b_awready = !w_active;
assign b_wready  = w_active && !w_pend;
assign b_bvalid  = w_pend;
assign b_bresp   = 2'b00;

// ---------------- APB helpers ----------------
task wr(input [15:0] a, input [31:0] d);
 begin
  @(negedge clk); paddr=a; pwdata=d; psel=1; pwrite=1; penable=0;
  @(negedge clk); penable=1;
  @(posedge clk);
  if(video_sel?v_pslverr:d_pslverr)$fatal(1,"APB write rejected addr=%h",a);
  @(negedge clk); psel=0; penable=0; pwrite=0;
 end
endtask
task wait_done;
 integer t; reg [31:0] st;
 begin
  t=0; st=0;
  while(!st[1] && t<400000) begin
   @(negedge clk); paddr=16'h04; psel=1; pwrite=0; penable=0;
   @(negedge clk); penable=1; @(posedge clk); st=d_prdata;
   @(negedge clk); psel=0; penable=0; t=t+1;
  end
  if(!st[1])$fatal(1,"blit timeout");
 end
endtask
task present_buf(input [31:0] fb);
 begin
  wait(!u_video.pending);
  wr(16'h0108,fb);
  wr(16'h010c,1);
  wait(!u_video.pending);
  $display("Presented %h at %0t",fb,$time);
 end
endtask

// ---------------- the sprite pattern in DDR + golden blend -------------------
// Sprite ROM at TILES: 32x32 ARGB with a deterministic pattern.
localparam TILES=32'h00360000;
reg [31:0] spx [0:1023];
initial begin
 for(integer i=0;i<1024;i=i+1) begin
  integer r,g,b,a;
  r=(i*7)&255; g=(i*13)&255; b=(i*29)&255; a=(i%97==0)?0:(((i*3)&15)==0?128:255);
  spx[i]={a[7:0],r[7:0],g[7:0],b[7:0]};
 end
end
function [31:0] blend(input [31:0] f, input [31:0] bg);
 reg [7:0] a, ia,red,green,blue; reg [15:0] s0,s1,s2;
 begin
  a=f[31:24];
  if(a>=255) blend=f;
  else if(a==8'd0) blend=bg;
  else begin
   ia=8'hff-a;
   s0=f[23:16]*a+bg[23:16]*ia; s1=f[15:8]*a+bg[15:8]*ia; s2=f[7:0]*a+bg[7:0]*ia;
   red=(s0+(s0>>8)+16'd1)>>8;green=(s1+(s1>>8)+16'd1)>>8;blue=(s2+(s2>>8)+16'd1)>>8;
   blend={8'hff,red,green,blue};
  end
 end
endfunction

// ---------------- scanout capture (2x upscale, compare to model) -------------
integer cap_col=0, cap_row=0, checked=0;
reg cap_en=0;
reg [31:0] golden[0:W*H-1];
integer sprite_x=0, sprite_y=100;
always @(negedge pixel_clk) begin
 if(cap_en) begin
  if(!de) begin cap_col<=0; end
  else begin
   if(cap_row<2*H && cap_col<2*W) begin : chk
    integer sy, sx; reg [31:0] exp;
    sy=cap_row>>1; sx=cap_col>>1;
    exp=golden[sy*W+sx];
    if(rgb!==exp[23:0]) begin
     if(errors<20) $display("MISMATCH col=%0d row=%0d got %06x want %06x (sprite_x=%0d)",
                            cap_col, cap_row, rgb, exp[23:0], sprite_x);
     errors=errors+1;
    end
    checked=checked+1;
   end
   cap_col<=cap_col+1;
   if(cap_col==2*W-1) begin
    cap_row<=cap_row+1;cap_col<=0;
    if(cap_row==2*H-1)cap_en<=0;
   end
  end
 end
end

task draw_sprite(input integer x, input integer y);
 begin
  wr(16'h0c,3);                      // blend
  wr(16'h10,TILES);                  // src
  wr(16'h14,FB1+y*STRIDE+x*4);       // draw into the back buffer
  wr(16'h18,32); wr(16'h1c,32);
  wr(16'h20,128); wr(16'h24,STRIDE);
  wr(16'h28,0);
  wr(16'h40,32'h00ff00ff); wr(16'h44,1);
  wr(16'h08,1);
  wait_done;
 end
endtask

integer t_x;
initial begin
 // ---- build the sprite ROM and both framebuffers in the modelled DDR ----
 for(integer i=0;i<DB/16;i=i+1) dmem[i]=0;
 for(integer i=0;i<W*H;i=i+1)golden[i]=BG;
 // ROM words: 4 pixels per 128-bit line, starting at TILES (after the clear)
 for(integer i=0;i<256;i=i+1) begin : romfill
  dmem[((TILES>>4)+i)%(DB/16)] = {spx[i*4+3], spx[i*4+2], spx[i*4+1], spx[i*4+0]};
 end
 // background fill of both framebuffers, done through the engine (fill op)
 @(negedge clk); reset=0; @(posedge clk);
 repeat(4) @(posedge clk);

 // fill FB0 and FB1 with the background colour
 wr(16'h0c,1); wr(16'h14,FB0); wr(16'h18,W); wr(16'h1c,H);
 wr(16'h24,STRIDE); wr(16'h28,BG); wr(16'h08,1); wait_done;
 $display("Framebuffers filled at %0t",$time);
 wr(16'h0c,1); wr(16'h14,FB1); wr(16'h18,W); wr(16'h1c,H);
 wr(16'h24,STRIDE); wr(16'h28,BG); wr(16'h08,1); wait_done;

 // sanity: the sprite ROM made it into DDR
 for(integer i=0;i<8;i=i+1) begin : romchk
  reg [31:0] got;
  got = dmem[((TILES>>4)+(i/4))%(DB/16)][(i%4)*32 +: 32];
  if(got !== spx[i]) $display("ROM write mismatch at %0d got %08x want %08x", i, got, spx[i]);
 end

 // present FB0 and let the scanout settle
 present_buf(FB0);
 repeat(200000) @(posedge pixel_clk);

 // Exercise every start lane and overlapping alpha while scanout reads FB0.
 // Compare a full 1280x720 frame after presenting the completed FB1.
 for(t_x=0;t_x<12;t_x=t_x+1) begin
  integer pos; pos = t_x*7;          // x positions covering all mod-4 lanes
  sprite_x = pos;
  draw_sprite(pos, 100);
  for(integer y=0;y<32;y=y+1)for(integer x=0;x<32;x=x+1)
   golden[(100+y)*W+pos+x]=blend(spx[y*32+x],golden[(100+y)*W+pos+x]);
 end
 present_buf(FB1);
 wait(u_video.front_base==FB1);
 @(negedge pixel_clk);
 while(u_video.x!=0||u_video.y!=0)@(negedge pixel_clk);
 cap_en=1;cap_row=0;cap_col=0;checked=0;
 wait(!cap_en);
 if(checked!=1280*720)$fatal(1,"incomplete scanout audit: %0d",checked);
 if(errors)$fatal(1,"integration pixel errors=%0d",errors);
 if(u_video.errors||u_video.underflows)$fatal(1,"scanout error or underflow");
 $display("TB_INTEGRATION_PASS checked=%0d",checked);
 $finish;
end
initial begin #80000000;$fatal(1,"integration timeout errors=%0d checked=%0d",errors,checked);end
endmodule
