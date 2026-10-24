`timescale 1ns/1ps
// Private integration fixture: only the shared DDR slave commits framebuffer data.
module tb_perf_tile_chain;
parameter integer TILE_WIDTH=16;
localparam integer LOCAL_STRIDE=TILE_WIDTH*4;
reg clk=0; always #5 clk=~clk;
reg reset=1;
localparam NW=700000;
reg [31:0] mem[0:NW-1], desc[0:1279];
function integer ix(input [31:0] a); begin
 ix=(a-32'h000ff000)>>2;
 if(ix<0||ix>=NW)$fatal(1,"DDR address %h",a);
end endfunction
reg [2047:0] init_path,desc_path,dump_path;
integer items=16, seed=1, negative=0, direct=0, mgmt_arg;
reg [31:0] rng=1;
integer cyc=0, start_c=0, core_cycles=0, scheduler_cycles=0, tiles=0, flushes=0, outputs=0;
integer core_checks=0,core_cache=0,core_run=0,core_readwait=0,core_writewait=0,core_bwait=0,core_awwait=0;
integer bg_bytes=0,texture_bytes=0,write_bytes=0,write_bus_bytes=0,aw_count=0,ar_count=0,b_count=0;
reg measuring=0;
reg batch_valid=0,in_valid=0,in_last=0; wire batch_ready,in_ready,finished,failed;
reg [31:0] in_data=0;
wire cmd_valid,cmd_ready,cmd_flush,td_valid,td_ready,td_error;
wire [31:0] fb,stride; wire [15:0] sw,sh,tx,ty;
wire out_valid; reg out_ready=0; wire [4:0] out_idx; wire [31:0] out_data;
reg cd_valid=0; wire cd_ready;
perf_tile_scheduler #(.MAX_SPRITES(64),.USE_METADATA(1),.TILE_W(TILE_WIDTH)) scheduler(
 .clk(clk),.reset(reset),.batch_valid(batch_valid),.batch_ready(batch_ready),
 .batch_fb_base(32'h00100000),.batch_stride(32'd2560),.batch_screen_width(16'd640),.batch_screen_height(16'd360),
 .in_valid(in_valid),.in_ready(in_ready),.in_data(in_data),.in_last(in_last),
 .batch_done_valid(finished),.batch_done_ready(1'b0),.batch_done_error(failed),
 .cmd_valid(cmd_valid),.cmd_ready(cmd_ready),.cmd_flush(cmd_flush),
 .cfg_fb_base(fb),.cfg_stride(stride),.cfg_screen_width(sw),.cfg_screen_height(sh),.cfg_tile_x(tx),.cfg_tile_y(ty),
 .target_done_valid(td_valid),.target_done_ready(td_ready),.target_done_error(td_error),
 .out_valid(out_valid),.out_ready(out_ready),.out_idx(out_idx),.out_data(out_data),
 .core_done_valid(cd_valid),.core_done_ready(cd_ready),.core_done_error(1'b0));
reg [15:0] paddr=0; reg psel=0,penable=0; reg [31:0] pwdata=0;
wire [31:0] prdata; wire pready,pslverror,irq;
wire [31:0] e_awaddr,e_araddr,fill_color; wire [7:0] e_awlen,e_arlen,e_wstrb;
wire [63:0] e_wdata,e_rdata; wire e_awvalid,e_awready,e_wvalid,e_wready,e_wlast,e_bvalid,e_bready;
wire [1:0] e_bresp,e_rresp; wire e_arvalid,e_arready,e_rvalid,e_rready,e_rlast,fill;
blit_dma_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) core(
 .clk(clk),.reset(reset),.ddr_ready(1'b1),.paddr(paddr),.psel(psel),.penable(penable),.pwrite(1'b1),.pwdata(pwdata),
 .prdata(prdata),.pready(pready),.pslverror(pslverror),.irq(irq),
 .m_awaddr(e_awaddr),.m_awlen(e_awlen),.m_awvalid(e_awvalid),.m_awready(e_awready),
 .m_wdata(e_wdata),.m_wstrb(e_wstrb),.m_wlast(e_wlast),.m_wvalid(e_wvalid),.m_wready(e_wready),
 .m_bresp(e_bresp),.m_bvalid(e_bvalid),.m_bready(e_bready),
 .m_araddr(e_araddr),.m_arlen(e_arlen),.m_arvalid(e_arvalid),.m_arready(e_arready),
 .m_rdata(e_rdata),.m_rresp(e_rresp),.m_rlast(e_rlast),.m_rvalid(e_rvalid),.m_rready(e_rready),
 .m_fill(fill),.m_fill_color(fill_color),.perf_events());
// Routing follows the real core texture-cache phase, never a global address alias.
wire source_read=core.cache_loading;
wire [31:0] origin=fb+ty*stride+tx*4;
function [31:0] local_addr(input [31:0] a); reg [31:0] delta; begin
 delta=a-origin; local_addr=(delta/2560)*LOCAL_STRIDE+(delta%2560);
end endfunction
// Generated common channel declarations and module instances follow.
wire [31:0] dt_awaddr;
wire [7:0] dt_awlen;
wire [2:0] dt_awsize;
wire dt_awvalid;
wire dt_awready;
wire [127:0] dt_wdata;
wire [15:0] dt_wstrb;
wire dt_wlast;
wire dt_wvalid;
wire dt_wready;
wire [1:0] dt_bresp;
wire dt_bvalid;
wire dt_bready;
wire [31:0] dt_araddr;
wire [7:0] dt_arlen;
wire [2:0] dt_arsize;
wire dt_arvalid;
wire dt_arready;
wire [127:0] dt_rdata;
wire [1:0] dt_rresp;
wire dt_rlast;
wire dt_rvalid;
wire dt_rready;
wire [31:0] dx_awaddr;
wire [7:0] dx_awlen;
wire [2:0] dx_awsize;
wire dx_awvalid;
wire dx_awready;
wire [127:0] dx_wdata;
wire [15:0] dx_wstrb;
wire dx_wlast;
wire dx_wvalid;
wire dx_wready;
wire [1:0] dx_bresp;
wire dx_bvalid;
wire dx_bready;
wire [31:0] dx_araddr;
wire [7:0] dx_arlen;
wire [2:0] dx_arsize;
wire dx_arvalid;
wire dx_arready;
wire [127:0] dx_rdata;
wire [1:0] dx_rresp;
wire dx_rlast;
wire dx_rvalid;
wire dx_rready;
wire [31:0] s_awaddr;
wire [7:0] s_awlen;
wire [2:0] s_awsize;
wire s_awvalid;
wire s_awready;
wire [127:0] s_wdata;
wire [15:0] s_wstrb;
wire s_wlast;
wire s_wvalid;
wire s_wready;
wire [1:0] s_bresp;
wire s_bvalid;
wire s_bready;
wire [31:0] s_araddr;
wire [7:0] s_arlen;
wire [2:0] s_arsize;
wire s_arvalid;
wire s_arready;
wire [127:0] s_rdata;
wire [1:0] s_rresp;
wire s_rlast;
wire s_rvalid;
wire s_rready;
wire t_awready,t_wready,t_bvalid,x_awready,x_wready,x_bvalid;
wire [1:0] t_bresp,x_bresp;
assign e_awready=direct?x_awready:t_awready;
assign e_wready=direct?x_wready:t_wready;
assign e_bvalid=direct?x_bvalid:t_bvalid;
assign e_bresp=direct?x_bresp:t_bresp;
wire [63:0] t_rdata,x_rdata; wire [1:0] t_rresp,x_rresp;
wire t_rvalid,x_rvalid,t_rlast,x_rlast,t_arready,x_arready;
assign e_arready=(source_read||direct)?x_arready:t_arready;
assign e_rvalid=t_rvalid|x_rvalid;
assign e_rdata=x_rvalid?x_rdata:t_rdata;
assign e_rresp=x_rvalid?x_rresp:t_rresp;
assign e_rlast=x_rvalid?x_rlast:t_rlast;
perf_tile_target_w2 #(.MGMT_BURST(1),.LOCAL_PIPE(1),.MGMT_PIPE(1),.TILE_W(TILE_WIDTH),.TILE_H(16)) target(
 .clk(clk),.reset(reset),.cmd_valid(cmd_valid),.cmd_ready(cmd_ready),.cmd_flush(cmd_flush),
 .cfg_fb_base(fb),.cfg_stride(stride),.cfg_screen_width(sw),.cfg_screen_height(sh),.cfg_tile_x(tx),.cfg_tile_y(ty),
 .done_valid(td_valid),.done_ready(td_ready),.done_error(td_error),.tile_valid(),
 .e_fill(fill),.e_fill_color(fill_color),
 .e_awaddr(local_addr(e_awaddr)),.e_awlen(e_awlen),.e_awvalid(e_awvalid&&!direct),.e_awready(t_awready),
 .e_wdata(e_wdata),.e_wstrb(e_wstrb),.e_wlast(e_wlast),.e_wvalid(e_wvalid&&!direct),.e_wready(t_wready),
 .e_bresp(t_bresp),.e_bvalid(t_bvalid),.e_bready(e_bready&&!direct),
 .e_araddr(local_addr(e_araddr)),.e_arlen(e_arlen),.e_arvalid(e_arvalid&&!source_read&&!direct),.e_arready(t_arready),
 .e_rdata(t_rdata),.e_rresp(t_rresp),.e_rlast(t_rlast),.e_rvalid(t_rvalid),.e_rready(e_rready&&!direct),
 .s_awaddr(dt_awaddr),
 .s_awlen(dt_awlen),
 .s_awsize(dt_awsize),
 .s_awvalid(dt_awvalid),
 .s_awready(dt_awready),
 .s_wdata(dt_wdata),
 .s_wstrb(dt_wstrb),
 .s_wlast(dt_wlast),
 .s_wvalid(dt_wvalid),
 .s_wready(dt_wready),
 .s_bresp(dt_bresp),
 .s_bvalid(dt_bvalid),
 .s_bready(dt_bready),
 .s_araddr(dt_araddr),
 .s_arlen(dt_arlen),
 .s_arsize(dt_arsize),
 .s_arvalid(dt_arvalid),
 .s_arready(dt_arready),
 .s_rdata(dt_rdata),
 .s_rresp(dt_rresp),
 .s_rlast(dt_rlast),
 .s_rvalid(dt_rvalid),
 .s_rready(dt_rready)
);
axi_bridge_w2 #(.FAST_FILL(1)) bridge(
 .clk(clk),.reset(reset),.e_fill(1'b0),.e_fill_color(32'b0),
 .e_awaddr(e_awaddr),.e_awlen(e_awlen),.e_awvalid(e_awvalid&&direct),.e_awready(x_awready),
 .e_wdata(e_wdata),.e_wstrb(e_wstrb),.e_wlast(e_wlast),.e_wvalid(e_wvalid&&direct),.e_wready(x_wready),
 .e_bresp(x_bresp),.e_bvalid(x_bvalid),.e_bready(e_bready&&direct),
 .e_araddr(e_araddr),.e_arlen(e_arlen),.e_arvalid(e_arvalid&&(source_read||direct)),.e_arready(x_arready),
 .e_rdata(x_rdata),.e_rresp(x_rresp),.e_rlast(x_rlast),.e_rvalid(x_rvalid),.e_rready(e_rready),
 .s_awaddr(dx_awaddr),
 .s_awlen(dx_awlen),
 .s_awsize(dx_awsize),
 .s_awvalid(dx_awvalid),
 .s_awready(dx_awready),
 .s_wdata(dx_wdata),
 .s_wstrb(dx_wstrb),
 .s_wlast(dx_wlast),
 .s_wvalid(dx_wvalid),
 .s_wready(dx_wready),
 .s_bresp(dx_bresp),
 .s_bvalid(dx_bvalid),
 .s_bready(dx_bready),
 .s_araddr(dx_araddr),
 .s_arlen(dx_arlen),
 .s_arsize(dx_arsize),
 .s_arvalid(dx_arvalid),
 .s_arready(dx_arready),
 .s_rdata(dx_rdata),
 .s_rresp(dx_rresp),
 .s_rlast(dx_rlast),
 .s_rvalid(dx_rvalid),
 .s_rready(dx_rready)
);

// One mutually exclusive 128-bit port, NEVER independent management/source models.
reg management=0;
always @(posedge clk)begin
 if(reset)management<=0;
 else begin
  if(cmd_valid&&cmd_ready)management<=1;
  if(td_valid&&td_ready)management<=0;
 end
end
assign s_awaddr=management?dt_awaddr:dx_awaddr;
assign s_awlen=management?dt_awlen:dx_awlen;
assign s_awsize=management?dt_awsize:dx_awsize;
assign s_awvalid=management?dt_awvalid:dx_awvalid;
assign dt_awready=(management)?s_awready:0;
assign dx_awready=(!management)?s_awready:0;
assign s_wdata=management?dt_wdata:dx_wdata;
assign s_wstrb=management?dt_wstrb:dx_wstrb;
assign s_wlast=management?dt_wlast:dx_wlast;
assign s_wvalid=management?dt_wvalid:dx_wvalid;
assign dt_wready=(management)?s_wready:0;
assign dx_wready=(!management)?s_wready:0;
assign dt_bresp=(management)?s_bresp:0;
assign dx_bresp=(!management)?s_bresp:0;
assign dt_bvalid=(management)?s_bvalid:0;
assign dx_bvalid=(!management)?s_bvalid:0;
assign s_bready=management?dt_bready:dx_bready;
assign s_araddr=management?dt_araddr:dx_araddr;
assign s_arlen=management?dt_arlen:dx_arlen;
assign s_arsize=management?dt_arsize:dx_arsize;
assign s_arvalid=management?dt_arvalid:dx_arvalid;
assign dt_arready=(management)?s_arready:0;
assign dx_arready=(!management)?s_arready:0;
assign dt_rdata=(management)?s_rdata:0;
assign dx_rdata=(!management)?s_rdata:0;
assign dt_rresp=(management)?s_rresp:0;
assign dx_rresp=(!management)?s_rresp:0;
assign dt_rlast=(management)?s_rlast:0;
assign dx_rlast=(!management)?s_rlast:0;
assign dt_rvalid=(management)?s_rvalid:0;
assign dx_rvalid=(!management)?s_rvalid:0;
assign s_rready=management?dt_rready:dx_rready;
assign s_awready=awready;
assign s_wready=wready;
assign s_bresp=2'b0;
assign s_bvalid=bvalid;
assign s_arready=arready;
assign s_rdata=rdata;
assign s_rresp=2'b0;
assign s_rlast=rlast;
assign s_rvalid=rvalid;
reg read_active=0,write_active=0;
reg [31:0] ra,wa; integer rleft=0,wleft=0,bdelay=0;
reg [127:0] rdata=0; reg rvalid=0,rlast=0,bvalid=0,bpending=0;
wire arready=!read_active&&!rvalid&&!write_active&&!bpending&&!bvalid&&rng[0];
wire awready=!read_active&&!rvalid&&!write_active&&!bpending&&!bvalid&&!s_arvalid&&rng[1];
wire wready=write_active&&rng[2];
integer z;
always @(posedge clk)begin
 cyc<=cyc+1;
 rng<={rng[30:0],rng[31]^rng[21]^rng[1]^rng[0]};
 if(!reset)begin
  if(measuring)begin
   if(!direct && scheduler.state!=7 && scheduler.state!=9 && scheduler.state!=11)
    scheduler_cycles<=scheduler_cycles+1;
   if(core.state!=0)core_cycles<=core_cycles+1;
   if(core.state>=1&&core.state<=3)core_checks<=core_checks+1;
   if(core.cache_loading)core_cache<=core_cache+1;
   if(core.state==4)core_run<=core_run+1;
   // Stall subsets may overlap; checks/cache/run form the exclusive state split.
   if(core.state!=0&&e_rready&&!e_rvalid)core_readwait<=core_readwait+1;
   if(core.state!=0&&e_wvalid&&!e_wready)core_writewait<=core_writewait+1;
   if(core.state!=0&&core.w_state==3&&!e_bvalid)core_bwait<=core_bwait+1;
   if(core.state!=0&&e_awvalid&&!e_awready)core_awwait<=core_awwait+1;
  end
  if(cmd_valid&&cmd_ready)begin
   if(core.state!=0||read_active||write_active||bpending||bvalid)$fatal(1,"management overlaps rendering/DDR");
   if(cmd_flush)flushes<=flushes+1;else tiles<=tiles+1;
  end
  if(t_rvalid&&x_rvalid)$fatal(1,"read response collision");
  if(management && (dx_arvalid||dx_awvalid||dx_wvalid))$fatal(1,"source traffic during management");
  if(!management && (dt_arvalid||dt_awvalid||dt_wvalid))$fatal(1,"management traffic during rendering");
  if(!direct&&e_awvalid&&e_awready && (e_awaddr<origin||(e_awaddr-origin)%2560>=LOCAL_STRIDE||(e_awaddr-origin)/2560>=16))$fatal(1,"destination outside tile");
  if(!direct&&e_arvalid&&e_arready&&!source_read && (e_araddr<origin||(e_araddr-origin)%2560>=LOCAL_STRIDE||(e_araddr-origin)/2560>=16))$fatal(1,"background outside tile");
  if(s_arvalid&&arready)begin
   if(s_arsize!=4||s_araddr[3:0]!=0)$fatal(1,"nonwide read");
   if(s_araddr[11:0]+(s_arlen+1)*16>4096)$fatal(1,"read crosses page");
   ra<=s_araddr;rleft<=s_arlen+1;read_active<=1;ar_count<=ar_count+1;
  end
  if(read_active&&!rvalid&&rng[3])begin
   rdata<={mem[ix(ra)+3],mem[ix(ra)+2],mem[ix(ra)+1],mem[ix(ra)]};
   rvalid<=1;rlast<=rleft==1;
  end
  if(rvalid&&s_rready)begin
   if(management || (direct&&ra<32'h00361000))bg_bytes<=bg_bytes+16;else texture_bytes<=texture_bytes+16;
   rvalid<=0;ra<=ra+16;rleft<=rleft-1;
   if(rlast)read_active<=0;
  end
  if(s_awvalid&&awready)begin
   if(s_awsize!=4||s_awaddr[3:0]!=0)$fatal(1,"nonwide write");
   if(s_awaddr[11:0]+(s_awlen+1)*16>4096)$fatal(1,"write crosses page");
   wa<=s_awaddr;wleft<=s_awlen+1;write_active<=1;aw_count<=aw_count+1;
  end
  if(s_wvalid&&wready)begin
   if(s_wlast!=(wleft==1))$fatal(1,"wide WLAST");
   for(z=0;z<16;z=z+1)if(s_wstrb[z])begin
    mem[ix(wa)+(z/4)][(z%4)*8+:8]<=s_wdata[z*8+:8];write_bytes=write_bytes+1;
   end
   write_bus_bytes<=write_bus_bytes+16;
   wa<=wa+16;wleft<=wleft-1;
   if(s_wlast)begin write_active<=0;bpending<=1;bdelay<=3+(rng[7:5]);end
  end
  if(bpending)begin
   if(bdelay==0)begin bvalid<=1;bpending<=0;end else bdelay<=bdelay-1;
  end
  if(bvalid&&s_bready)begin bvalid<=0;b_count<=b_count+1;end
 end
end
function [15:0] regaddr(input integer n); begin
 if(n<8)regaddr=16'h0c+n*4;
 else if(n==8)regaddr=16'h40;
 else if(n==9)regaddr=16'h44;
 else if(n==10)regaddr=16'h48;
 else regaddr=16'h70+(n-11)*4;
end endfunction
task wr(input [15:0] a,input [31:0] d); begin
 @(negedge clk);paddr=a;pwdata=d;psel=1;penable=0;
 @(negedge clk);penable=1;
 @(posedge clk);if(!pready||pslverror)$fatal(1,"APB rejection");
 @(negedge clk);psel=0;penable=0;
end endtask
integer n,di; reg [31:0] value;
initial begin
 if(!$value$plusargs("INIT=%s",init_path)||!$value$plusargs("DESC=%s",desc_path)||!$value$plusargs("DUMP=%s",dump_path))$fatal(1,"paths required");
 mgmt_arg=$value$plusargs("ITEMS=%d",items);mgmt_arg=$value$plusargs("SEED=%d",seed);mgmt_arg=$value$plusargs("NEGATIVE=%d",negative);mgmt_arg=$value$plusargs("DIRECT=%d",direct);
 rng=seed;
 $readmemh(init_path,mem);$readmemh(desc_path,desc,0,items*20-1);
 repeat(10)@(negedge clk);reset=0;
 @(negedge clk);start_c=cyc;measuring=1;
 if(direct)begin
  for(di=0;di<items;di=di+1)begin
   for(n=0;n<20;n=n+1)wr(regaddr(n),desc[di*20+n]);
   outputs=outputs+1;wr(16'h08,1);wait(irq);@(negedge clk);
   if(core.error||core.w_pend!=0)$fatal(1,"direct core failed");
   wr(16'h08,2);
  end
 end else begin
 @(negedge clk);batch_valid=1;
 @(negedge clk);batch_valid=0;
 for(n=0;n<items*20;n=n+1)begin
  di=negative==1?((n/20)^1)*20+n%20:n;
  in_data=desc[di];if(negative==2&&n%20==12)in_data=in_data+65536;
  in_valid=1;in_last=n==items*20-1;
  @(posedge clk);while(!in_ready)@(posedge clk);
  @(negedge clk);in_valid=0;in_last=0;
 end
 while(!finished)begin
  wait(out_valid||finished);
  if(!finished)begin
   for(n=0;n<20;n=n+1)begin
    wait(out_valid);@(negedge clk);if(out_idx!=n)$fatal(1,"descriptor index");
    value=out_data;wr(regaddr(n),value);
    out_ready=1;@(posedge clk);@(negedge clk);out_ready=0;
   end
   outputs=outputs+1;wr(16'h08,1);
   wait(irq);@(negedge clk);
   if(core.error||core.state!=0||core.w_pend!=0)$fatal(1,"core failed code=%h op=%h src=%h dst=%h w=%d h=%d ss=%h ds=%h tex=%h",core.error_code,core.cfg_op,core.cfg_src,core.cfg_dst,core.cfg_width,core.cfg_height,core.cfg_ss,core.cfg_ds,core.cfg_tex);
   wr(16'h08,2);cd_valid=1;
   @(posedge clk);while(!cd_ready)@(posedge clk);
   @(negedge clk);cd_valid=0;
  end
 end
 end
 if(failed||write_active||bpending||bvalid||read_active)$fatal(1,"incomplete batch");
 measuring=0;
 $writememh(dump_path,mem,0,232447);
 $display("CHAIN logical_inputs=%0d tiles=%0d flushes=%0d descriptors=%0d bg_bytes=%0d texture_bytes=%0d writes_bytes=%0d write_bus_bytes=%0d scheduler_cycles=%0d core_cycles=%0d full_cycles=%0d aw=%0d b=%0d ar=%0d",items,tiles,flushes,outputs,bg_bytes,texture_bytes,write_bytes,write_bus_bytes,scheduler_cycles,core_cycles,cyc-start_c,aw_count,b_count,ar_count);
 $display("CORE_SPLIT core_checks=%0d core_cache=%0d core_run=%0d core_readwait=%0d core_writewait=%0d core_bwait=%0d core_awwait=%0d",core_checks,core_cache,core_run,core_readwait,core_writewait,core_bwait,core_awwait);
 $display("PERF_TILE_CHAIN SIM_DONE");$finish;
end
initial begin #100000000;$fatal(1,"chain timeout scheduler=%0d core=%0d target=%0d",scheduler.state,core.state,target.state);end
endmodule
