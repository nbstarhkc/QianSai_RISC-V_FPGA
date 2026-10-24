`timescale 1ns/1ps
// Isolated consumer of perf_span_stream. Lengths are PIXELS minus one on
// the w2 port, not 64-bit beat counts. One span in flight, completion after B.
// Producer clips to a framebuffer row; consumer splits additionally at 4KiB.
// PIPELINE=0 preserves serial issue/wait baseline. PIPELINE=1 uses independent
// four-pixel elastic source/background registers and four explicit output slots.
// Output credits include operator in-flight beats; pixel_pair is never stalled.
module perf_span_blitter_w2 #(parameter PIPELINE=0)(
 input wire clk, reset,
 input wire desc_valid, output wire desc_ready,
 input wire [31:0] desc_dst_addr, input wire [6:0] desc_pixel_count,
 input wire [2:0] cfg_op,
 input wire cfg_key_en, cfg_alpha_key, input wire [31:0] cfg_key_color,
 input wire pix_valid, output wire pix_ready,
 input wire [31:0] pix_dst_addr, input wire [63:0] pix_src_rgba,
 input wire [1:0] pix_pixel_count, input wire [7:0] pix_wmask,
 input wire pix_last,
 output wire busy, output reg done_valid, done_error,
 output wire [31:0] m_araddr, output wire [7:0] m_arlen,
 output wire m_arvalid, input wire m_arready,
 input wire [63:0] m_rdata, input wire [1:0] m_rresp,
 input wire m_rlast, m_rvalid, output wire m_rready,
 output wire [31:0] m_awaddr, output wire [7:0] m_awlen,
 output wire m_awvalid, input wire m_awready,
 output wire [63:0] m_wdata, output wire [7:0] m_wstrb,
 output wire m_wlast, m_wvalid, input wire m_wready,
 input wire [1:0] m_bresp, input wire m_bvalid, output wire m_bready
);
 localparam IDLE=0, SETUP=1, AR=2, AW=3, RUN=4, OUT=5, RESP=6;
 reg [2:0] state;
 reg [31:0] base, source_next, raddr;
 reg [6:0] remaining, total_left, chunk, issued, returned;
 reg [2:0] op; reg key_en, alpha_key; reg [31:0] key_color;
 reg error;
 reg [127:0] src_hold, bg_hold;
 reg [15:0] mask_hold;
 reg [7:0] issue_mask;
 reg [2:0] src_count, bg_count;
 reg [1:0] issue_count;
 // Four explicit result slots; metadata advances with the operator pipeline.
 reg [72:0] wfifo[0:3];
 reg [1:0] whead,wtail;
 reg [2:0] wused,reserved;
 reg [7:0] meta0,meta1,meta2;
 reg [1:0] count0,count1,count2;
 wire fifo_pop=PIPELINE && m_wvalid && m_wready;
 wire fifo_push=PIPELINE && out_valid && pair_out_ready;
 wire pair_out_ready=PIPELINE ? 1'b1 : state==OUT && m_wready;
 wire fire=launch && op_ready;
 wire src_push=pix_valid && pix_ready;
 wire bg_push=m_rvalid && m_rready;
 wire [7:0] active_mask=PIPELINE?meta2:issue_mask;
 wire [1:0] active_count=PIPELINE?count2:issue_count;
 wire [3:0] result_lo=out_write[3:0]&active_mask[3:0];
 wire [3:0] result_hi=(out_write[7:4]==4'h8 ? 4'h0 : out_write[7:4])&active_mask[7:4];
 wire [7:0] result_mask={active_count==2?(result_hi==0?4'h8:result_hi):4'h0,result_lo};
 wire [10:0] page_pixels=(13'd4096-{1'b0,base[11:0]})>>2;
 wire [1:0] rcount=(raddr[3:2]!=3 && returned+1<chunk)?2:1;
 wire [1:0] n=(src_count>=2 && bg_count>=2 && issued+1<chunk)?2:1;
 wire op_ready, out_valid, out_last, out_en1;
 wire [63:0] out_pixel; wire [7:0] out_write;
 wire launch=state==RUN && src_count!=0 && bg_count!=0 && issued<chunk &&
             (!PIPELINE || reserved<4 || fifo_pop);
 assign desc_ready=state==IDLE;
 assign busy=state!=IDLE;
 assign pix_ready=state!=IDLE && state!=RESP &&
                  (PIPELINE ? src_count<=2 : src_count==0) && total_left!=0;
 assign m_araddr=base; assign m_awaddr=base;
 assign m_arlen=chunk-1'b1; assign m_awlen=chunk-1'b1;
 assign m_arvalid=state==AR; assign m_awvalid=state==AW;
 assign m_rready=state==RUN && (PIPELINE ? bg_count<=2 : bg_count==0) && returned<chunk;
 assign m_wvalid=PIPELINE ? wused!=0 : state==OUT && out_valid;
 assign m_wdata=PIPELINE ? wfifo[whead][63:0] :
                (issue_count==2?out_pixel:{32'b0,out_pixel[31:0]});
 // A masked upper pixel MUST still carry the bridge's pair-advance tag8.
 assign m_wstrb=PIPELINE ? wfifo[whead][71:64] : result_mask;
 assign m_wlast=PIPELINE ? wfifo[whead][72] : out_last;
 assign m_bready=state==RESP;
 pixel_pair u_pair(
  .clk(clk),.reset(reset),.in_valid(launch),.in_ready(op_ready),
  .in_last0(issued+n==chunk),.in_last1(issued+n==chunk),.en1(n==2),
  .op(op),.key_en(key_en),.alpha_key(alpha_key),
  .src0(src_hold[31:0]),.src1(src_hold[63:32]),
  .dst0(bg_hold[31:0]),.dst1(bg_hold[63:32]),
  .solid_pixel(32'b0),.key_color(key_color),
  .out_valid(out_valid),.out_last(out_last),.out_pixel(out_pixel),
  .out_write(out_write),.out_en1(out_en1),.out_ready(pair_out_ready));
 always @(posedge clk)begin
  if(reset)begin
   state<=IDLE;done_valid<=0;done_error<=0;error<=0;
   base<=0;source_next<=0;raddr<=0;remaining<=0;total_left<=0;
   chunk<=0;issued<=0;returned<=0;src_count<=0;bg_count<=0;
   src_hold<=0;bg_hold<=0;mask_hold<=0;issue_mask<=0;issue_count<=0;
   op<=0;key_en<=0;alpha_key<=0;key_color<=0;
   whead<=0;wtail<=0;wused<=0;reserved<=0;meta0<=0;meta1<=0;meta2<=0;count0<=0;count1<=0;count2<=0;
  end else begin
   done_valid<=0;done_error<=0;
   if(PIPELINE)begin
    // Reserve FIFO capacity at issue, including all three in-flight operator
    // stages. Never stall pixel_pair's asymmetric invalid upper lane pipeline.
    case({fire,fifo_pop})
     2'b10:reserved<=reserved+1'b1;
     2'b01:reserved<=reserved-1'b1;
     default:;
    endcase
    if(op_ready)begin
     meta0<=mask_hold[7:0];meta1<=meta0;meta2<=meta1;
     count0<=n;count1<=count0;count2<=count1;
    end
    if(fifo_push)begin wfifo[wtail]<={out_last,result_mask,out_pixel};wtail<=wtail+1'b1;end
    if(fifo_pop)whead<=whead+1'b1;
    case({fifo_push,fifo_pop})
     2'b10:wused<=wused+1'b1;
     2'b01:wused<=wused-1'b1;
     default:;
    endcase
    // Shift consumed pixels before appending independently accepted beats.
    if(fire || src_push)begin
     src_hold<=(src_hold>>(fire?n*32:0)) |
                (src_push?((pix_pixel_count==1?{96'b0,pix_src_rgba[31:0]}:{64'b0,pix_src_rgba})<<((src_count-(fire?n:0))*32)):128'b0);
     mask_hold<=(mask_hold>>(fire?n*4:0)) |
                (src_push?((pix_pixel_count==1?{12'b0,pix_wmask[3:0]}:{8'b0,pix_wmask})<<((src_count-(fire?n:0))*4)):16'b0);
     src_count<=src_count-(fire?n:0)+(src_push?pix_pixel_count:0);
    end
    if(fire || bg_push)begin
     bg_hold<=(bg_hold>>(fire?n*32:0)) |
                (bg_push?((rcount==1?{96'b0,m_rdata[31:0]}:{64'b0,m_rdata})<<((bg_count-(fire?n:0))*32)):128'b0);
     bg_count<=bg_count-(fire?n:0)+(bg_push?rcount:0);
    end
   end
   if(pix_valid && pix_ready)begin
    if(!PIPELINE)begin
     src_hold<=pix_src_rgba;mask_hold<=pix_wmask;src_count<=pix_pixel_count;
    end
    source_next<=source_next+pix_pixel_count*4;
    total_left<=total_left-pix_pixel_count;
    if(pix_dst_addr!=source_next || pix_pixel_count==0 || pix_pixel_count>2 ||
       pix_pixel_count>total_left || pix_last!=(pix_pixel_count==total_left))error<=1;
   end
   if(m_rvalid && m_rready)begin
    if(!PIPELINE)begin bg_hold<=m_rdata;bg_count<=rcount;end
    raddr<=raddr+rcount*4;
    returned<=returned+rcount;
    if(m_rresp!=0 || m_rlast!=(returned+rcount==chunk))error<=1;
   end
   case(state)
    IDLE:if(desc_valid)begin
     error<=0;
     if(desc_dst_addr[1:0]!=0 || desc_pixel_count==0 || desc_pixel_count>64 ||
        (cfg_op!=3 && cfg_op!=6))begin done_valid<=1;done_error<=1;end
     else begin
      base<=desc_dst_addr;source_next<=desc_dst_addr;
      remaining<=desc_pixel_count;total_left<=desc_pixel_count;
      op<=cfg_op;key_en<=cfg_key_en;alpha_key<=cfg_alpha_key;key_color<=cfg_key_color;
      src_count<=0;bg_count<=0;state<=SETUP;
     end
    end
    SETUP:begin
     chunk<=remaining<page_pixels?remaining:page_pixels;
     issued<=0;returned<=0;raddr<=base;state<=AR;
    end
    AR:if(m_arready)state<=AW;
    AW:if(m_awready)state<=RUN;
    RUN:begin
     if(launch && op_ready)begin
      issue_mask<=mask_hold[7:0];issue_count<=n;
      if(!PIPELINE)begin
       src_hold<=src_hold>>(n*32);mask_hold<=mask_hold>>(n*4);src_count<=src_count-n;
       bg_hold<=bg_hold>>(n*32);bg_count<=bg_count-n;
       state<=OUT;
      end
      issued<=issued+n;
     end
     if(PIPELINE && fifo_pop && m_wlast)state<=RESP;
    end
    OUT:if(m_wvalid && m_wready)state<=out_last?RESP:RUN;
    RESP:if(m_bvalid)begin
     if(remaining==chunk)begin
      done_valid<=1;done_error<=error || m_bresp!=0;state<=IDLE;
     end else begin
      error<=error || m_bresp!=0;
      remaining<=remaining-chunk;base<=base+chunk*4;state<=SETUP;
     end
    end
    default:state<=IDLE;
   endcase
  end
 end
`ifndef SYNTHESIS
 always @(posedge clk)if(!reset && PIPELINE)begin
  if(src_count>4 || bg_count>4 || wused>4 || reserved>4)$fatal(1,"elastic buffer overflow");
  if(fifo_push && wused==4 && !fifo_pop)$fatal(1,"unreserved result");
  if(fifo_pop && reserved==0)$fatal(1,"result credit underflow");
 end
`endif
endmodule
