`timescale 1ns/1ps
module tb_perf_tile_target_w2 #(parameter MGMT_BURST=0, parameter LOCAL_PIPE=0, parameter MGMT_PIPE=0, parameter TILE_W=16, parameter TILE_H=16);
reg clk=0;always #5 clk=~clk;
reg reset=1;
reg cmd_valid=0,cmd_flush=0,done_ready=0;
wire cmd_ready,done_valid,done_error,tile_valid;
reg [31:0] cfg_fb_base=4084,cfg_stride=100;
reg [15:0] cfg_screen_width=23,cfg_screen_height=19,cfg_tile_x=9,cfg_tile_y=7;
reg e_fill=0;reg [31:0] e_fill_color=0;
reg [31:0] e_awaddr=0,e_araddr=0;
reg [7:0] e_awlen=0,e_arlen=0;
reg e_awvalid=0,e_arvalid=0,e_wvalid=0,e_wlast=0,e_bready=0,e_rready=0;
reg [63:0] e_wdata=0;reg [7:0] e_wstrb=0;
wire e_awready,e_arready,e_wready,e_bvalid,e_rvalid,e_rlast;
wire [1:0] e_bresp,e_rresp;wire [63:0] e_rdata;
wire [31:0] s_awaddr,s_araddr;wire [7:0] s_awlen,s_arlen;
wire [2:0] s_awsize,s_arsize;
wire s_awvalid,s_arvalid,s_wvalid,s_wlast,s_bready,s_rready;
reg s_awready=0,s_arready=0,s_wready=0,s_bvalid=0,s_rvalid=0,s_rlast=1;
wire [127:0] s_wdata;wire [15:0] s_wstrb;
reg [127:0] s_rdata=0;reg [1:0] s_rresp=0,s_bresp=0;
perf_tile_target_w2 #(.MGMT_BURST(MGMT_BURST),.LOCAL_PIPE(LOCAL_PIPE),.MGMT_PIPE(MGMT_PIPE),.TILE_W(TILE_W),.TILE_H(TILE_H)) dut(.*);
reg [7:0] mem[0:16383],expected[0:16383];
reg [31:0] local_exp[0:TILE_W*TILE_H-1];
reg [31:0] ra,wa;reg [127:0] wp;reg [15:0] wm;
reg rp=0,ap=0,dp=0,wl=0;integer bdelay=-1,rleft=0,wleft=0,wide_reads=0,wide_writes=0,rbeats=0,wbeats=0;
integer reads=0,writes=0,bs=0,cycles=0,seed=1,original_seed,dummy,i,j,k,a,n,two;
wire fast_ddr=$test$plusargs("FAST_DDR");
reg inject_r=0,inject_b=0,negative=0,probe=0;
integer probe_tick=0;
integer probe_ar=-1,probe_first_r=-1,probe_last_r=-1,probe_first_w=-1,probe_last_w=-1;
integer probe_rgap=0,probe_wgap=0,probe_rw_overlap=0,probe_rn=0,probe_wn=0;
integer probe_wait_r=0,probe_wait_w=0;
always @(posedge clk)if(probe)begin
 probe_tick=probe_tick+1;
 if(e_arvalid&&e_arready)probe_ar=probe_tick;
 if(e_rready&&!e_rvalid&&dut.pr_busy)probe_wait_r=probe_wait_r+1;
 if(e_wvalid&&!e_wready)probe_wait_w=probe_wait_w+1;
 if(e_rvalid&&e_rready)begin
  if(probe_first_r<0)probe_first_r=probe_tick;
  if(probe_last_r>=0&&probe_tick-probe_last_r>probe_rgap)probe_rgap=probe_tick-probe_last_r;
  probe_last_r=probe_tick;probe_rn=probe_rn+1;
 end
 if(e_wvalid&&e_wready)begin
  if(probe_first_w<0)probe_first_w=probe_tick;
  if(probe_last_w>=0&&probe_tick-probe_last_w>probe_wgap)probe_wgap=probe_tick-probe_last_w;
  probe_last_w=probe_tick;probe_wn=probe_wn+1;
 end
 if(e_rvalid&&e_rready&&e_wvalid&&e_wready)probe_rw_overlap=probe_rw_overlap+1;
end
reg [31:0] p0,p1;reg [7:0] mask;
// Slave accepts AW and W independently (including W-before-AW). Every byte
// change to the real framebuffer happens HERE, only on actual RTL W traffic.
always @(negedge clk) if(!reset)begin
 s_arready=!rp&&!s_rvalid&&(fast_ddr||$urandom_range(0,3)==0);
 s_awready=!ap&&bdelay<0&&!s_bvalid&&(fast_ddr||$urandom_range(0,3)==0);
 s_wready=!dp&&bdelay<0&&!s_bvalid&&(fast_ddr||$urandom_range(0,3)==0);
 e_rready=probe?1:(fast_ddr||$urandom_range(0,3)==0);
 e_bready=probe?1:(fast_ddr||$urandom_range(0,3)==0);
end
always @(posedge clk) if(!reset)begin
 cycles=cycles+1;
 if(cycles>150000)$fatal(1,"timeout state=%d",dut.state);
 if((s_arvalid||s_rready||s_awvalid||s_wvalid||s_bready)&&(e_arready||e_awready||e_wready))$fatal(1,"management/local overlap");
 if(done_valid&&(ap||dp||s_bvalid||bdelay>=0||rp||s_rvalid))$fatal(1,"done before drain");
 if(s_arvalid&&s_arready)begin
  if(s_arsize!=4||s_araddr[3:0]!=0||s_araddr[11:0]+(s_arlen+1)*16>4096)$fatal(1,"AR protocol/4KiB");
  ra=s_araddr;rp=1;rleft=s_arlen+1;reads=reads+1;
  if(s_arlen!=0)wide_reads=wide_reads+1;
 end
 if(s_rvalid&&s_rready)begin s_rvalid<=0;rbeats=rbeats+1;
  if(s_rlast)rp=0;else begin ra=ra+16;rleft=rleft-1;end
 end
 if(rp&&!s_rvalid&&(fast_ddr||$urandom_range(0,4)==0))begin
  for(integer b=0;b<16;b=b+1)s_rdata[b*8+:8]<=mem[ra+b];
  s_rresp<=inject_r?2'b10:0;s_rvalid<=1;s_rlast<=rleft==1;
 end
 if(s_awvalid&&s_awready)begin
  if(s_awsize!=4||s_awaddr[3:0]!=0||s_awaddr[11:0]+(s_awlen+1)*16>4096)$fatal(1,"AW protocol/4KiB");
  wa=s_awaddr;ap=1;wleft=s_awlen+1;
  if(s_awlen!=0)wide_writes=wide_writes+1;
 end
 if(s_wvalid&&s_wready)begin wp=s_wdata;wm=s_wstrb;wl=s_wlast;dp=1;
  end
 if(ap&&dp)begin
  if(wl!==(wleft==1))$fatal(1,"WLAST");
  for(integer b=0;b<16;b=b+1)if(wm[b])mem[wa+b]=wp[b*8+:8];
  wbeats=wbeats+1;dp=0;
  if(wleft==1)begin writes=writes+1;ap=0;bdelay=fast_ddr?0:$urandom_range(3,20);end
  else begin wa=wa+16;wleft=wleft-1;end
 end
 if(s_bvalid&&s_bready)begin s_bvalid<=0;bs=bs+1;end
 if(bdelay==0)begin s_bvalid<=1;s_bresp<=inject_b?2'b10:0;bdelay=-1;end
 else if(bdelay>0)bdelay=bdelay-1;
end
// Stall assertions cover payload and VALID stability, not just final pixels.
reg ar_st=0,aw_st=0,w_st=0,r_st=0,b_st=0;
reg [42:0] ar_hold,aw_hold;reg [144:0] w_hold;
reg [66:0] r_hold;reg [1:0] b_hold;
always @(posedge clk)if(!reset)begin
 if(ar_st&&(!s_arvalid||{s_araddr,s_arlen,s_arsize}!==ar_hold))$fatal(1,"AR unstable");
 if(aw_st&&(!s_awvalid||{s_awaddr,s_awlen,s_awsize}!==aw_hold))$fatal(1,"AW unstable");
 if(w_st&&(!s_wvalid||{s_wdata,s_wstrb,s_wlast}!==w_hold))$fatal(1,"W unstable");
 if(r_st&&(!e_rvalid||{e_rdata,e_rresp,e_rlast}!==r_hold))$fatal(1,"R unstable");
 if(b_st&&(!e_bvalid||e_bresp!==b_hold))$fatal(1,"B unstable");
 ar_st=s_arvalid&&!s_arready;ar_hold={s_araddr,s_arlen,s_arsize};
 aw_st=s_awvalid&&!s_awready;aw_hold={s_awaddr,s_awlen,s_awsize};
 w_st=s_wvalid&&!s_wready;w_hold={s_wdata,s_wstrb,s_wlast};
 r_st=e_rvalid&&!e_rready;r_hold={e_rdata,e_rresp,e_rlast};
 b_st=e_bvalid&&!e_bready;b_hold=e_bresp;
end
task command(input f,input want_error);
begin
 @(negedge clk);cmd_flush=f;cmd_valid=1;
 do @(posedge clk);while(!cmd_ready);
 @(negedge clk);cmd_valid=0;
 wait(done_valid);
 if(done_error!==want_error)$fatal(1,"management error got=%b expected=%b",done_error,want_error);
 repeat(4)@(negedge clk);
 done_ready=1;@(negedge clk);done_ready=0;
end endtask
task aw(input integer offset,input integer count,input filling);
begin
 @(negedge clk);e_awaddr=offset*4;e_awlen=count-1;e_awvalid=1;e_fill=filling;
 do @(posedge clk);while(!e_awready);
 @(negedge clk);e_awvalid=0;e_fill=0;
end endtask
task wb(input want_error);
begin
 do @(posedge clk);while(!(e_bvalid&&e_bready));
 if((e_bresp!=0)!==want_error)$fatal(1,"local B error");
 @(negedge clk);
end endtask
task beat(input [31:0] p,input [31:0] q,input [7:0] m,input last);
begin
 repeat($urandom_range(0,4))@(negedge clk);
 e_wdata={q,p};e_wstrb=m;e_wlast=last;e_wvalid=1;
 do @(posedge clk);while(!e_wready);
 @(negedge clk);e_wvalid=0;
end endtask
task rd(input integer offset,input integer count,input want_error);
integer pos,step;
begin
 @(negedge clk);e_araddr=offset*4;e_arlen=count-1;e_arvalid=1;
 do @(posedge clk);while(!e_arready);
 @(negedge clk);e_arvalid=0;pos=offset;
 while(pos<offset+count)begin
  @(posedge clk);
  if(e_rvalid&&e_rready)begin
   step=((pos%4)!=3&&pos+1<offset+count)?2:1;
   if((e_rresp!=0)!==want_error)$fatal(1,"local R error");
   if(!want_error)begin
    // Only in-screen pixels are defined following preload.
    if((cfg_tile_x+pos%TILE_W<cfg_screen_width)&&(cfg_tile_y+pos/TILE_W<cfg_screen_height))
     if(e_rdata[31:0]!==local_exp[pos])$fatal(1,"pixel0 pos=%d got=%h exp=%h",pos,e_rdata[31:0],local_exp[pos]);
    if(step==2&&(cfg_tile_x+(pos+1)%TILE_W<cfg_screen_width)&&(cfg_tile_y+(pos+1)/TILE_W<cfg_screen_height))
     if(e_rdata[63:32]!==local_exp[pos+1])$fatal(1,"pixel1 pos=%d got=%h exp=%h",pos+1,e_rdata[63:32],local_exp[pos+1]);
   end
   if(e_rlast!==(pos+step==offset+count))$fatal(1,"RLAST");
   pos=pos+step;
  end
 end
 @(negedge clk);
end endtask
task compare_fb;
integer b;
begin for(b=0;b<16384;b=b+1)if(mem[b]!==expected[b])
 $fatal(1,"framebuffer mismatch byte=%d got=%h exp=%h",b,mem[b],expected[b]);end
endtask
task update_expected;
integer pos,adr,b;
begin
 for(pos=0;pos<TILE_W*TILE_H;pos=pos+1)begin
  adr=cfg_fb_base+(cfg_tile_y+pos/TILE_W)*cfg_stride+(cfg_tile_x+pos%TILE_W)*4;
  if(cfg_tile_x+pos%TILE_W<cfg_screen_width&&cfg_tile_y+pos/TILE_W<cfg_screen_height)
   for(b=0;b<4;b=b+1)expected[adr+b]=local_exp[pos][b*8+:8];
 end
end endtask
initial begin
 dummy=$value$plusargs("SEED=%d",seed);original_seed=seed;dummy=$urandom(seed);
 negative=$test$plusargs("NEGATIVE");
 for(i=0;i<16384;i=i+1)begin mem[i]=$urandom;expected[i]=mem[i];end
 repeat(5)@(negedge clk);reset=0;
 if(TILE_W==32)begin
  cfg_fb_base=4084;cfg_stride=256;cfg_screen_width=64;cfg_screen_height=32;cfg_tile_x=0;cfg_tile_y=0;
  command(0,0);
  if(reads!=(MGMT_BURST?TILE_H+1:9*TILE_H)||rbeats!=9*TILE_H)$fatal(1,"32-wide 4KiB split count");
  for(i=0;i<TILE_W*TILE_H;i=i+1)begin
   a=cfg_fb_base+(i/TILE_W)*cfg_stride+(i%TILE_W)*4;
   local_exp[i]={mem[a+3],mem[a+2],mem[a+1],mem[a]};
  end
  rd(0,256,0);rd(256,TILE_W*TILE_H-256,0);
  for(k=0;k<60;k=k+1)begin
   a=$urandom_range(0,TILE_W*TILE_H-6);n=$urandom_range(1,6);aw(a,n,0);j=0;
   while(j<n)begin
    p0=$urandom;p1=$urandom;two=j+1<n&&$urandom_range(0,1);
    mask=two?($urandom_range(0,1)?8'hff:8'h85):8'h05;
    beat(p0,p1,mask,j+(two?2:1)==n);
    for(i=0;i<4;i=i+1)begin
     if(mask[i])local_exp[a+j][i*8+:8]=p0[i*8+:8];
     if(two&&mask[7:4]!=8&&mask[i+4])local_exp[a+j+1][i*8+:8]=p1[i*8+:8];
    end
    j=j+(two?2:1);
   end
   wb(0);
  end
  e_fill_color=32'hface1234;aw(256,256,1);wb(0);
  for(i=256;i<512;i=i+1)local_exp[i]=e_fill_color;
  rd(0,256,0);rd(256,256,0);rd(255,3,0);rd(511,1,0);
  update_expected;
  if(negative)expected[cfg_fb_base]^=8'h01;
  command(1,0);compare_fb;
  aw(511,2,0);beat(0,0,8'hff,1);wb(1);rd(511,2,1);
  // Aligned 32px rows: 8 beats each, no additional RAM columns.
  cfg_fb_base=4096;i=reads;j=rbeats;command(0,0);
  if(reads-i!=(MGMT_BURST?16:128)||rbeats-j!=128)$fatal(1,"32-wide aligned read count");
  for(i=0;i<512;i=i+1)begin
   a=cfg_fb_base+(i/32)*cfg_stride+(i%32)*4;
   local_exp[i]={mem[a+3],mem[a+2],mem[a+1],mem[a]};
  end
  e_fill_color=32'h7123abcd;aw(0,256,1);wb(0);aw(256,256,1);wb(0);
  for(i=0;i<512;i=i+1)local_exp[i]=e_fill_color;
  update_expected;i=writes;j=wbeats;command(1,0);compare_fb;
  if(writes-i!=(MGMT_BURST?16:128)||wbeats-j!=128)$fatal(1,"32-wide aligned write count");
  // Partial right/bottom rows and word-misaligned origin/stride.
  cfg_fb_base=4084;cfg_stride=132;cfg_screen_width=29;cfg_screen_height=13;cfg_tile_x=3;cfg_tile_y=2;
  command(0,0);e_fill_color=32'hff556677;aw(0,256,1);wb(0);aw(256,256,1);wb(0);
  for(i=0;i<512;i=i+1)local_exp[i]=e_fill_color;
  update_expected;command(1,0);compare_fb;
  inject_r=1;command(0,1);inject_r=0;if(tile_valid)$fatal(1,"32-wide R error");
  command(0,0);aw(0,32,1);wb(0);inject_b=1;command(1,1);inject_b=0;
  if(tile_valid||bs!=writes)$fatal(1,"32-wide B drain");
  $display("PASS TILE_W=32 seed=%0d AR=%0d AW=%0d B=%0d",original_seed,reads,writes,bs);$finish;
 end
 // Clipped right/bottom, non-16B stride, row touching 4KiB boundary.
 command(0,0);
 if(reads!=(MGMT_BURST?12:51))$fatal(1,"clipped read count %d",reads);
 for(i=0;i<256;i=i+1)begin
  a=cfg_fb_base+(cfg_tile_y+i/16)*cfg_stride+(cfg_tile_x+i%16)*4;
  local_exp[i]={mem[a+3],mem[a+2],mem[a+1],mem[a]};
 end
 rd(0,256,0);
 // Unaligned pairs cross 16-byte groups and tile row boundaries. Partial masks
 // and key-suppression tag are checked byte-for-byte by the oracle.
 for(k=0;k<40;k=k+1)begin
  a=$urandom_range(0,250);n=$urandom_range(1,6);aw(a,n,0);j=0;
  while(j<n)begin
   p0=$urandom;p1=$urandom;
   two=j+1<n&&$urandom_range(0,1);
   mask=two?($urandom_range(0,1)?8'hff:8'h85):8'h05;
   beat(p0,p1,mask,j+(two?2:1)==n);
   for(i=0;i<4;i=i+1)begin
    if(mask[i])local_exp[a+j][i*8+:8]=p0[i*8+:8];
    if(two&&mask[7:4]!=8&&mask[i+4])local_exp[a+j+1][i*8+:8]=p1[i*8+:8];
   end
   j=j+(two?2:1);
  end
  wb(0);
 end
 e_fill_color=32'h9876abcd;aw(112,16,1);wb(0);
 for(i=112;i<128;i=i+1)local_exp[i]=e_fill_color;
 rd(0,256,0);rd(1,1,0);rd(1,7,0);rd(3,5,0);update_expected;
 // Negative control corrupts only the independent oracle. No direct DUT RAM
 // writes or post-render framebuffer patching are used by the test.
 if(negative)expected[cfg_fb_base+cfg_tile_y*cfg_stride+cfg_tile_x*4]^=8'h01;
 command(1,0);compare_fb;
 if(writes>51||bs!=writes)$fatal(1,"write combine/drain failure");
 i=writes;command(1,0);if(writes!=i)$fatal(1,"clean tile flushed");
 // Out-of-range reads/writes drain their advertised pixel counts.
 aw(255,2,0);beat(32'hdead,32'hbeef,8'hff,1);wb(1);rd(255,2,1);
 command(1,0);compare_fb;
 // Fully visible tile starts at byte 4084: the first four-pixel row fragment
 // hits the 4KiB boundary. Fixed 128-byte stride and all 256 pixels are checked.
 cfg_fb_base=4084;cfg_stride=128;cfg_screen_width=32;cfg_screen_height=32;
 cfg_tile_x=0;cfg_tile_y=0;
 i=reads;command(0,0);if(reads-i!=(MGMT_BURST?17:80))$fatal(1,"full tile wide read count");
 for(i=0;i<256;i=i+1)begin
  a=cfg_fb_base+(i/16)*cfg_stride+(i%16)*4;
  local_exp[i]={mem[a+3],mem[a+2],mem[a+1],mem[a]};
 end
 rd(3,253,0);
 e_fill_color=32'hcafe7123;aw(0,256,1);wb(0);
 for(i=0;i<256;i=i+1)local_exp[i]=e_fill_color;
 rd(0,256,0);rd(1,1,0);rd(1,7,0);rd(3,5,0);update_expected;
 i=writes;command(1,0);compare_fb;
 if(writes-i!=(MGMT_BURST?17:80))$fatal(1,"full tile wide write count");
 // WLAST mismatch fails the transaction but still drains AWLEN pixels.
 aw(0,3,0);beat(0,0,8'hff,1);beat(0,0,8'h00,1);wb(1);
 rd(0,16,0);
 command(1,0);compare_fb;
 // Aligned typical case must use exactly 4 beats/row and ARLEN/AWLEN=3.
 cfg_fb_base=4096;i=reads;j=rbeats;command(0,0);
 if(reads-i!=(MGMT_BURST?16:64)||rbeats-j!=64)$fatal(1,"aligned read bursts");
`ifdef PERF_TILE_MON
 if(MGMT_PIPE&&LOCAL_PIPE&&(dut.mon_store!=128||dut.mon_scan!=(MGMT_BURST?16:64)))$fatal(1,"management pair commit cadence");
`endif
 e_fill_color=32'hff45ab98;aw(0,256,1);wb(0);
 for(i=0;i<256;i=i+1)local_exp[i]=e_fill_color;
 update_expected;i=writes;j=wbeats;command(1,0);compare_fb;
 if(writes-i!=(MGMT_BURST?16:64)||wbeats-j!=64)$fatal(1,"aligned write bursts");
`ifdef PERF_TILE_MON
 if(MGMT_PIPE&&LOCAL_PIPE&&(dut.mon_pack!=128||dut.mon_read!=64))$fatal(1,"management pair prefetch cadence");
`endif
 if(MGMT_BURST&&(wide_reads==0||wide_writes==0))$fatal(1,"missing multibeat traffic");
 // Constant valid/ready probe: read row0 while writing disjoint row1.
 // No testbench RAM pokes; both pass exclusively through engine interfaces.
 probe=1;
 fork
  rd(0,16,0);
  begin : continuous_writer
   integer beatno;
   aw(16,16,0);
   for(beatno=0;beatno<8;beatno=beatno+1)begin
    e_wdata=64'h1234567812345678;e_wstrb=8'hff;e_wlast=beatno==7;e_wvalid=1;
    do @(posedge clk);while(!e_wready);
    @(negedge clk);
   end
   e_wvalid=0;wb(0);
  end
 join
 probe=0;
 for(i=16;i<32;i=i+1)local_exp[i]=32'h12345678;
 rd(16,16,0);update_expected;command(1,0);compare_fb;
 $display("LOCAL_MON pipe=%0d Rfirst=%0d Rgap=%0d Wgap=%0d overlap=%0d Wstall=%0d Rwait=%0d",LOCAL_PIPE,
  probe_first_r-probe_ar,probe_rgap,probe_wgap,probe_rw_overlap,probe_wait_w,probe_wait_r);
 if(probe_rn!=8||probe_wn!=8)$fatal(1,"probe pixel count");
 if(LOCAL_PIPE&&(probe_rgap!=1||probe_wgap!=1||probe_rw_overlap==0||probe_wait_w!=0))
  $fatal(1,"pipeline throughput/overlap failure");
 // Error response invalidates tile, but drains all requested DDR responses.
 inject_r=1;command(0,1);inject_r=0;
 if(tile_valid)$fatal(1,"failed preload remained valid");
 command(0,0);e_fill_color=32'hff001122;aw(0,16,1);wb(0);
 inject_b=1;command(1,1);inject_b=0;
 if(tile_valid||writes!=bs)$fatal(1,"failed flush drain/valid");
 // Reject impossible stride before issuing any DDR request.
 i=reads;cfg_stride=4;command(0,1);if(reads!=i)$fatal(1,"bad geometry read DDR");
 $display("PASS seed=%0d cycles=%0d AR=%0d AW=%0d B=%0d",original_seed,cycles,reads,writes,bs);$finish;
end
endmodule
