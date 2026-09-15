`timescale 1ns/1ps
module tb_video;
reg clk=0, pixel_clk=0, reset=1;
always #5 clk=~clk;
always #20 pixel_clk=~pixel_clk;
reg [7:0] paddr=0;
reg psel=0,penable=0,pwrite=0;
reg [31:0] pwdata=0;
reg render_fire=0;
reg [31:0] render_address=0;
wire [31:0] prdata;
wire pslverror;
wire [31:0] va,vd;
wire [7:0] vl;
wire vv,vr,vlast,vrvalid,vrr;
wire [1:0] vresp;
wire [23:0] rgb;
wire hs,vs,de;
video_scanout dut(.clk(clk),.reset(reset),.ddr_ready(1'b1),.pixel_clk(pixel_clk),.video_locked(1'b1),
 .render_aw_fire(render_fire),.render_awaddr(render_address),.render_awlen(8'd127),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),.prdata(prdata),.pslverror(pslverror),
 .araddr(va),.arlen(vl),.arvalid(vv),.arready(vr),.rdata(vd),.rresp(vresp),.rlast(vlast),.rvalid(vrvalid),.rready(vrr),
 .rgb(rgb),.hs(hs),.vs(vs),.de(de));
reg [31:0] da=32'h360000;
wire dr;
wire [31:0] dd;
wire [1:0] dp;
wire dl,dv;
reg drequest=0;
reg dreading=0;
integer dbeat=0,dcompleted=0;
wire [31:0] ma;
wire [7:0] ml;
wire mv,mrr;
reg mr=0;
reg [31:0] md=0;
reg mlast=0,mrv=0;
axi_read_mux mux(.clk(clk),.reset(reset),
 .a_addr(da),.a_len(8'd15),.a_valid(drequest),.a_ready(dr),.a_data(dd),.a_resp(dp),.a_last(dl),.a_rvalid(dv),.a_rready(1'b1),
 .b_addr(va),.b_len(vl),.b_valid(vv),.b_ready(vr),.b_data(vd),.b_resp(vresp),.b_last(vlast),.b_rvalid(vrvalid),.b_rready(vrr),
 .m_addr(ma),.m_len(ml),.m_valid(mv),.m_ready(mr),.m_data(md),.m_resp(2'b0),.m_last(mlast),.m_rvalid(mrv),.m_rready(mrr));
function [31:0] memory_value(input [31:0] addr);
 memory_value=32'hff000000|((addr^(addr>>8))&32'h00ffffff);
endfunction
integer remain=0;
reg [31:0] bus_addr;
always @(posedge clk) begin
 if(reset) begin mr<=0;mrv<=0;remain<=0;drequest<=0;dreading<=0; end
 else begin
  mr<=remain==0 && !mrv && ($urandom_range(0,3)!=0);
  if(mv && mr) begin
   if(ma[11:0]+(ml+1)*4>4096) $fatal(1,"burst crosses 4KB");
   bus_addr<=ma; remain<=ml+1; mr<=0;
  end
  if(mrv && mrr) begin mrv<=0; remain<=remain-1; bus_addr<=bus_addr+4; end
  if(!mrv && remain>0 && $urandom_range(0,3)!=0) begin
   md<=memory_value(bus_addr); mlast<=remain==1; mrv<=1;
  end
  if(!drequest && !dreading) drequest<=1;
  if(drequest && dr) begin drequest<=0;dreading<=1;dbeat<=0;end
  if(dv) begin
   if(dd!==memory_value(da+dbeat*4) || dl!==(dbeat==15)) $fatal(1,"DMA read routing mismatch");
   dbeat<=dbeat+1;
   if(dl) begin dreading<=0;dcompleted<=dcompleted+1;end
  end
 end
end
task write_reg_err(input [7:0] addr,input [31:0] value);
 begin
  @(negedge clk);paddr=addr;pwdata=value;psel=1;pwrite=1;penable=0;
  @(negedge clk);penable=1;
  @(posedge clk);if(!pslverror) $fatal(1,"APB write was expected to be refused");
  @(negedge clk);psel=0;penable=0;pwrite=0;
 end
endtask
task write_reg(input [7:0] addr,input [31:0] value);
 begin
  @(negedge clk);paddr=addr;pwdata=value;psel=1;pwrite=1;penable=0;
  @(negedge clk);penable=1;
  @(posedge clk);if(pslverror) $fatal(1,"APB write rejected");
  @(negedge clk);psel=0;penable=0;pwrite=0;
 end
endtask
integer checked=0, sx,sy,frame_file;
reg sen;
reg [31:0] expected;
reg [31:0] previous_front=32'h100000;
reg [31:0] expected_stream_hash=32'd2166136261;
always @(posedge pixel_clk) begin
 if(reset || dut.pixel_reset) expected_stream_hash=32'd2166136261;
 else begin
  if(de && dut.enabled) expected_stream_hash=(expected_stream_hash^{8'hff,rgb})*32'd16777619;
  if(dut.x==0 && dut.y==480) begin
   #1;
   if(dut.scan_hash_pixel!==expected_stream_hash) $fatal(1,"scan-stream hash mismatch");
   expected_stream_hash=32'd2166136261;
  end
 end
end
always @(posedge clk) begin
 #1;
 if(!reset && !dut.pending && dut.enabled_sync && dut.front_base_clk!==dut.front_base)
  $fatal(1,"pending retired before coherent front-base snapshot");
end
always @(posedge pixel_clk) begin
 sx=dut.x;sy=dut.y;sen=dut.enabled;
 expected=memory_value(dut.front_base+sy*2560+sx*4);
 #1;
 if(!reset && !dut.pixel_reset) begin
  if(dut.front_base!=previous_front && !(sx==0 && sy==480)) $fatal(1,"frame swap during active scan");
  previous_front=dut.front_base;
  if(de!==(sx<640 && sy<480) || hs!==!(sx>=656 && sx<752) || vs!==!(sy>=490 && sy<492)) $fatal(1,"timing misalignment");
  if(de && sen) begin
   if(rgb!==expected[23:0]) $fatal(1,"pixel (%0d,%0d): got %h expected %h",sx,sy,rgb,expected[23:0]);
   checked=checked+1;
   if(checked<=640*480) $fwrite(frame_file,"%0d %0d %0d\n",rgb[23:16],rgb[15:8],rgb[7:0]);
  end
 end
end
initial begin
 frame_file=$fopen("scanout_sim.ppm","w");$fwrite(frame_file,"P3\n640 480\n255\n");
 #300;reset=0;
 write_reg(8'h08,32'h100000);write_reg(8'h0c,1);
 wait(checked>=100000);
 write_reg(8'h08,32'h230000);write_reg(8'h0c,1);
 wait(checked>=640*480*2);
 if(dut.underflows!=0 || dut.errors!=0 || dcompleted<20 || dut.front_base!=32'h230000) $fatal(1,"scanout status failed");
 // third buffer: the firmware's triple buffering presents FB2, so the base write
 // must be accepted (a stale base here is the flicker bug: the frame is dropped)
 wait(!dut.pending);
 write_reg(8'h08,32'h480000);write_reg(8'h0c,1);
 wait(dut.front_base==32'h480000);
 wait(checked>=640*480*3);
 // a base outside the set must still be refused (and the write must report it)
 wait(!dut.pending);
 write_reg_err(8'h08,32'h00440000);
 if(dut.next_base==32'h00440000) $fatal(1,"out-of-set base accepted");
 // present while the previous one is pending must be refused as well
 write_reg(8'h0c,1);
 write_reg_err(8'h0c,1);
 wait(!dut.pending);
 @(negedge clk);render_address=32'h100000;render_fire=1;
 @(negedge clk);render_fire=0;
 if(dut.ownership_errors!=0) $fatal(1,"free buffer falsely reported owned");
 @(negedge clk);render_address=32'h480000;render_fire=1;
 @(negedge clk);render_fire=0;
 if(dut.ownership_errors!=1) $fatal(1,"front buffer write not detected");
 write_reg(8'h08,32'h230000);write_reg(8'h0c,1);
 @(negedge clk);render_address=32'h230000;render_fire=1;
 @(negedge clk);render_fire=0;
 if(dut.ownership_errors!=2) $fatal(1,"pending buffer write not detected");
 wait(!dut.pending);
 $fclose(frame_file);
 $display("PASS: 614400 DDR-derived pixels; VBlank swap; random AXI stalls; concurrent DMA routing; no underflows");
 $finish;
end
initial begin #120000000;$fatal(1,"simulation timeout");end
endmodule
