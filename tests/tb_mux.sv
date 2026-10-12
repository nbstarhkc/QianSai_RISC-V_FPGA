`timescale 1ns/1ps
// Does the scanout get correct data while ANOTHER master hammers the same DDR
// port through the THREE-port axi_read_mux (a=blitter, b=scanout, c=fetch)?
//
// Matches the CURRENT video_scanout: 1280x720 TMDS out of a 640x360 framebuffer
// (2x upscale), 32-beat / 512-byte bursts, 5 bursts per 2560-byte row. The slave
// is strictly serial (one burst at a time, random AR gaps), exactly like the
// behavioural model of the real SoC port. The competing blitter issues
// back-to-back 16-beat bursts forever. Each scanout-completed source row is
// compared pixel-by-pixel against the framebuffer the test wrote; a mis-routed
// or starved fetch shows up as wrong pixels or an underflow/error counter.
module tb_mux;
localparam W=640, H=360, STRIDE=2560;
localparam FB0=32'h00100000;
localparam H_ACTIVE=1280, H_TOTAL=1650, V_ACTIVE=720, V_TOTAL=750;

integer errors=0;
reg clk=0, pixel_clk=0, reset=1;
always #5 clk=~clk;
always #6.734 pixel_clk=~pixel_clk;   // 720p60 TMDS ~74.25 MHz

// ---------------------------------------------------------------- DDR contents
localparam DBW=1<<22;                       // 4 MiB modelled
reg [127:0] mem [0:DBW/16-1];
function [127:0] line_at(input [31:0] addr);   // 16-byte aligned line
 reg [31:0] a;
 begin a={addr[31:4],4'b0}; line_at=mem[(a>>4)%(DBW/16)]; end
endfunction
reg [127:0] put_cur;
reg [31:0]  put_lane;
task put32(input [31:0] addr, input [31:0] v);
 begin
  put_lane = {30'b0,addr[3:2]} << 5;
  put_cur  = mem[(addr>>4)%(DBW/16)];
  put_cur  = (put_cur & ~(128'hffffffff << put_lane)) | ({96'b0,v} << put_lane);
  mem[(addr>>4)%(DBW/16)] = put_cur;
 end
endtask
function [31:0] get32(input [31:0] addr);
 reg [127:0] w;
 begin w=mem[(addr>>4)%(DBW/16)]; get32=w[(addr[3:2])*32 +: 32]; end
endfunction

// ------------------------------------------------------------------ scanout
wire [31:0] v_araddr; wire [7:0] v_arlen; wire [2:0] v_arsize;
wire v_arvalid; wire v_arready;
wire [127:0] v_rdata; wire [1:0] v_rresp; wire v_rlast, v_rvalid, v_rready;
reg [7:0] paddr=0; reg psel=0,penable=0,pwrite=0; reg [31:0] pwdata=0;
wire [31:0] v_prdata; wire v_pslverr;
wire [23:0] rgb; wire hs,vs,de;

// ------------------------------------------------------------------ the mux
wire [31:0] m_addr; wire [7:0] m_len; wire [2:0] m_size;
wire m_valid; wire [127:0] m_data; wire [1:0] m_resp;
wire m_last, m_rvalid, m_rready;
reg  m_ready;

// ------------------------------------------------- another read master (engine)
reg  [31:0] a_addr=32'h00200000; reg [7:0] a_len=8'd15;
reg  a_valid=0; wire a_ready;
wire [127:0] a_data; wire [1:0] a_resp; wire a_last, a_rvalid;
reg  a_rready=0;

video_scanout u_video(
 .clk(clk),.reset(reset),.ddr_ready(1'b1),
 .pixel_clk(pixel_clk),.video_locked(1'b1),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
 .prdata(v_prdata),.pslverror(v_pslverr),
 .araddr(v_araddr),.arlen(v_arlen),.arsize(v_arsize),.arvalid(v_arvalid),.arready(v_arready),
 .rdata(v_rdata),.rresp(v_rresp),.rlast(v_rlast),.rvalid(v_rvalid),.rready(v_rready),
 .rgb(rgb),.hs(hs),.vs(vs),.de(de));

axi_read_mux u_mux(
 .clk(clk),.reset(reset),
 .a_addr(a_addr),.a_len(a_len),.a_size(3'd4),.a_valid(a_valid),.a_ready(a_ready),
 .a_data(a_data),.a_resp(a_resp),.a_last(a_last),.a_rvalid(a_rvalid),.a_rready(a_rready),
 .b_addr(v_araddr),.b_len(v_arlen),.b_size(v_arsize),.b_valid(v_arvalid),.b_ready(v_arready),
 .b_data(v_rdata),.b_resp(v_rresp),.b_last(v_rlast),.b_rvalid(v_rvalid),.b_rready(v_rready),
 .c_addr(32'h0),.c_len(8'd0),.c_size(3'd0),.c_valid(1'b0),.c_ready(),
 .c_data(),.c_resp(),.c_last(),.c_rvalid(),.c_rready(1'b0),
 .m_addr(m_addr),.m_len(m_len),.m_size(m_size),.m_valid(m_valid),.m_ready(m_ready),
 .m_data(m_data),.m_resp(m_resp),.m_last(m_last),.m_rvalid(m_rvalid),.m_rready(m_rready),
 .depth_limit_i(4'd0),.cnt_o()); // 0 = legacy DEPTH cap; new probe ports must be tied

// -------------------------------------------------- slave: 16 B/beat, random gaps,
// strictly serial (one burst in flight at a time); length comes from the accepted AR.
reg [1:0] sst=0;
reg [31:0] saddr;
reg [7:0] slen, scnt;
reg srv=0;
reg [7:0] seed=8'h9e;
always @(posedge clk) seed<={seed[6:0],seed[7]^seed[5]^seed[1]};
assign m_ready = (sst==0) && (seed[1:0]!=2'b00);
// Each beat reads a fresh 16-byte slice at base + beat*16, like the real DDR port.
assign m_data  = srv ? line_at(saddr + ({24'b0,scnt}<<4)) : 128'b0;
assign m_resp  = 2'b00;
assign m_last  = srv && (scnt==slen);
assign m_rvalid= srv;
always @(posedge clk) begin
 if(reset) begin sst<=0; srv<=0; scnt<=0; end
 else case(sst)
  0: if(m_valid && m_ready) begin saddr<=m_addr; slen<=m_len; scnt<=0; sst<=1; end
  1: begin srv<=1; sst<=2; end
  2: if(m_rvalid && m_rready) begin
      if(scnt==slen) begin srv<=0; sst<=0; end
      else scnt<=scnt+1;
     end
 endcase
end

// ------------------------------------------------ the competing master: bursts
integer aburst=0;
always @(posedge clk) if(!reset) begin
 if(!a_valid) begin
  a_addr <= 32'h00200000 + ((aburst%64)*256);
  a_len  <= 8'd15;
  a_valid<= 1'b1;
  a_rready<=1'b1;
 end else if(a_ready) begin
  a_valid<=1'b0;
 end
 if(a_rvalid && a_rready && a_last) begin aburst<=aburst+1; end
end

// ---------------- per-row pixel verification: as each scanout row completes in
// the clk domain, its 160-beat line buffer is compared against the framebuffer.
integer na=0, nb=0;
always @(posedge clk) begin if(!reset) begin if(a_ready) na<=na+1; if(v_arready) nb<=nb+1; end end
reg ct_q=0; integer rowchk=0, rowbad=0;
integer rb, rlane; reg [9:0] crow; reg [127:0] rw; reg [31:0] rpx, rex;
always @(posedge clk) begin
 ct_q<=u_video.complete_toggle;
 if(!reset && u_video.complete_toggle!==ct_q && u_video.complete_ok) begin
  crow=u_video.complete_row;
  for(rb=0;rb<160;rb=rb+1) begin
   rw=u_video.line_ram[{crow[1:0],rb[7:0]}];
   for(rlane=0;rlane<4;rlane=rlane+1) begin
    rpx=rw[rlane*32 +: 32];
    rex=get32(FB0 + crow*STRIDE + (rb*4+rlane)*4);
    if(rpx[23:0]!==rex[23:0]) begin
     if(rowbad<8) $display("ROWPIX row=%0d x=%0d got %06x want %06x",
                          crow,rb*4+rlane,rpx[23:0],rex[23:0]);
     rowbad=rowbad+1;
    end
   end
  end
  rowchk=rowchk+1;
 end
end

task apb_wr(input [7:0] a, input [31:0] d);
 begin
  paddr=a; pwdata=d; pwrite=1; psel=1; penable=0; @(posedge clk);  // setup
  penable=1;                                 @(posedge clk);       // access
  psel=0; penable=0; pwrite=0;              @(posedge clk);
 end
endtask
task present_fb(input [31:0] fb);
 begin
  apb_wr(8'h08,fb); apb_wr(8'h0c,32'h1);
 end
endtask

integer x, y;
reg [31:0] pat_v;
initial begin
 for(x=0;x<DBW/16;x=x+1) mem[x]=0;
 for(y=0;y<H;y=y+1)
  for(x=0;x<W;x=x+1) begin
   if(((x>>5)+(y>>5))%2==0) pat_v = 32'hff101010 | ((x[7:0])<<8);
   else                     pat_v = 32'hff808080 | ((y[7:0])<<16);
   put32(FB0 + y*STRIDE + x*4, pat_v);
  end
 for(x=0;x<30000;x=x+1) mem[x+(32'h00200000>>4)] = {4{x}};

 reset=1; repeat(6) @(posedge clk); reset=0; repeat(6) @(posedge clk);
 @(negedge clk); present_fb(FB0);

 // enable latches at the next frame boundary (~one full frame after reset)
 while(!u_video.enabled) @(posedge clk);
 $display("scanout enabled at t=%0t, engine ARs so far=%0d", $time, na);
 while(rowchk<40) @(posedge clk);
 repeat(200) @(posedge clk);
 $display("rows checked=%0d bad=%0d underflows=%0d errors=%0d engineAR=%0d scanAR=%0d",
          rowchk,rowbad,u_video.underflows,u_video.errors,na,nb);
 if(rowchk>=40 && rowbad==0 && u_video.underflows==0 && u_video.errors==0)
   $display("TB_MUX_PASS");
 else
   $display("TB_MUX_FAIL rowbad=%0d uf=%0d err=%0d",rowbad,u_video.underflows,u_video.errors);
 $finish;
end
initial begin #60000000; $display("TB_MUX_TIMEOUT rows=%0d enabled=%0d",rowchk,u_video.enabled); $finish; end
endmodule




