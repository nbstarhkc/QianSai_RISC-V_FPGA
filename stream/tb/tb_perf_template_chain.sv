`timescale 1ns/1ps
// Private real compact-ROM integration. DDR slave alone changes framebuffer.
module tb_perf_template_chain;
parameter integer ROM_BYTES=6824, PALETTE_OFFSET=6360, TUPLES=29;
parameter integer PIPELINE=0;
parameter integer PREFETCH=0;
reg clk=0;always #5 clk=~clk;
reg reset=1;
localparam NW=700000;
reg [31:0] mem[0:NW-1],sprites[0:3999];
reg [7:0] rom[0:ROM_BYTES-1];
function integer ix(input [31:0] a);begin
 ix=(a-32'h000ff000)>>2;if(ix<0||ix>=NW)$fatal(1,"DDR address %h",a);
end endfunction
reg [2047:0] init_path,sprite_path,rom_path,dump_path;
integer items=16,seed=1,negative=0,alpha=0,arg;
reg [31:0] rng=1;
integer cyc=0,start_c=0,last_b_c=0,inputs=0,outputs=0,spans=0,pixels=0;
integer bg_bytes=0,texture_bytes=0,write_bytes=0,write_bus_bytes=0;
integer ar_count=0,aw_count=0,b_count=0,r_count=0,w_count=0,parser_reads=0,tuple_reads=0;
integer core_cycles=0;
reg measuring=0;
reg sv=0;wire sr;reg signed [15:0] ox=0,oy=0;
reg [4:0] angle=0;reg [1:0] color=0;
wire pv,pr;wire [31:0] paddr;wire p_rsp;reg [63:0] rom_data=0;
reg rom_response_valid=0,rom_owner_tuple=0;
wire cv,cr;wire signed [15:0] cx,cy,dx,dy;
wire [6:0] clen;wire [31:0] payload,dst;wire [1:0] cc;wire ke;wire [23:0] kr;
wire sprite_done,sprite_error,bdone,berror,busy;
perf_template_command_stream #(.RUN_LIMIT(PALETTE_OFFSET),.PREFETCH(PREFETCH)) parser(
 .clk(clk),.reset(reset),.sprite_valid(sv),.sprite_ready(sr),
 .sprite_origin_x(ox),.sprite_origin_y(oy),.sprite_angle_index(angle),.sprite_color(color),
 .sprite_dst_base(32'h00100000),.rom_req_valid(pv),.rom_req_ready(pr),.rom_req_addr(paddr),
 .rom_rsp_valid(p_rsp),.rom_rsp_data(rom_data),.cmd_valid(cv),.cmd_ready(cr),
 .cmd_origin_x(cx),.cmd_origin_y(cy),.cmd_dx(dx),.cmd_dy(dy),.cmd_len(clen),
 .cmd_payload_addr(payload),.cmd_dst_base(dst),.cmd_color(cc),.cmd_key_en(ke),.cmd_key_rgb(kr),
 .span_done_valid(bdone),.span_done_error(berror),.done_valid(sprite_done),.done_error(sprite_error));
wire dv,dr,xv,xr,xlast,sd,se,mv,mready,mrsp;
wire [31:0] da,xa,ma;wire [6:0] count;wire [63:0] rgba,mdata;wire [1:0] xc;wire [7:0] mask;
perf_span_stream stream(
 .clk(clk),.reset(reset),.cmd_valid(cv),.cmd_ready(cr),.cmd_origin_x(cx),.cmd_origin_y(cy),
 .cmd_dx(dx),.cmd_dy(dy),.cmd_len(clen),.cmd_payload_addr(payload+(negative==3?1:0)),
 .cmd_dst_base(dst),.cmd_key_en(ke),.cmd_key_rgb(kr),
 .desc_valid(dv),.desc_ready(dr),.desc_dst_addr(da),.desc_pixel_count(count),
 .mem_req_valid(mv),.mem_req_ready(mready),.mem_req_addr(ma),.mem_rsp_valid(mrsp),.mem_rsp_data(mdata),
 .pix_valid(xv),.pix_ready(xr),.pix_dst_addr(xa),.pix_src_rgba(rgba),
 .pix_pixel_count(xc),.pix_wmask(mask),.pix_last(xlast),.done_valid(sd),.done_error(se));
reg cfg=0;wire cfgready,fault;reg [7:0] tid=0;reg [1:0] tcolor=0;reg [31:0] argb=0;
wire iv,ir;wire [31:0] ia;wire i_rsp;
perf_tuple_rom_decoder #(.TUPLE_COUNT(TUPLES)) decoder(
 .clk(clk),.reset(reset),.req_valid(mv),.req_ready(mready),.req_addr(ma),.req_color(cc),
 .rsp_valid(mrsp),.rsp_data(mdata),.id_req_valid(iv),.id_req_ready(ir),.id_req_addr(ia),
 .id_rsp_valid(i_rsp),.id_rsp_data(rom_data),.cfg_valid(cfg),.cfg_ready(cfgready),
 .cfg_tuple_id(tid),.cfg_color(tcolor),.cfg_argb(argb),.fault(fault));
// Exactly one synchronous 64-bit port. No ARGB backing store, no ID prefetch.
assign ir=!reset;
// Tuple requests always win; parser uses idle cycles even while B is pending.
// Response routing uses the ACCEPTED request's owner, never live request wires.
assign pr=!reset&&!iv&&(PREFETCH!=0||!busy);
assign p_rsp=rom_response_valid&&!rom_owner_tuple;
assign i_rsp=rom_response_valid&&rom_owner_tuple;
integer parser_overlap_reads=0;
integer k,addr;
always @(posedge clk)begin
 rom_response_valid<=!reset&&((iv&&ir)||(pv&&pr));
 if(!reset&&((iv&&ir)||(pv&&pr)))begin
  rom_owner_tuple<=iv&&ir;
  if(pv&&pr&&busy)parser_overlap_reads<=parser_overlap_reads+1;
  addr=(iv?ia:paddr)*8;
  if(addr<0||addr+7>=ROM_BYTES)$fatal(1,"ROM word out of range %0d",addr);
  for(k=0;k<8;k=k+1)rom_data[k*8+:8]<=rom[addr+k];
  if(iv)tuple_reads<=tuple_reads+1;else parser_reads<=parser_reads+1;
 end
end
wire [31:0] e_araddr,e_awaddr;wire [7:0] e_arlen,e_awlen,e_wstrb;
wire e_arvalid,e_arready,e_rvalid,e_rready,e_rlast,e_awvalid,e_awready,e_wvalid,e_wready,e_wlast,e_bvalid,e_bready;
wire [63:0] e_rdata,e_wdata;wire [1:0] e_rresp,e_bresp;
perf_span_blitter_w2 #(.PIPELINE(PIPELINE)) blitter(
 .clk(clk),.reset(reset),.desc_valid(dv),.desc_ready(dr),.desc_dst_addr(da),.desc_pixel_count(count),
 .cfg_op(alpha?3'd3:3'd6),.cfg_key_en(1'b0),.cfg_alpha_key(1'b1),.cfg_key_color(32'b0),
 .pix_valid(xv),.pix_ready(xr),.pix_dst_addr(xa),.pix_src_rgba(rgba),.pix_pixel_count(xc),.pix_wmask(mask),.pix_last(xlast),
 .busy(busy),.done_valid(bdone),.done_error(berror),
 .m_araddr(e_araddr),.m_arlen(e_arlen),.m_arvalid(e_arvalid),.m_arready(e_arready),
 .m_rdata(e_rdata),.m_rresp(e_rresp),.m_rlast(e_rlast),.m_rvalid(e_rvalid),.m_rready(e_rready),
 .m_awaddr(e_awaddr),.m_awlen(e_awlen),.m_awvalid(e_awvalid),.m_awready(e_awready),
 .m_wdata(e_wdata),.m_wstrb(e_wstrb),.m_wlast(e_wlast),.m_wvalid(e_wvalid),.m_wready(e_wready),
 .m_bresp(e_bresp),.m_bvalid(e_bvalid),.m_bready(e_bready));
wire [31:0] s_araddr,s_awaddr;wire [7:0] s_arlen,s_awlen;wire [2:0] s_arsize,s_awsize;
wire s_arvalid,s_arready,s_rready,s_awvalid,s_awready,s_wvalid,s_wready,s_wlast,s_bready;
wire [127:0] s_wdata;wire [15:0] s_wstrb;
reg [127:0] rdata=0;reg rvalid=0,rlast=0,bvalid=0,bpending=0;
axi_bridge_w2 bridge(
 .clk(clk),.reset(reset),.e_fill(1'b0),.e_fill_color(32'b0),
 .e_araddr(e_araddr),.e_arlen(e_arlen),.e_arvalid(e_arvalid),.e_arready(e_arready),
 .e_rdata(e_rdata),.e_rresp(e_rresp),.e_rlast(e_rlast),.e_rvalid(e_rvalid),.e_rready(e_rready),
 .e_awaddr(e_awaddr),.e_awlen(e_awlen),.e_awvalid(e_awvalid),.e_awready(e_awready),
 .e_wdata(e_wdata),.e_wstrb(e_wstrb),.e_wlast(e_wlast),.e_wvalid(e_wvalid),.e_wready(e_wready),
 .e_bresp(e_bresp),.e_bvalid(e_bvalid),.e_bready(e_bready),
 .s_araddr(s_araddr),.s_arlen(s_arlen),.s_arsize(s_arsize),.s_arvalid(s_arvalid),.s_arready(s_arready),
 .s_rdata(rdata),.s_rresp(2'b0),.s_rlast(rlast),.s_rvalid(rvalid),.s_rready(s_rready),
 .s_awaddr(s_awaddr),.s_awlen(s_awlen),.s_awsize(s_awsize),.s_awvalid(s_awvalid),.s_awready(s_awready),
 .s_wdata(s_wdata),.s_wstrb(s_wstrb),.s_wlast(s_wlast),.s_wvalid(s_wvalid),.s_wready(s_wready),
 .s_bresp(2'b0),.s_bvalid(bvalid),.s_bready(s_bready));
// Same LFSR, burst, WSTRB and B-delay rules as destination_chain's slave;
// independent read/write admission is required by the real span consumer.
reg read_active=0,write_active=0;
reg [31:0] ra,wa;integer rleft=0,wleft=0,bdelay=0,z;
assign s_arready=!read_active&&!rvalid&&rng[0];
assign s_awready=!write_active&&!bpending&&!bvalid&&rng[1];
assign s_wready=write_active&&rng[2];
always @(posedge clk)begin
 cyc<=cyc+1;rng<={rng[30:0],rng[31]^rng[21]^rng[1]^rng[0]};
 if(!reset)begin
  if(fault||se||berror)$fatal(1,"chain decoder/stream/blitter fault");
  if(measuring&&busy)core_cycles<=core_cycles+1;
  if(sv&&sr)inputs<=inputs+1;
  if(dv&&dr)begin spans<=spans+1;pixels<=pixels+count;end
  if(bdone&&(write_active||bpending||bvalid||aw_count!=b_count))$fatal(1,"span completed before physical B");
  if(s_arvalid&&s_arready)begin
   if(s_arsize!=4||s_araddr[3:0]!=0||s_araddr[11:0]+(s_arlen+1)*16>4096)$fatal(1,"read alignment/page");
   ra<=s_araddr;rleft<=s_arlen+1;read_active<=1;ar_count<=ar_count+1;
  end
  if(read_active&&!rvalid&&rng[3])begin
   rdata<={mem[ix(ra)+3],mem[ix(ra)+2],mem[ix(ra)+1],mem[ix(ra)]};rvalid<=1;rlast<=rleft==1;
  end
  if(rvalid&&s_rready)begin
   if(ra<32'h00300000)bg_bytes<=bg_bytes+16;else texture_bytes<=texture_bytes+16;
   r_count<=r_count+1;rvalid<=0;ra<=ra+16;rleft<=rleft-1;if(rlast)read_active<=0;
  end
  if(s_awvalid&&s_awready)begin
   if(s_awsize!=4||s_awaddr[3:0]!=0||s_awaddr[11:0]+(s_awlen+1)*16>4096)$fatal(1,"write alignment/page");
   wa<=s_awaddr;wleft<=s_awlen+1;write_active<=1;aw_count<=aw_count+1;
  end
  if(s_wvalid&&s_wready)begin
   if(s_wlast!=(wleft==1))$fatal(1,"wide WLAST");
   for(z=0;z<16;z=z+1)if(s_wstrb[z])begin
    mem[ix(wa)+(z/4)][(z%4)*8+:8]<=s_wdata[z*8+:8];write_bytes=write_bytes+1;
   end
   w_count<=w_count+1;write_bus_bytes<=write_bus_bytes+16;wa<=wa+16;wleft<=wleft-1;
   if(s_wlast)begin write_active<=0;bpending<=1;bdelay<=3+(rng[7:5]);end
  end
  if(bpending)begin if(bdelay==0)begin bvalid<=1;bpending<=0;end else bdelay<=bdelay-1;end
  if(bvalid&&s_bready)begin bvalid<=0;b_count<=b_count+1;last_b_c<=cyc;end
 end
end
integer i,j,di,idx,p;
reg sprite_inflight=0,span_inflight=0;
reg [1:0] active_color=0;
always @(posedge clk)if(!reset)begin
 if(sv&&sr)begin
  if(sprite_inflight||busy||span_inflight)$fatal(1,"sprite accepted before prior B fence");
  sprite_inflight<=1;active_color<=color;
 end
 if(sprite_inflight&&cc!==active_color)$fatal(1,"sprite color changed before completion");
 if(cv&&cr)begin
  if(span_inflight||busy)$fatal(1,"next span command before prior B fence");
  span_inflight<=1;
 end
 if(bdone)span_inflight<=0;
 if(sprite_done)begin
  if(busy||span_inflight||rom_response_valid||aw_count!=b_count)$fatal(1,"sprite_done before drain");
  sprite_inflight<=0;
 end
end
initial begin
 if(!$value$plusargs("INIT=%s",init_path)||!$value$plusargs("SPRITES=%s",sprite_path)||!$value$plusargs("ROM=%s",rom_path)||!$value$plusargs("DUMP=%s",dump_path))$fatal(1,"paths required");
 arg=$value$plusargs("ITEMS=%d",items);arg=$value$plusargs("SEED=%d",seed);
 arg=$value$plusargs("NEGATIVE=%d",negative);arg=$value$plusargs("ALPHA=%d",alpha);
 if(items<1||items>1000||seed==0)$fatal(1,"invalid items/seed");
 rng=seed;$readmemh(init_path,mem);$readmemh(sprite_path,sprites,0,items*4-1);$readmemh(rom_path,rom);
 // Malformed descriptor: reserved bit. No framebuffer assignment here.
 if(negative==2)for(i=0;i<32;i=i+1)rom[i*16+14]=1;
 repeat(10)@(negedge clk);reset=0;
 // Palette is loaded from the SAME compact bank before frame timing.
 for(i=0;i<TUPLES;i=i+1)for(j=0;j<4;j=j+1)begin
  @(negedge clk);cfg=1;tid=i;tcolor=j;p=PALETTE_OFFSET+i*16+j*4;
  argb={rom[p+3],rom[p+2],rom[p+1],rom[p]};
  @(posedge clk);if(!cfgready)$fatal(1,"palette config not ready");
 end
 @(negedge clk);cfg=0;
 for(di=0;di<items;di=di+1)begin
  idx=negative==1?items-1-di:di;
  @(negedge clk);if(!sr)$fatal(1,"parser not idle");
  if(di==0)begin start_c=cyc;measuring=1;end
  ox=sprites[idx*4][15:0];oy=sprites[idx*4+1][15:0];angle=sprites[idx*4+2][4:0];color=sprites[idx*4+3][1:0];sv=1;
  @(negedge clk);sv=0;wait(sprite_done);
  if(sprite_error)$fatal(1,"sprite parser error di=%0d",di);
  outputs=outputs+1;@(negedge clk);
 end
 if(write_active||bpending||bvalid||read_active||rvalid||busy||aw_count!=b_count)$fatal(1,"incomplete physical frame");
 $writememh(dump_path,mem,0,232447);
 $display("TEMPLATE logical_inputs=%0d sprites=%0d spans=%0d effective_pixels=%0d bg_bytes=%0d texture_bytes=%0d write_bytes=%0d write_bus_bytes=%0d ar=%0d aw=%0d b=%0d r=%0d w=%0d parser_rom_reads=%0d tuple_rom_reads=%0d full_cycles=%0d parser_fence_cycles=%0d core_cycles=%0d parser_overlap_reads=%0d",inputs,outputs,spans,pixels,bg_bytes,texture_bytes,write_bytes,write_bus_bytes,ar_count,aw_count,b_count,r_count,w_count,parser_reads,tuple_reads,last_b_c-start_c+1,cyc-start_c,core_cycles,parser_overlap_reads);
 $display("PERF_TEMPLATE_CHAIN SIM_DONE");$finish;
end
initial begin #2000000000;$fatal(1,"template chain timeout");end
endmodule
