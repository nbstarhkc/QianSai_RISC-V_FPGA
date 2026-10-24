`timescale 1ns/1ps
`include "efx_bram_sdp.v"
// Explicitly selected private TILE_W x TILE_H ARGB target. NOT a DDR address interceptor.
// cmd_flush=0 snapshots geometry and preloads; cmd_flush=1 flushes dirty rows
// using the snapshot (cfg_* ignored). Hold commands until cmd_ready. Completion
// is held until done_ready; no new traffic is accepted while completion waits.
// TILE_W supports 16/32, TILE_H supports 1..16. Local byte offset range is
// [0,TILE_W*TILE_H*4), stride TILE_W*4, aligned 4. AWLEN remains <=256px.
// AWLEN/ARLEN count PIXELS minus one, not 64-bit transfers. Reads return two
// pixels except at 16-byte lane 3 or final pixel. Writes: high strobe !=0 tags
// a pair; high nibble 8 suppresses pixel1. Fill consumes no W, like bridge_w2.
// LOCAL_PIPE permits one read and one write concurrently. Callers
// must order reads after B for RAW; same-cycle same-pixel collision is undefined.
// Management accepts commands only after both local channels drain.
// Mode/DDR-source arbitration lives outside this unit.
// MGMT_BURST=0 retains the single-wide-word fallback. MGMT_BURST=1 issues
// one INCR burst per visible row segment, split at 4KiB (aligned 16px: 4 beats;
// unaligned: up to 5/9 for 16/32px). R is backpressured while committing each cached word;
// W packs the next word while holding burst ownership. No additional BRAM.
// External AXI wiring must supply INCR burst type (not a module output).
// Both modes preserve exact first/last strobes and wait for DDR B.
// Flush writes all visible pixels of dirty rows, preserving clipped/other bytes.
// A failed management operation invalidates the tile; retry requires preload.
// LOCAL_PIPE=0: 2 RAM10; LOCAL_PIPE=1: even/odd banks, 4 RAM10.
// Pipeline mode retires one 2px W per cycle and one 2px R per ready cycle
// after synchronous prefetch. Lane3 reads remain single per w2 protocol.
// MGMT_PIPE=1 with LOCAL_PIPE=1 commits/prepares two pixels per cycle,
// prefetches the next flush pair while packing, and skips invisible/clean rows.
// It adds no BRAM. LOCAL_PIPE=0 ignores MGMT_PIPE for safe fallback.
// Define PERF_TILE_MON in simulation for per-command hierarchical mon_* counters
// and MGMT_MON log rows; counters are absent in normal synthesis.
// No pixel register arrays; masks and tag8 retain exact byte semantics.
module perf_tile_target_w2 #(parameter MGMT_BURST=0, parameter LOCAL_PIPE=0, parameter MGMT_PIPE=0, parameter TILE_W=16, parameter TILE_H=16)(
 input wire clk, reset,
 input wire cmd_valid, output wire cmd_ready, input wire cmd_flush,
 input wire [31:0] cfg_fb_base, cfg_stride,
 input wire [15:0] cfg_screen_width, cfg_screen_height, cfg_tile_x, cfg_tile_y,
 output wire done_valid, input wire done_ready, output reg done_error,
 output reg tile_valid,
 input wire e_fill, input wire [31:0] e_fill_color,
 input wire [31:0] e_awaddr, input wire [7:0] e_awlen,
 input wire e_awvalid, output wire e_awready,
 input wire [63:0] e_wdata, input wire [7:0] e_wstrb,
 input wire e_wlast,e_wvalid, output wire e_wready,
 output wire [1:0] e_bresp, output wire e_bvalid, input wire e_bready,
 input wire [31:0] e_araddr, input wire [7:0] e_arlen,
 input wire e_arvalid, output wire e_arready,
 output wire [63:0] e_rdata, output wire [1:0] e_rresp,
 output wire e_rlast,e_rvalid, input wire e_rready,
 output wire [31:0] s_awaddr, output wire [7:0] s_awlen,
 output wire [2:0] s_awsize, output wire s_awvalid, input wire s_awready,
 output wire [127:0] s_wdata, output wire [15:0] s_wstrb,
 output wire s_wlast,s_wvalid, input wire s_wready,
 input wire [1:0] s_bresp, input wire s_bvalid, output wire s_bready,
 output wire [31:0] s_araddr, output wire [7:0] s_arlen,
 output wire [2:0] s_arsize, output wire s_arvalid, input wire s_arready,
 input wire [127:0] s_rdata, input wire [1:0] s_rresp,
 input wire s_rlast,s_rvalid, output wire s_rready
);
localparam CW=(TILE_W==32)?5:4;
localparam IW=CW+4, PIXELS=TILE_W*TILE_H;
wire [CW-1:0] tile_col=index[CW-1:0];
wire [3:0] tile_row=index[IW-1:CW];
localparam IDLE=0,DONE=1,SCAN=2,PRE_AR=3,PRE_R=4,FL_RD=5,
 FL_SEND=6,FL_B=7,WR_WAIT=8,WR_LO=9,WR_HI=10,WR_B=11,
 RD_LO=12,RD_HI=13,RD_OUT=14,RD_CAPTURE=15,PRE_STORE=16,FL_PACK=17,P_RD=18,P_WR=19;
reg [4:0] state;
localparam MP=MGMT_PIPE&&LOCAL_PIPE;
wire m_two=MP&&pa[3:2]!=3&&tile_col!=TILE_W-1&&gx+17'd1<{1'b0,sw};
wire [1:0] m_step=m_two?2:1;
wire m_word_end=pa[3:2]+{1'b0,m_step}>=4||{1'b0,tile_col}+m_step>=TILE_W||gx+{15'b0,m_step}>={1'b0,sw};
wire m_prefetch=MP&&state==FL_PACK&&!m_word_end;
wire [IW-1:0] m_next=index[IW-1:0]+{6'b0,m_step};
reg management_pair_odd;
always @(posedge clk)if(state==FL_RD||m_prefetch)management_pair_odd<=m_prefetch?m_next[0]:index[0];
wire [63:0] m_pair=management_pair_odd?{qeven,qodd}:{qodd,qeven};
reg [63:0] legacy_rdata;
reg pv,plast,podd,ptwo,pr_busy,pr_bad;
reg [IW:0] pr_index;
reg [8:0] pr_left;
wire p_read=LOCAL_PIPE&&pr_busy;
wire p_load=p_read&&pr_left!=0&&(!pv||e_rready);
wire p_two=pr_left>1&&pr_index[1:0]!=3;
wire pw_two=left>1&&(fill||e_wstrb[7:4]!=0);
wire pw_last=left==(pw_two?2:1);
wire pw_ok=!bad&&(fill||e_wlast==pw_last);
wire pw_take=LOCAL_PIPE&&state==P_WR&&(fill||e_wvalid);
wire [3:0] pw_hi=fill?4'hf:(e_wstrb[7:4]==4'h8 ? 4'h0 : e_wstrb[7:4]);
wire [IW-1:0] plus_index=index[IW-1:0]+1'b1;
wire [31:0] qeven,qodd;
assign e_rdata=p_read?(pr_bad?64'b0:(podd?{(ptwo?qeven:32'b0),qodd}:{(ptwo?qodd:32'b0),qeven})):legacy_rdata;
reg [127:0] cache_data,flush_data;
reg [15:0] flush_mask;
reg [27:0] cache_tag,flush_tag;
reg cache_valid;
reg [31:0] burst_base;
reg [3:0] burst_count,rx_left,tx_left;
reg rx_drain;
// At most 5/9 aligned wide words cover a 16/32-pixel unaligned tile row.
wire [16:0] row_pixels=({1'b0,sw}-gx < (TILE_W-tile_col)) ?
 {1'b0,sw}-gx : (TILE_W-tile_col);
wire [5:0] row_words=({4'b0,pa[3:2]}+row_pixels+17'd3)>>2;
wire [8:0] page_words=9'd256-{1'b0,pa[11:4]};
wire [3:0] next_count=MGMT_BURST ?
 (({3'b0,row_words}>page_words)?page_words[3:0]:row_words[3:0]) : 4'd1;
reg [31:0] fb,stride; reg [15:0] sw,sh,tx,ty;
reg [15:0] dirty;
reg flushing,err,bad,fill,pair_beat;
reg [IW:0] index;
reg [8:0] left;
reg [63:0] wd; reg [7:0] ws;
reg [31:0] color;
reg aw_sent,w_sent,rd_two;
wire [16:0] gx={1'b0,tx}+tile_col;
wire [16:0] gy={1'b0,ty}+{13'b0,tile_row};
wire visible=gx<{1'b0,sw} && gy<{1'b0,sh};
wire [63:0] pa={32'b0,fb}+gy*{32'b0,stride}+({47'b0,gx}<<2);
wire [63:0] cfg_end={32'b0,cfg_fb_base}+
 ({48'b0,cfg_screen_height}-64'd1)*{32'b0,cfg_stride}+
 ({48'b0,cfg_screen_width}<<2);
wire cfg_bad=cfg_fb_base[1:0]!=0 || cfg_stride[1:0]!=0 ||
 cfg_screen_width==0 || cfg_screen_height==0 ||
 {16'b0,cfg_screen_width}*32'd4>cfg_stride || cfg_end>64'h100000000;
function invalid_local;
 input [31:0] addr; input [7:0] len;
 reg [32:0] ending;
 begin ending={1'b0,addr}+(({25'b0,len}+33'd1)<<2);
 invalid_local=addr[1:0]!=0 || ending>PIXELS*4; end
endfunction
wire available=state==IDLE&&!done_valid;
assign e_awready=available&&tile_valid;
assign e_arready=LOCAL_PIPE?(!pr_busy&&tile_valid&&(state==IDLE||state==P_WR||state==WR_B)):available&&tile_valid&&!e_awvalid;
assign cmd_ready=available&&!pr_busy&&!e_awvalid&&!e_arvalid;
assign done_valid=state==DONE;
assign e_wready=state==WR_WAIT||(LOCAL_PIPE&&state==P_WR&&!fill);
assign e_bvalid=state==WR_B;
assign e_bresp=bad?2'b10:2'b00;
assign e_rvalid=p_read?pv:state==RD_OUT;
assign e_rresp=(p_read?pr_bad:bad)?2'b11:2'b00;
assign e_rlast=p_read?plast:left==(rd_two?9'd2:9'd1);
assign s_araddr=burst_base; assign s_arlen={4'b0,burst_count}-8'd1; assign s_arsize=4;
assign s_arvalid=state==PRE_AR; assign s_rready=state==PRE_R;
assign s_awaddr=MGMT_BURST?burst_base:{flush_tag,4'b0};
assign s_awlen=MGMT_BURST?({4'b0,burst_count}-8'd1):8'd0; assign s_awsize=4;
assign s_awvalid=(MGMT_BURST?(state==FL_RD||state==FL_PACK||state==FL_SEND):state==FL_SEND)&&!aw_sent;
assign s_wvalid=state==FL_SEND&&!w_sent;
assign s_wlast=!MGMT_BURST||tx_left==1;
assign s_bready=state==FL_B;
wire [31:0] ram_q;
assign s_wdata=flush_data;
assign s_wstrb=flush_mask;
wire ram_re=(state==FL_RD)||m_prefetch||(state==RD_LO&&!bad)||(state==RD_HI&&!bad);
wire [IW-1:0] ram_ra=m_prefetch?m_next:(state==RD_HI?index[IW-1:0]+8'd1:index[IW-1:0]);
wire pre_store=state==PRE_STORE&&!err;
wire local_store=(state==WR_LO||state==WR_HI)&&!bad;
wire [3:0] high_mask=ws[7:4]==4'h8 ? 4'h0 : ws[7:4];
wire [3:0] ram_mask=state==WR_HI?high_mask:(fill?4'hf:ws[3:0]);
wire [IW-1:0] ram_wa=state==WR_HI?index[IW-1:0]+8'd1:index[IW-1:0];
wire [31:0] ram_wd=pre_store?(cache_data >> {pa[3:2],5'b0}):
 (fill?color:(state==WR_HI?wd[63:32]:wd[31:0]));
generate if(!LOCAL_PIPE)begin:serial_ram
 efx_bram_sdp #(.WIDTH(32),.AW(IW),.COLW(16)) tile_ram(
 .clk(clk),.rclk(clk),.we(pre_store||local_store),
 .we_byte(pre_store?4'hf:ram_mask),.waddr(ram_wa),.wdata(ram_wd),
 .re(ram_re),.raddr(ram_ra),.rdata(ram_q));
 assign qeven=0;assign qodd=0;
end else begin:paired_ram
 reg management_odd;
 always @(posedge clk)if(ram_re)management_odd<=ram_ra[0];
 assign ram_q=management_odd?qodd:qeven;
 genvar bank;
 for(bank=0;bank<2;bank=bank+1)begin:banks
  wire second=index[0]!=bank;
  wire [IW-1:0] wi=second?plus_index:index[IW-1:0];
  wire pwe=pw_take&&pw_ok&&(!second||pw_two);
  wire [IW-1:0] mwi=second?plus_index:index[IW-1:0];
  wire mwe=MP&&pre_store?(!second||m_two):((pre_store||local_store)&&ram_wa[0]==bank);
  wire [31:0] mdata=cache_data >> ({pa[3:2],5'b0}+(second?7'd32:7'd0));
  wire [IW-1:0] mri=ram_ra[0]!=bank?(ram_ra+8'd1):ram_ra;
  wire [3:0] pmask=second?pw_hi:(fill?4'hf:e_wstrb[3:0]);
  wire [31:0] pdata=fill?color:(second?e_wdata[63:32]:e_wdata[31:0]);
  wire [IW-1:0] ri=pr_index[0]!=bank?(pr_index[IW-1:0]+8'd1):pr_index[IW-1:0];
  wire [31:0] q;
  efx_bram_sdp #(.WIDTH(32),.AW(IW-1),.COLW(16)) tile_ram(
   .clk(clk),.rclk(clk),.we(pwe||mwe),
   .we_byte(pwe?pmask:(pre_store?4'hf:ram_mask)),
   .waddr(pw_take?wi[IW-1:1]:((MP&&pre_store)?mwi[IW-1:1]:ram_wa[IW-1:1])),
   .wdata(pw_take?pdata:((MP&&pre_store)?mdata:ram_wd)),
   .re(p_load||ram_re),.raddr(p_read?ri[IW-1:1]:(MP?mri[IW-1:1]:ram_ra[IW-1:1])),.rdata(q));
  if(bank==0)assign qeven=q;else assign qodd=q;
 end
end endgenerate
// The shared FSM makes the RAM output hold throughout DDR W backpressure.
// Local W is buffered before RAM commit; B appears only after both commits.
task advance_scan;
 begin
  if(index==PIXELS-1)begin state<=DONE;done_error<=err;tile_valid<=!err;dirty<=0;end
  else begin index<=index+1'b1;state<=SCAN;end
 end
endtask
always @(posedge clk)begin
 if(reset)begin
  pv<=0;plast<=0;podd<=0;ptwo<=0;pr_busy<=0;pr_bad<=0;pr_index<=0;pr_left<=0;
  state<=IDLE;tile_valid<=0;done_error<=0;dirty<=0;err<=0;bad<=0;
  fb<=0;stride<=0;sw<=0;sh<=0;tx<=0;ty<=0;index<=0;left<=0;
  flushing<=0;fill<=0;pair_beat<=0;wd<=0;ws<=0;color<=0;
  aw_sent<=0;w_sent<=0;rd_two<=0;legacy_rdata<=0;
  burst_base<=0;burst_count<=1;rx_left<=0;tx_left<=0;rx_drain<=0;
  cache_valid<=0;cache_data<=0;cache_tag<=0;flush_data<=0;flush_mask<=0;flush_tag<=0;
 end else begin
 if(LOCAL_PIPE)begin
  if(e_arvalid&&e_arready)begin
   pr_busy<=1;pr_bad<=invalid_local(e_araddr,e_arlen);
   pr_index<={1'b0,e_araddr[IW+1:2]};pr_left<={1'b0,e_arlen}+1'b1;pv<=0;
  end
  if(p_read)begin
   if(e_rready)pv<=0;
   if(p_load)begin
    pv<=1;plast<=pr_left==(p_two?2:1);podd<=pr_index[0];ptwo<=p_two;
    pr_index<=pr_index+(p_two?2:1);pr_left<=pr_left-(p_two?2:1);
   end
   if(pv&&e_rready&&plast)begin pv<=0;pr_busy<=0;end
  end
 end
 if(s_awvalid&&s_awready)aw_sent<=1;
 case(state)
 IDLE:begin
  if(e_awvalid&&e_awready)begin
   index<={1'b0,e_awaddr[IW+1:2]};left<={1'b0,e_awlen}+1'b1;
   bad<=invalid_local(e_awaddr,e_awlen);fill<=e_fill;color<=e_fill_color;
   pair_beat<=0;state<=LOCAL_PIPE?P_WR:(e_fill?WR_LO:WR_WAIT);
  end else if(!LOCAL_PIPE&&e_arvalid&&e_arready)begin
   index<={1'b0,e_araddr[IW+1:2]};left<={1'b0,e_arlen}+1'b1;
   bad<=invalid_local(e_araddr,e_arlen);pv<=0;state<=LOCAL_PIPE?P_RD:RD_LO;
  end else if(cmd_valid&&cmd_ready)begin
   err<=0;done_error<=0;index<=0;flushing<=cmd_flush;
   cache_valid<=0;flush_data<=0;flush_mask<=0;
   if(cmd_flush)begin
    if(!tile_valid)begin state<=DONE;done_error<=1;end else state<=SCAN;
   end else begin
    fb<=cfg_fb_base;stride<=cfg_stride;sw<=cfg_screen_width;sh<=cfg_screen_height;
    tx<=cfg_tile_x;ty<=cfg_tile_y;tile_valid<=0;dirty<=0;
    if(cfg_bad)begin state<=DONE;done_error<=1;end else state<=SCAN;
   end
  end
 end
 DONE:if(done_ready)state<=IDLE;
 SCAN:if(!visible||(flushing&&!dirty[tile_row]))begin
       if(!MP)advance_scan;
       else if(tile_row==TILE_H-1)begin state<=DONE;done_error<=err;tile_valid<=!err;dirty<=0;end
       else index<=(tile_row+1'b1)*TILE_W;
      end
      else if(flushing)begin
       burst_base<={pa[31:4],4'b0};burst_count<=next_count;tx_left<=next_count;
       aw_sent<=0;w_sent<=0;state<=FL_RD;
      end else if(cache_valid&&cache_tag==pa[31:4])state<=PRE_STORE;
      else if(MGMT_BURST&&rx_left!=0)state<=PRE_R;
      else begin
       burst_base<={pa[31:4],4'b0};burst_count<=next_count;rx_left<=next_count;
       rx_drain<=0;state<=PRE_AR;
      end
 PRE_AR:if(s_arready)state<=PRE_R;
 PRE_R:if(s_rvalid)begin
  if(s_rresp!=0||s_rlast!=(rx_left==1))err<=1;
  if(rx_drain)begin
   if(s_rlast)begin rx_drain<=0;rx_left<=0;state<=PRE_STORE;end
  end else if(rx_left==1&&!s_rlast)begin
   rx_drain<=1;
  end else begin
   cache_data<=s_rdata;cache_tag<=pa[31:4];cache_valid<=1;
   rx_left<=s_rlast?0:rx_left-1'b1;state<=PRE_STORE;
  end
 end
 PRE_STORE:if(!MP)advance_scan;
 else if(index+{7'b0,m_step}>=PIXELS)begin
  state<=DONE;done_error<=err;tile_valid<=!err;dirty<=0;
 end else begin
  index<=index+{7'b0,m_step};
  if(!m_word_end)state<=PRE_STORE;
  else if(pa[3:2]+{1'b0,m_step}>=4&&{1'b0,tile_col}+m_step<TILE_W&&gx+{15'b0,m_step}<{1'b0,sw}&&rx_left!=0)
   state<=PRE_R;
  else state<=SCAN;
 end
 FL_RD:state<=FL_PACK;
 FL_PACK:begin
  flush_data<=flush_data|((MP?{64'b0,(m_two?m_pair:{32'b0,m_pair[31:0]})}:{96'b0,ram_q}) << {pa[3:2],5'b0});
  flush_mask<=flush_mask|((m_two?16'h00ff:16'h000f) << {pa[3:2],2'b0});
  flush_tag<=pa[31:4];
  if(m_word_end)begin
   if(MP)index<=index+{7'b0,m_step}-1'b1;
   if(!MGMT_BURST)aw_sent<=0;
   w_sent<=0;state<=FL_SEND;
  end else begin index<=index+{7'b0,m_step};state<=MP?FL_PACK:FL_RD;end
 end
 FL_SEND:begin
  if(s_wvalid&&s_wready)begin
   if(MGMT_BURST&&tx_left>1)begin
    tx_left<=tx_left-1'b1;flush_data<=0;flush_mask<=0;
    index<=index+1'b1;state<=FL_RD;
   end else w_sent<=1;
  end
  if((aw_sent||(s_awvalid&&s_awready))&&(w_sent||(s_wvalid&&s_wready&&s_wlast)))state<=FL_B;
 end
 FL_B:if(s_bvalid)begin
  flush_data<=0;flush_mask<=0;
  if(s_bresp!=0)err<=1;
  if(index==PIXELS-1)begin state<=DONE;done_error<=err||s_bresp!=0;
   tile_valid<=!(err||s_bresp!=0);dirty<=0;end
  else begin index<=index+1'b1;state<=SCAN;end
 end
 P_WR:if(pw_take)begin
  if(!pw_ok)bad<=1;
  if(pw_ok)begin
   if(fill||e_wstrb[3:0]!=0)dirty[tile_row]<=1;
   if(pw_two&&pw_hi!=0)dirty[plus_index[IW-1:CW]]<=1;
  end
  index<=index+(pw_two?2:1);left<=left-(pw_two?2:1);
  if(pw_last)state<=WR_B;
 end
 WR_WAIT:if(e_wvalid)begin
  wd<=e_wdata;ws<=e_wstrb;
  pair_beat<=e_wstrb[7:4]!=0&&left>1;
  if(e_wlast!=(left==((e_wstrb[7:4]!=0&&left>1)?2:1)))bad<=1;
  state<=WR_LO;
 end
 WR_LO:begin
  if(!bad&&(fill||ws[3:0]!=0))dirty[tile_row]<=1;
  if(pair_beat)state<=WR_HI;
  else begin index<=index+1'b1;left<=left-1'b1;
   state<=left==1?WR_B:(fill?WR_LO:WR_WAIT);end
 end
 WR_HI:begin
  if(!bad&&high_mask!=0)dirty[(index[IW-1:0]+8'd1)>>CW]<=1;
  index<=index+2;left<=left-2;state<=left==2?WR_B:WR_WAIT;
 end
 WR_B:if(e_bready)state<=IDLE;
 RD_LO:begin
  rd_two<=left>1&&index[1:0]!=3;state<=RD_HI;
 end
 RD_HI:begin
  legacy_rdata<={32'b0,bad?32'b0:ram_q};state<=RD_CAPTURE;
 end
 RD_CAPTURE:begin
  if(rd_two)legacy_rdata[63:32]<=bad?32'b0:ram_q;
  state<=RD_OUT;
 end
 RD_OUT:begin
  if(e_rready)begin
   index<=index+(rd_two?2:1);left<=left-(rd_two?2:1);
   if(e_rlast)state<=IDLE;else state<=RD_LO;
  end
 end
 default:state<=IDLE;
 endcase
 end
end
`ifdef PERF_TILE_MON
integer mon_cycles,mon_scan,mon_store,mon_read,mon_pack,mon_ar_wait,mon_r_wait,mon_aw_wait,mon_w_wait,mon_b_wait;
reg mon_active;
always @(posedge clk)begin
 if(reset)begin mon_active<=0;mon_cycles<=0;end
 else if(cmd_valid&&cmd_ready)begin
  mon_active<=1;mon_cycles<=0;mon_scan<=0;mon_store<=0;mon_read<=0;mon_pack<=0;
  mon_ar_wait<=0;mon_r_wait<=0;mon_aw_wait<=0;mon_w_wait<=0;mon_b_wait<=0;
 end else if(mon_active&&state!=DONE)begin
  mon_cycles<=mon_cycles+1;
  if(state==SCAN)mon_scan<=mon_scan+1;
  if(state==PRE_STORE)mon_store<=mon_store+1;
  if(state==FL_RD)mon_read<=mon_read+1;
  if(state==FL_PACK)mon_pack<=mon_pack+1;
  if(s_arvalid&&!s_arready)mon_ar_wait<=mon_ar_wait+1;
  if(s_rready&&!s_rvalid)mon_r_wait<=mon_r_wait+1;
  if(s_awvalid&&!s_awready)mon_aw_wait<=mon_aw_wait+1;
  if(s_wvalid&&!s_wready)mon_w_wait<=mon_w_wait+1;
  if(s_bready&&!s_bvalid)mon_b_wait<=mon_b_wait+1;
 end else if(mon_active&&state==DONE)begin
  mon_active<=0;
  $display("MGMT_MON pipe=%0d flush=%0d cycles=%0d scan=%0d store=%0d read=%0d pack=%0d ARwait=%0d Rwait=%0d AWwait=%0d Wwait=%0d Bwait=%0d",MP,flushing,mon_cycles,mon_scan,mon_store,mon_read,mon_pack,mon_ar_wait,mon_r_wait,mon_aw_wait,mon_w_wait,mon_b_wait);
 end
end
`endif
endmodule
