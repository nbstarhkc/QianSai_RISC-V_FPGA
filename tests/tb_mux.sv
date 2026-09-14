`timescale 1ns/1ps
// Does the scanout get correct data while ANOTHER master hammers the same DDR
// port through axi_read_mux?
//
// tb_video1080 checks the scanout with the mux to itself; the engine tests check
// the engine alone. Neither covers the case the board actually shows: many sprites
// -> constant engine read traffic -> the scanout's row bursts share the port. If
// the arbitration lets a scanout burst take the wrong data, a row gets wrong pixels
// (a bar) and NO counter notices, because the read still completes structurally
// (underflow counts missing lines, not wrong ones).
//
// The slave models the real SoC port: address advances a full 16 bytes per beat
// regardless of size. The other master issues back-to-back read bursts the whole
// time. The scanout's emitted pixels are compared, through its 2x upscale, against
// the framebuffer contents the test wrote.
module tb_mux;
localparam W=960, H=540, STRIDE=3840;
localparam FB0=32'h00100000;
localparam H_ACTIVE=1920, H_TOTAL=2200, V_ACTIVE=1080, V_TOTAL=1125;

integer errors=0;
reg clk=0, pixel_clk=0, reset=1;
always #5 clk=~clk;
always #3.366 pixel_clk=~pixel_clk;

// ---------------------------------------------------------------- DDR contents
localparam DBW=1<<23;                       // bytes modelled
reg [127:0] mem [0:DBW/16-1];
function [127:0] line_at(input [31:0] addr);   // 16-byte aligned line
 reg [31:0] a;
 begin a={addr[31:4],4'b0}; line_at=mem[(a>>4)%(DBW/16)]; end
endfunction
reg [127:0] put_cur;
reg [31:0]  put_lane;
task put32(input [31:0] addr, input [31:0] v);
 begin
  put_lane = {30'b0,addr[3:2]} << 5;                 // bit offset of the lane
  put_cur  = mem[(addr>>4)%(DBW/16)];
  // clear the lane then OR in the new value, via variable shifts (allowed)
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
 .m_addr(m_addr),.m_len(m_len),.m_size(m_size),.m_valid(m_valid),.m_ready(m_ready),
 .m_data(m_data),.m_resp(m_resp),.m_last(m_last),.m_rvalid(m_rvalid),.m_rready(m_rready));

// -------------------------------------------------- slave: 16 B/beat, random gaps
reg [1:0] sst=0;
reg [31:0] saddr;
reg [7:0] slen, scnt;
reg [127:0] sword;
reg srv=0;
reg [7:0] seed=8'h9e;
always @(posedge clk) seed<={seed[6:0],seed[7]^seed[5]^seed[1]};
assign m_ready = (sst==0) && (seed[1:0]!=2'b00);
assign m_data  = sword;
assign m_resp  = 2'b00;
assign m_last  = srv && (scnt==slen);
assign m_rvalid= srv;
always @(posedge clk) begin
 if(reset) begin sst<=0; srv<=0; scnt<=0; end
 else case(sst)
  0: if(m_valid && m_ready) begin saddr<=m_addr; slen<=m_len; scnt<=0; sst<=1; end
  1: begin sword<=line_at(saddr); srv<=1; sst<=2; end
  2: if(m_rvalid && m_rready) begin
      saddr<=saddr+32'd16;         // real port: full width per beat
      if(scnt==slen) begin srv<=0; sst<=0; end
      else scnt<=scnt+1;
     end
 endcase
end

// ------------------------------------------------ the competing master: bursts
integer aburst=0;
always @(posedge clk) if(!reset) begin
 if(!a_valid) begin
  // keep the port busy: always ask for a fresh 16-beat burst elsewhere
  a_addr <= 32'h00200000 + ((aburst%64)*256);
  a_len  <= 8'd15;
  a_valid<= 1'b1;
  a_rready<=1'b1;
 end else if(a_ready) begin
  a_valid<=1'b0;
 end
 if(a_rvalid && a_rready && a_last) begin aburst<=aburst+1; end
end

// ------------------------------------------------------------- scanout checker
// Model the framebuffer the test wrote; walk the emitted raster and compare.
integer cap_col=0, cap_row=0, checked=0, mism=0;
reg cap_en=0;
reg [23:0] rgb_q; reg de_q;
always @(negedge pixel_clk) begin rgb_q<=rgb; de_q<=de; end
function [31:0] expect_at(input integer col, input integer row);
 integer sx, sy;
 begin
  sx=col>>1; sy=row>>1;
  expect_at=get32(FB0 + sy*STRIDE + sx*4);
 end
endfunction
always @(negedge pixel_clk) begin
 if(cap_en) begin
  if(!de_q) cap_col<=0;
  else begin
   if(cap_row<V_ACTIVE && cap_col<H_ACTIVE) begin : chk
    reg [31:0] expw;
    expw = expect_at(cap_col,cap_row);
    if(rgb_q!==expw[23:0]) begin
     if(mism<10) $display("MISMATCH col=%0d row=%0d got %06x want %06x",
                          cap_col,cap_row,rgb_q,expw[23:0]);
     mism<=mism+1;
    end
    checked<=checked+1;
   end
   cap_col<=cap_col+1;
   if(cap_col==H_ACTIVE-1) begin cap_col<=0; cap_row<=cap_row+1; end
  end
 end
end

integer frames=0, x, y;
reg [31:0] pat_v;
always @(negedge pixel_clk) if(de_q && cap_col==0 && cap_en) frames<=frames+1;

task present_fb(input [31:0] fb);
 begin
  paddr=8'h08; pwdata=fb; psel=1; penable=1; pwrite=1; @(posedge clk);
  psel=0; penable=0; pwrite=0; @(posedge clk);
  paddr=8'h0c; pwdata=1; psel=1; penable=1; pwrite=1; @(posedge clk);
  psel=0; penable=0; pwrite=0; @(posedge clk);
 end
endtask

initial begin
 for(x=0;x<DBW/16;x=x+1) mem[x]=0;
 // a framebuffer with a recognisable pattern so a wrong read is obvious
 for(y=0;y<H;y=y+1)
  for(x=0;x<W;x=x+1) begin
   if(((x>>5)+(y>>5))%2==0) pat_v = 32'hff101010 | ((x[7:0])<<8);
   else                     pat_v = 32'hff808080 | ((y[7:0])<<16);
   put32(FB0 + y*STRIDE + x*4, pat_v);
  end
 // also give the competing master some data to read (different region)
 for(x=0;x<30000;x=x+1) mem[x+ (32'h00200000>>4)] = {4{x}};

 reset=1; repeat(4) @(posedge clk); reset=0; repeat(4) @(posedge clk);
 @(negedge clk); present_fb(FB0);
 repeat(3000) @(posedge clk);
 cap_en=1; cap_row=0; cap_col=0; checked=0; mism=0; frames=0;
 wait(frames>=3);
 cap_en=0;
 $display("checked=%0d mismatches=%0d", checked, mism);
 if(mism==0 && checked>0) $display("TB_MUX_PASS");
 else                     $display("TB_MUX_FAIL mism=%0d", mism);
 $finish;
end
initial begin #6000000; $display("TB_MUX_TIMEOUT mism=%0d checked=%0d",mism,checked); $finish; end
endmodule
