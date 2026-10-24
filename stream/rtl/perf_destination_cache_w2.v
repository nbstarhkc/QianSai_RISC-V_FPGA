`timescale 1ns/1ps
`include "efx_bram_sdp.v"
// Isolated destination-only interceptor. Source MUST bypass this module.
// ARLEN/AWLEN are pixels-1. High W nibble !=0 marks pair; tag8 skips high.
// Caller orders dependent AR after local B. cmd_flush=0 configures a CLEAN
// batch, cmd_flush=1 fences all dirty words; done is held, waits real DDR B.
// Fixed width640/stride2560, base64B aligned, height1..720 (incl360).
// FIFO tiles persist across sprites/fences. Invalid requests poison until reset;
// no further external writes after fault. Earlier valid beats are not rolled back.
// Storage: SLOTS8: two 1024x32 byte-enable banks, COLW8 => 8 RAM10.
// SLOTS4: two512x32 COLW16 =>4 RAM10. Dirty bytes: 8192/4096 FF bits,
// tags/valid/FIFO and holding registers are FF. NO inferred data RAM.
// FF dirty is deliberately conservative; RAM count <=12, NOT a PnR claim.
// Hit W accepts 2px/cycle; hit R issues 2px/cycle after synchronous prefetch.
// SECTOR_LOAD=1 allocates empty tags and demand-loads single128bit sectors.
// Adds SLOTS*64 sector-valid FF (512 at8); no extra RAM or dirty changes.
// COALESCE=1 merges only requested invalid read sectors and adjacent dirty
// write sectors in one tile row (<=4 beats, naturally64B/4KiB bounded).
// Dirty summary is combinational reduction, adding no FF/RAM. Run registers
// add ~55 FF; held AW/AR base and count remain stable under backpressure.
// Boundary pairs lookup both tags, potentially filling two tiles before commit.
module perf_destination_cache_w2 #(parameter SLOTS=8, parameter SECTOR_LOAD=0, parameter COALESCE=0)(
 input wire clk,reset,
 input wire cmd_valid,output wire cmd_ready,input wire cmd_flush,
 input wire [31:0] cfg_fb_base,cfg_stride,
 input wire [15:0] cfg_screen_width,cfg_screen_height,
 output wire done_valid,input wire done_ready,output reg done_error,output reg fault,
 input wire e_fill,input wire [31:0] e_fill_color,
 input wire [31:0] e_awaddr,input wire [7:0] e_awlen,input wire e_awvalid,output wire e_awready,
 input wire [63:0] e_wdata,input wire [7:0] e_wstrb,input wire e_wlast,e_wvalid,output wire e_wready,
 output wire [1:0] e_bresp,output wire e_bvalid,input wire e_bready,
 input wire [31:0] e_araddr,input wire [7:0] e_arlen,input wire e_arvalid,output wire e_arready,
 output wire [63:0] e_rdata,output wire [1:0] e_rresp,output wire e_rlast,e_rvalid,input wire e_rready,
 output wire [31:0] s_awaddr,output wire [7:0] s_awlen,output wire [2:0] s_awsize,
 output wire s_awvalid,input wire s_awready,output wire [127:0] s_wdata,output wire [15:0] s_wstrb,
 output wire s_wlast,s_wvalid,input wire s_wready,input wire [1:0] s_bresp,input wire s_bvalid,output wire s_bready,
 output wire [31:0] s_araddr,output wire [7:0] s_arlen,output wire [2:0] s_arsize,
 output wire s_arvalid,input wire s_arready,input wire [127:0] s_rdata,input wire [1:0] s_rresp,
 input wire s_rlast,s_rvalid,output wire s_rready
);
localparam SW=(SLOTS==8)?3:2,BA=SW+7;
localparam IDLE=0,SCAN=1,WB_RD0=2,WB_RD1=3,WB_PACK=4,WB_SEND=5,WB_B=6,
 LOAD_AR=7,LOAD_R=8,LOAD_LO=9,LOAD_HI=10,DONE=11,HALT=12,DRAIN=13,LOAD_PREP=14;
reg [3:0] state;
reg configured,wb,rb,bv,pv,podd,ptwo,plast,fill,berr,rerr;
reg [31:0] fb,wa,ra,color; reg [15:0] height;
reg [8:0] wl,rl;
reg [SLOTS-1:0] valid;
reg [15:0] tags[0:SLOTS-1]; // tile index = tile_y*40+tile_x
reg [15:0] dirty[0:SLOTS*64-1];
reg [63:0] sectors[0:SLOTS-1];
reg [SW-1:0] fifo,victim;
reg [15:0] newtag;
reg fencing; reg [SW:0] fslot;
reg [6:0] wordno; reg [3:0] row; reg [1:0] beat;
reg [127:0] ld,wdout;reg [15:0] maskout;reg awsent,wsent;
reg [63:0] lowpair;
reg load_from_read;
reg [2:0] run_count,run_left,wr_count,wr_left;
reg [1:0] run_start;
reg [5:0] wr_start;
reg [31:0] wr_base;
// Combinational dirty-sector summary: no duplicate512 FF, no RAM.
wire [63:0] dirty_summary[0:SLOTS-1];
generate for(genvar ds=0;ds<SLOTS;ds=ds+1)begin:summary_slot
 for(genvar dw=0;dw<64;dw=dw+1)begin:summary_word
 assign dirty_summary[ds][dw]=|dirty[ds*64+dw];
 end
end endgenerate
integer next_dirty,write_run,read_run;
reg run_stop;
always @* begin
 next_dirty=64;
 for(integer n=63;n>=0;n=n-1)
 if(n>=wordno&&valid[victim]&&dirty_summary[victim][n])next_dirty=n;
 write_run=1;run_stop=0;
 for(integer n=1;n<4;n=n+1)begin
 if(!run_stop&&COALESCE&&next_dirty<64&&((next_dirty%4)+n)<4&&dirty_summary[victim][next_dirty+n])write_run=write_run+1;
 else run_stop=1;
 end
 read_run=1;run_stop=0;
 for(integer n=1;n<4;n=n+1)begin
 // Align down to sector; never cross a valid sector, row, tile or pending AR end.
 if(!run_stop&&COALESCE&&SECTOR_LOAD&&load_from_read&&beat+n<4&&
 !sectors[victim][row*4+beat+n]&&
 (tileaddr(newtag,fb)+row*2560+(beat+n)*16)<(ra+rl*4))read_run=read_run+1;
 else run_stop=1;
 end
end
function [15:0] tagof;input [31:0] a;input [31:0] base;reg [31:0] off;begin off=a-base;tagof=(off/2560/16)*40+((off%2560)/64);end endfunction
// Explicit sized arithmetic avoids concatenation width ambiguity.
function [7:0] px;input [31:0] a;input [31:0] base;begin px=(((a-base)/2560)%16)*16+(((a-base)%2560)/4)%16;end endfunction
function badreq;input [31:0] a;input [7:0] len;reg [32:0] stop;begin
 stop={1'b0,a}+(({25'b0,len}+1)<<2);
 badreq=!configured||a[1:0]!=0||a<fb||stop>({1'b0,fb}+height*33'd2560)||stop>33'h100000000;
end endfunction
function [31:0] tileaddr;input [15:0] t;input [31:0] base;begin tileaddr=base+(t/40)*40960+(t%40)*64;end endfunction
integer i,h0,h1,r0,r1;
wire wt=wl>1&&(fill||e_wstrb[7:4]!=0);
wire rt=rl>1&&ra[3:2]!=3;
wire [31:0] wa1=wa+4,ra1=ra+4;
always @* begin
 h0=-1;h1=-1;r0=-1;r1=-1;
 for(integer k=0;k<SLOTS;k=k+1)begin
 if(valid[k]&&tags[k]==tagof(wa,fb))h0=k;
 if(valid[k]&&tags[k]==tagof(wa1,fb))h1=k;
 if(valid[k]&&tags[k]==tagof(ra,fb))r0=k;
 if(valid[k]&&tags[k]==tagof(ra1,fb))r1=k;
 end
end
wire hv0=h0>=0&&(!SECTOR_LOAD||sectors[h0][px(wa,fb)>>2]);
wire hv1=h1>=0&&(!SECTOR_LOAD||sectors[h1][px(wa1,fb)>>2]);
wire rv0=r0>=0&&(!SECTOR_LOAD||sectors[r0][px(ra,fb)>>2]);
wire rv1=r1>=0&&(!SECTOR_LOAD||sectors[r1][px(ra1,fb)>>2]);
wire wh=hv0&&(!wt||hv1),rh=rv0&&(!rt||rv1);
wire idle=state==IDLE;
assign e_awready=idle&&configured&&!fault&&!wb&&!bv&&!cmd_valid;
assign e_arready=idle&&configured&&!fault&&!rb&&!cmd_valid;
assign e_wready=idle&&wb&&!fill&&!fault&&wh;
wire takew=idle&&wb&&!fault&&wh&&(fill||e_wvalid);
wire wok=fill||e_wlast==(wl==(wt?2:1));
wire loadr=idle&&rb&&rl!=0&&!fault&&rh&&(!pv||e_rready);
assign e_bvalid=bv;assign e_bresp=berr?2'b10:0;
assign e_rvalid=pv;assign e_rresp=rerr?2'b10:0;assign e_rlast=plast;
wire [31:0] qe,qo;
assign e_rdata=rerr?64'b0:podd?{(ptwo?qe:32'b0),qo}:{(ptwo?qo:32'b0),qe};
assign cmd_ready=idle&&!wb&&!rb&&!bv&&!pv&&!e_awvalid&&!e_arvalid;
assign done_valid=state==DONE;
wire [31:0] maddr=tileaddr(tags[victim],fb)+({25'b0,wordno}>>2)*2560+({30'b0,wordno[1:0]}<<4);
assign s_awaddr=COALESCE?wr_base:maddr;assign s_awlen=COALESCE?wr_count-1:0;assign s_awsize=4;
assign s_awvalid=state==WB_SEND&&!awsent;
assign s_wdata=wdout;assign s_wstrb=maskout;assign s_wlast=!COALESCE||wr_left==1;
assign s_wvalid=state==WB_SEND&&!wsent;assign s_bready=state==WB_B;
assign s_araddr=tileaddr(newtag,fb)+row*2560+(SECTOR_LOAD?run_start*16:0);assign s_arlen=SECTOR_LOAD?run_count-1:3;assign s_arsize=4;
assign s_arvalid=state==LOAD_AR&&((newtag/40)*16+row<height);assign s_rready=state==LOAD_R||state==DRAIN;
wire mread=state==WB_RD0||state==WB_RD1;
wire [7:0] mpix={wordno[5:0],2'b00}+(state==WB_RD1?2:0);
wire mwrite=state==LOAD_LO||state==LOAD_HI;
wire [7:0] lpix={row,beat,2'b00}+(state==LOAD_HI?2:0);
genvar bank;
generate for(bank=0;bank<2;bank=bank+1)begin:banks
 localparam integer BANK=bank;
 wire wsecond; assign wsecond=wa[2] ^ (BANK==1);
 wire [7:0] wp=wsecond?px(wa1,fb):px(wa,fb);
 wire [SW-1:0] slotw=wsecond?h1:h0;
 wire [3:0] wm=wsecond?(fill?4'hf:(e_wstrb[7:4]==8?0:e_wstrb[7:4])):(fill?4'hf:e_wstrb[3:0]);
 wire [31:0] dataw=fill?color:(wsecond?e_wdata[63:32]:e_wdata[31:0]);
 wire rsecond; assign rsecond=ra[2] ^ (BANK==1);
 wire [7:0] rp=rsecond?px(ra1,fb):px(ra,fb);
 wire [SW-1:0] slotr=rsecond?r1:r0;
 wire [BA-1:0] wridx=mwrite?{victim,lpix[7:1]}:{slotw,wp[7:1]};
 wire [BA-1:0] rdidx=mread?{victim,mpix[7:1]}:{slotr,rp[7:1]};
 wire [31:0] q;
 efx_bram_sdp #(.WIDTH(32),.AW(BA),.COLW(SLOTS==8?8:16)) data_ram(
 .clk(clk),.rclk(clk),.we(mwrite||(takew&&wok&&(!wsecond||wt))),
 .we_byte(mwrite?4'hf:wm),.waddr(wridx),
 .wdata(mwrite?(ld>>((state==LOAD_HI?64:0)+BANK*32)):dataw),
 .re(mread||loadr),.raddr(rdidx),.rdata(q));
 if(BANK==0)assign qe=q;else assign qo=q;
end endgenerate
wire wantw=wb&&(fill||e_wvalid)&&!wh;
wire wantr=rb&&rl!=0&&!rh;
task poison;begin fault<=1;done_error<=1;valid<=0;state<=HALT;end endtask
always @(posedge clk)begin
 if(reset)begin
 state<=IDLE;configured<=0;fault<=0;berr<=0;rerr<=0;done_error<=0;wb<=0;rb<=0;bv<=0;pv<=0;
 valid<=0;fifo<=0;victim<=0;fb<=0;height<=0;wa<=0;ra<=0;wl<=0;rl<=0;
 color<=0;fill<=0;podd<=0;ptwo<=0;plast<=0;fencing<=0;fslot<=0;wordno<=0;
 row<=0;beat<=0;newtag<=0;ld<=0;wdout<=0;maskout<=0;awsent<=0;wsent<=0;lowpair<=0;
 load_from_read<=0;run_count<=1;run_left<=1;run_start<=0;wr_count<=1;wr_left<=1;wr_start<=0;wr_base<=0;
 for(i=0;i<SLOTS;i=i+1)begin tags[i]<=0;sectors[i]<=0;end
 for(i=0;i<SLOTS*64;i=i+1)dirty[i]<=0;
 end else begin
 if(bv&&e_bready)bv<=0;
 if(pv&&e_rready)begin pv<=0;if(plast)rb<=0;end
 if(loadr)begin pv<=1;podd<=ra[2];ptwo<=rt;plast<=rl==(rt?2:1);ra<=ra+(rt?8:4);rl<=rl-(rt?2:1);end
 if(e_awvalid&&e_awready)begin
 wb<=1;berr<=0;wa<=e_awaddr;wl<={1'b0,e_awlen}+1;fill<=e_fill;color<=e_fill_color;
 if(badreq(e_awaddr,e_awlen))begin wb<=0;bv<=1;berr<=1;poison;end
 end
 if(e_arvalid&&e_arready)begin
 rb<=1;rerr<=0;ra<=e_araddr;rl<={1'b0,e_arlen}+1;
 if(badreq(e_araddr,e_arlen))begin rb<=0;pv<=1;rerr<=1;plast<=1;poison;end
 end
 if(takew)begin
 if(!wok)begin wb<=0;bv<=1;berr<=1;poison;end else begin
 if(fill||e_wstrb[3:0]!=0)dirty[h0*64+(px(wa,fb)>>2)]<=dirty[h0*64+(px(wa,fb)>>2)]|((fill?16'hf:{12'b0,e_wstrb[3:0]})<<({wa[3:2],2'b0}));
 if(wt&&(fill||(e_wstrb[7:4]!=8&&e_wstrb[7:4]!=0)))begin
 if(h0==h1&&(px(wa,fb)>>2)==(px(wa1,fb)>>2))
 dirty[h1*64+(px(wa1,fb)>>2)]<=dirty[h1*64+(px(wa1,fb)>>2)]|((fill?16'hf:{12'b0,e_wstrb[3:0]})<<({wa[3:2],2'b0}))|((fill?16'hf:{12'b0,e_wstrb[7:4]})<<({wa1[3:2],2'b0}));
 else dirty[h1*64+(px(wa1,fb)>>2)]<=dirty[h1*64+(px(wa1,fb)>>2)]|((fill?16'hf:{12'b0,e_wstrb[7:4]})<<({wa1[3:2],2'b0}));end
 wa<=wa+(wt?8:4);wl<=wl-(wt?2:1);
 if(wl==(wt?2:1))begin wb<=0;bv<=1;end
 end end
 case(state)
 IDLE:begin
 if(cmd_valid&&cmd_ready)begin
 done_error<=0;
 if(cmd_flush)begin fencing<=1;fslot<=0;victim<=0;wordno<=0;state<=SCAN;end
 else begin
 for(i=0;i<SLOTS*64;i=i+1)if(dirty[i]!=0)begin fault<=1;done_error<=1;end
 if(cfg_stride!=2560||cfg_screen_width!=640||cfg_screen_height==0||cfg_screen_height>720||cfg_fb_base[5:0]!=0||{1'b0,cfg_fb_base}+cfg_screen_height*33'd2560>33'h100000000||!(SLOTS==4||SLOTS==8))begin fault<=1;done_error<=1;configured<=0;end
 else begin fb<=cfg_fb_base;height<=cfg_screen_height;configured<=1;valid<=0;fifo<=0;end
 state<=DONE;
 end
 end else if(!pv&&!loadr&&!takew&&(wantw||wantr)&&!fault)begin
 fencing<=0;wordno<=0;
 if(SECTOR_LOAD)begin
 // Select the missing sector first, then distinguish tag miss vs sector miss.
 if(wantw)begin
 load_from_read<=0;
 newtag<=!hv0?tagof(wa,fb):tagof(wa1,fb);
 row<=!hv0?(px(wa,fb)>>4):(px(wa1,fb)>>4);
 beat<=!hv0?((px(wa,fb)>>2)&3):((px(wa1,fb)>>2)&3);
 if((!hv0?h0:h1)>=0)begin victim<=!hv0?h0:h1;state<=LOAD_PREP;end
 else begin victim<=fifo;state<=SCAN;end
 end else begin
 load_from_read<=1;
 newtag<=!rv0?tagof(ra,fb):tagof(ra1,fb);
 row<=!rv0?(px(ra,fb)>>4):(px(ra1,fb)>>4);
 beat<=!rv0?((px(ra,fb)>>2)&3):((px(ra1,fb)>>2)&3);
 if((!rv0?r0:r1)>=0)begin victim<=!rv0?r0:r1;state<=LOAD_PREP;end
 else begin victim<=fifo;state<=SCAN;end
 end
 end else begin
 victim<=fifo;
 newtag<=wantw?(h0<0?tagof(wa,fb):tagof(wa1,fb)):(r0<0?tagof(ra,fb):tagof(ra1,fb));
 state<=SCAN;
 end
 end
 end
 SCAN:begin
 if(wordno==64)begin
 if(fencing)begin
 if(fslot==SLOTS-1)state<=DONE;
 else begin fslot<=fslot+1;victim<=victim+1'b1;wordno<=0;end
 end else if(SECTOR_LOAD)begin
 tags[victim]<=newtag;valid[victim]<=1;sectors[victim]<=0;
 fifo<=fifo+1'b1;state<=LOAD_PREP;
 end else begin valid[victim]<=0;row<=0;beat<=0;state<=LOAD_AR;end
 end else if(COALESCE)begin
 wordno<=next_dirty;
 if(next_dirty<64)begin
 wr_start<=next_dirty;wr_count<=write_run;wr_left<=write_run;
 wr_base<=tileaddr(tags[victim],fb)+(next_dirty/4)*2560+(next_dirty%4)*16;
 awsent<=0;state<=WB_RD0;
 end
 end else if(valid[victim]&&dirty[victim*64+wordno]!=0)begin awsent<=0;state<=WB_RD0;end
 else wordno<=wordno+1;
 end
 WB_RD0:state<=WB_RD1;
 WB_RD1:begin lowpair<={qo,qe};state<=WB_PACK;end
 WB_PACK:begin wdout<={qo,qe,lowpair};maskout<=dirty[victim*64+wordno];wsent<=0;state<=WB_SEND;end
 WB_SEND:begin
 if(s_awvalid&&s_awready)awsent<=1;
 if(s_wvalid&&s_wready)wsent<=1;
 if((awsent||s_awready)&&(wsent||s_wready))begin
 if(COALESCE&&wr_left>1)begin wr_left<=wr_left-1;wordno<=wordno+1;state<=WB_RD0;end
 else state<=WB_B;
 end
 end
 WB_B:if(s_bvalid)begin
 if(s_bresp!=0)poison;
 else begin
 if(COALESCE)begin
 for(i=0;i<4;i=i+1)if(i<wr_count)dirty[victim*64+wr_start+i]<=0;
 end
 if(!COALESCE)dirty[victim*64+wordno]<=0;
 wordno<=wordno+1;state<=SCAN;
 end
 end
 LOAD_PREP:begin
 run_start<=beat;run_count<=read_run;run_left<=read_run;state<=LOAD_AR;
 end
 LOAD_AR:begin
 if((newtag/40)*16+row>=height)begin
 ld<=0;beat<=0;state<=LOAD_LO;
 end else if(s_arready)begin if(!SECTOR_LOAD)beat<=0;state<=LOAD_R;end
 end
 LOAD_R:if(s_rvalid)begin
 if(s_rresp!=0||s_rlast!=(SECTOR_LOAD?run_left==1:beat==3))begin poison;if(!s_rlast)state<=DRAIN;end
 else begin ld<=s_rdata;state<=LOAD_LO;end
 end
 LOAD_LO:state<=LOAD_HI;
 LOAD_HI:begin
 dirty[victim*64+row*4+beat]<=0;
 if(SECTOR_LOAD)begin
 sectors[victim][{row,beat}]<=1;
 if(run_left>1)begin run_left<=run_left-1;beat<=beat+1;state<=LOAD_R;end
 else state<=IDLE;
 end
 else if(beat==3)begin
 if(row==15)begin tags[victim]<=newtag;valid[victim]<=1;fifo<=fifo+1'b1;state<=IDLE;end
 else begin row<=row+1;state<=LOAD_AR;end
 end else begin beat<=beat+1;if((newtag/40)*16+row>=height)begin ld<=0;state<=LOAD_LO;end else state<=LOAD_R;end
 end
 DONE:if(done_ready)state<=fault?HALT:IDLE;
 DRAIN:if(s_rvalid&&s_rlast)state<=HALT;
 HALT:begin end
 default:poison;
 endcase
 end
end
endmodule
