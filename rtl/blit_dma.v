// ARGB8888 engine: APB3 commands, AXI4 INCR bursts, ping-pong block buffers.
//
// Read and write run as two independent engines over two block buffers, so the
// read burst for block N+1 overlaps the write beats of block N. The AXI read
// and write channels are physically separate, so this is real concurrency, not
// just reordering. Read-ahead is bounded to one block because two buffers are
// two deep; the read engine waits for the buffer that is still being written.
//
// All pixel math lives in pixel_operator (solid / copy / color key / alpha),
// and op=4 reads the block's real destination pixels for src-over-dst.
module blit_dma(
 input wire clk, reset, ddr_ready,
 input wire [15:0] paddr,
 input wire psel, penable, pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pready, pslverror, irq,
 output wire [31:0] m_awaddr,
 output wire [7:0] m_awlen,
 output wire m_awvalid, input wire m_awready,
 output wire [31:0] m_wdata,
 output wire [3:0] m_wstrb,
 output wire m_wlast, m_wvalid, input wire m_wready,
 input wire [1:0] m_bresp, input wire m_bvalid, output wire m_bready,
 output wire [31:0] m_araddr,
 output wire [7:0] m_arlen,
 output wire m_arvalid, input wire m_arready,
 input wire [31:0] m_rdata,
 input wire [1:0] m_rresp,
 input wire m_rlast, m_rvalid, output wire m_rready
);
localparam IDLE=0, CHECK_MUL=1, CHECK_ADD=2, CHECK=3, RUN=4;
localparam R_IDLE=0, R_AR=1, R_RD=2, R_AR2=3, R_RD2=4, R_DONE=5, R_PUBLISH=6;
localparam W_IDLE=0, W_WA=1, W_WD=2, W_WB=3;

reg [2:0] state;
reg [2:0] r_state, w_state;
reg done, error;
reg [31:0] error_code, cycles, pixels, sequence_id, scratch;
reg [31:0] cfg_op, cfg_src, cfg_dst, cfg_width, cfg_height;
reg [31:0] cfg_ss, cfg_ds, cfg_color, cfg_key;
reg [7:0] cfg_alpha;
reg copy_op;
wire busy = state != IDLE;
wire access = psel && penable;
wire write = access && pwrite && !pslverror;
reg [31:0] source_rows, dest_rows;
reg [63:0] source_end, dest_end;
wire dimensions_ok = cfg_width>0 && cfg_width<=2048 && cfg_height>0 && cfg_height<=2048;
// DMA window: reads may come from anywhere above 0x1000 (the application image
// holds sprite atlases low in DDR); writes stay at/above 0x00100000 so the
// engine can never overwrite the running program. Upper bound 16 MiB.
wire dest_ok = cfg_dst>=32'h100000 && dest_end<=64'h1000000 && cfg_dst[1:0]==0 && cfg_ds[1:0]==0 && cfg_ds>=cfg_width*4 && cfg_ds<=65532;
wire source_ok = cfg_src>=32'h1000 && source_end<=64'h1000000 && cfg_src[1:0]==0 && cfg_ss[1:0]==0 && cfg_ss>=cfg_width*4 && cfg_ss<=65532;
wire overlap = ({32'b0,cfg_src}<dest_end) && ({32'b0,cfg_dst}<source_end);

// ---- block stream (computed by the read engine, consumed by the write engine) ----
reg [31:0] r_src, r_dst, r_src_row, r_dst_row, r_color;
reg [15:0] r_width, r_remaining, r_rows;
reg [8:0]  r_beats;
reg [8:0]  r_index;
reg        r_buf, r_dst_phase, r_fatal;
reg [31:0] rd_blocks;
reg [8:0]  b_beats [0:1];
reg [31:0] b_dst [0:1];
reg        b_last [0:1], b_valid [0:1], b_busy [0:1];
(* ram_style = "block" *) reg [31:0] fifo  [0:511];
(* ram_style = "block" *) reg [31:0] dfifo [0:511];

// ---- write engine ----
reg [8:0]  w_index;
reg [8:0]  w_beats;
reg [31:0] w_dst;
reg        w_buf, w_last;
reg [31:0] wr_blocks;

reg [12:0] chunk;
always @* begin
 chunk = r_remaining<256 ? r_remaining : 13'd256;
 if(chunk > ((13'd4096-{1'b0,r_dst[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_dst[11:0]})>>2;
 if(copy_op && chunk > ((13'd4096-{1'b0,r_src[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_src[11:0]})>>2;
end
wire [8:0] chunk8 = chunk[8:0];

assign pready=1'b1;
// Configuration writes while busy and unaligned accesses are rejected.
assign pslverror=access && ((paddr[1:0]!=0) || (pwrite && busy && paddr!=16'h3c));
assign irq=done;
assign m_awaddr=w_dst;
assign m_awlen=w_beats[7:0]-8'd1;
assign m_awvalid = (w_state==W_WA);
assign m_araddr = r_dst_phase ? r_dst : r_src;
assign m_arlen = r_beats[7:0]-8'd1;
assign m_arvalid = (r_state==R_AR) || (r_state==R_AR2);
assign m_bready = (w_state==W_WB);
assign m_rready = (r_state==R_RD) || (r_state==R_RD2);

// ---- Pixel operator: the single source of truth for pixel math ----
wire [1:0] op_sel = (cfg_op==1) ? 2'd0 : (cfg_op==2) ? 2'd1 : (cfg_op==3) ? 2'd2 : 2'd3;
wire [8:0] src_idx = {w_buf, w_index[7:0]};
wire [31:0] op_src = fifo[src_idx];
wire [31:0] op_dst = (cfg_op==4) ? dfifo[src_idx] : r_color;
wire op_in_valid = (w_state==W_WD) && (w_index < w_beats);
wire op_in_last = (w_index==w_beats-1);
wire op_in_ready, op_out_valid, op_out_write, op_out_last;
wire [31:0] op_out_pixel;
pixel_operator u_pixel_operator(
 .clk(clk), .reset(reset),
 .in_valid(op_in_valid), .in_ready(op_in_ready), .in_last(op_in_last), .op(op_sel),
 .src_pixel(op_src), .dst_pixel(op_dst), .solid_pixel(r_color),
 .color_key(cfg_key), .global_alpha(cfg_alpha),
 .out_valid(op_out_valid), .out_ready(m_wready), .out_last(op_out_last),
 .out_pixel(op_out_pixel), .out_write(op_out_write)
);
assign m_wvalid = op_out_valid;
assign m_wdata  = op_out_pixel;
assign m_wstrb  = op_out_write ? 4'hf : 4'b0000;
assign m_wlast  = op_out_valid && op_out_last;

always @* begin
 case(paddr)
  16'h00: prdata=32'h424c5431; // BLT1
  16'h04: prdata={28'b0,ddr_ready,error,done,busy};
  16'h0c: prdata=cfg_op;
  16'h10: prdata=cfg_src;
  16'h14: prdata=cfg_dst;
  16'h18: prdata=cfg_width;
  16'h1c: prdata=cfg_height;
  16'h20: prdata=cfg_ss;
  16'h24: prdata=cfg_ds;
  16'h28: prdata=cfg_color;
  16'h2c: prdata=cycles;
  16'h30: prdata=pixels;
  16'h34: prdata=error_code;
  16'h38: prdata=sequence_id;
  16'h3c: prdata=scratch;
  16'h40: prdata=cfg_key;
  16'h44: prdata={24'b0,cfg_alpha};
  default: prdata=0;
 endcase
end

integer bi;
always @(posedge clk) begin
 if(reset) begin
  state<=IDLE; r_state<=R_IDLE; w_state<=W_IDLE;
  done<=0; error<=0; error_code<=0; cycles<=0; pixels<=0; sequence_id<=0; scratch<=0;
  cfg_op<=0; cfg_src<=0; cfg_dst<=0; cfg_width<=0; cfg_height<=0; cfg_ss<=0; cfg_ds<=0; cfg_color<=0; cfg_key<=0; cfg_alpha<=8'hff;
  r_src<=0; r_dst<=0; r_src_row<=0; r_dst_row<=0; r_color<=0; r_width<=0; r_remaining<=0; r_rows<=0;
  r_beats<=0; r_index<=0; r_buf<=0; r_dst_phase<=0; r_fatal<=0; rd_blocks<=0;
  w_index<=0; w_beats<=0; w_dst<=0; w_buf<=0; w_last<=0; wr_blocks<=0;
  source_rows<=0; dest_rows<=0; source_end<=0; dest_end<=0;
  copy_op<=0;
  for(bi=0;bi<2;bi=bi+1) begin b_beats[bi]<=0; b_dst[bi]<=0; b_last[bi]<=0; b_valid[bi]<=0; b_busy[bi]<=0; end
 end else begin
  if(busy) cycles<=cycles+1;
  if(write) begin
   case(paddr)
    16'h0c: cfg_op<=pwdata;
    16'h10: cfg_src<=pwdata;
    16'h14: cfg_dst<=pwdata;
    16'h18: cfg_width<=pwdata;
    16'h1c: cfg_height<=pwdata;
    16'h20: cfg_ss<=pwdata;
    16'h24: cfg_ds<=pwdata;
    16'h28: cfg_color<=pwdata;
    16'h40: cfg_key<=pwdata;
    16'h44: cfg_alpha<=pwdata[7:0];
    16'h3c: scratch<=pwdata;
    16'h08: begin
     if(pwdata[1]) begin done<=0; error<=0; error_code<=0; end
     if(pwdata[0]) begin
      done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
      sequence_id<=sequence_id+1;
      state<=CHECK_MUL;
     end
    end
   endcase
  end
  case(state)
   CHECK_MUL: begin
    source_rows<=(cfg_height[15:0]-16'd1)*cfg_ss[15:0];
    dest_rows<=(cfg_height[15:0]-16'd1)*cfg_ds[15:0];
    state<=CHECK_ADD;
   end
   CHECK_ADD: begin
    source_end<={32'b0,cfg_src}+{32'b0,source_rows}+{32'b0,cfg_width}*4;
    dest_end<={32'b0,cfg_dst}+{32'b0,dest_rows}+{32'b0,cfg_width}*4;
    state<=CHECK;
   end
   CHECK: begin
    if(!ddr_ready || !dimensions_ok || !dest_ok || (cfg_op<1 || cfg_op>4) || (cfg_op>=2 && (!source_ok || overlap))) begin
     done<=1; error<=1; error_code<=1; state<=IDLE;
    end else begin
     copy_op<=cfg_op>=2;
     r_src<=cfg_src; r_dst<=cfg_dst; r_src_row<=cfg_src; r_dst_row<=cfg_dst; r_color<=cfg_color;
     r_width<=cfg_width[15:0]; r_remaining<=cfg_width[15:0]; r_rows<=cfg_height[15:0];
     r_beats<=chunk8; r_index<=0; r_buf<=0; r_dst_phase<=0; r_fatal<=0; rd_blocks<=0;
     r_state<=R_IDLE;
     w_index<=0; w_beats<=0; w_dst<=0; w_buf<=0; w_last<=0; wr_blocks<=0;
     w_state<=W_IDLE;
     for(bi=0;bi<2;bi=bi+1) begin b_valid[bi]<=0; b_busy[bi]<=0; end
     state<=RUN;
    end
   end
   RUN: begin
    // ---------------- read engine ----------------
    if(r_fatal) begin
     state<=IDLE; done<=1; error<=1; error_code<=2;
    end else case(r_state)
     R_IDLE: if(!b_valid[r_buf] && !b_busy[r_buf]) begin
      r_beats<=chunk8;
      if(copy_op) r_state<=R_AR;
      else begin
       // Solid fill needs no read: publish the block immediately.
       b_beats[r_buf]<=chunk8; b_dst[r_buf]<=r_dst;
       b_last[r_buf]<=((r_remaining==chunk8) && (r_rows==16'd1));
       b_valid[r_buf]<=1'b1; rd_blocks<=rd_blocks+1;
       if((r_remaining==chunk8) && (r_rows==16'd1)) r_state<=R_DONE;
       else begin
        if(r_remaining==chunk8) begin
         r_rows<=r_rows-1; r_remaining<=r_width;
         r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
         r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
        end else begin
         r_remaining<=r_remaining-chunk8; r_src<=r_src+chunk8*4; r_dst<=r_dst+chunk8*4;
        end
        r_buf<=~r_buf; r_state<=R_IDLE;
       end
      end
     end
     R_AR: if(m_arready) begin r_index<=0; r_state<=R_RD; end
     R_RD: if(m_rvalid) begin
      fifo[{r_buf,r_index[7:0]}]<=m_rdata;
      if(m_rresp!=0 || (m_rlast != (r_index==r_beats-1))) r_fatal<=1;
      if(m_rlast) begin
       if((cfg_op==4) && !r_dst_phase) begin r_dst_phase<=1; r_index<=0; r_state<=R_AR2; end
       else begin r_dst_phase<=0; r_state<=R_PUBLISH; end
      end else if(r_index<255) r_index<=r_index+1;
     end
     R_AR2: if(m_arready) begin r_index<=0; r_state<=R_RD2; end
     R_RD2: if(m_rvalid) begin
      dfifo[{r_buf,r_index[7:0]}]<=m_rdata;
      if(m_rresp!=0 || (m_rlast != (r_index==r_beats-1))) r_fatal<=1;
      if(m_rlast) begin r_dst_phase<=0; r_state<=R_PUBLISH; end
      else if(r_index<255) r_index<=r_index+1;
     end
     R_PUBLISH: begin
      b_beats[r_buf]<=r_beats; b_dst[r_buf]<=r_dst;
      b_last[r_buf]<=((r_remaining==r_beats) && (r_rows==16'd1));
      b_valid[r_buf]<=1'b1; rd_blocks<=rd_blocks+1;
      if((r_remaining==r_beats) && (r_rows==16'd1)) r_state<=R_DONE;
      else begin
       if(r_remaining==r_beats) begin
        r_rows<=r_rows-1; r_remaining<=r_width;
        r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
        r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
       end else begin
        r_remaining<=r_remaining-r_beats; r_src<=r_src+r_beats*4; r_dst<=r_dst+r_beats*4;
       end
       r_buf<=~r_buf; r_state<=R_IDLE;
      end
     end
     R_DONE: ; // nothing left to read
     default: r_state<=R_IDLE;
    endcase

    // ---------------- write engine (independent, overlaps reads) ----------------
    case(w_state)
     W_IDLE: if(b_valid[w_buf]) begin
      b_valid[w_buf]<=1'b0; b_busy[w_buf]<=1'b1;
      w_beats<=b_beats[w_buf]; w_dst<=b_dst[w_buf]; w_last<=b_last[w_buf];
      w_index<=0; w_state<=W_WA;
     end
     W_WA: if(m_awready) begin w_index<=0; w_state<=W_WD; end
     W_WD: begin
      if(op_in_valid && op_in_ready) w_index<=w_index+1;
      if(op_out_valid && m_wready && op_out_last) w_state<=W_WB;
     end
     W_WB: if(m_bvalid) begin
      b_busy[w_buf]<=1'b0;
      if(m_bresp!=0) begin state<=IDLE; done<=1; error<=1; error_code<=3; end
      else begin
       pixels<=pixels+w_beats; wr_blocks<=wr_blocks+1;
       if(w_last) begin state<=IDLE; done<=1; end
       else begin w_buf<=~w_buf; w_state<=W_IDLE; end
      end
     end
     default: w_state<=W_IDLE;
    endcase
   end
   IDLE: ; // keep the start-write assignment to state when idle
   default: state<=IDLE;
  endcase
 end
end
endmodule
