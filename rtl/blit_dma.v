// Include the affine units from this registered project source as well: the
// Efinity GUI can retain an older XML file list across external source edits.
`include "rtl/sprite_cache.v"
`include "rtl/sprite_tint.v"
`timescale 1ns/1ps
// ARGB8888 blit engine v2: APB3 commands, AXI4 INCR bursts, ping-pong block buffers.
// DMA is restricted to reserved DDR 0x00100000..0x003fffff. COPY/BLEND are non-overlapping.
// op=1 Solid Fill, op=2 Block Copy, op=3 Alpha Blend; keying (flags bit0) applies to
// copy and blend, compares RGB24 only, and combines freely with blending. Register map
// is unchanged from v1; 0x48 is new and sets the per-block burst cap in beats
// (reset 32, max 256). The cap stays low by default on purpose: long fills raise
// DDR write pressure enough to starve the scanout reads shared through the SoC
// master port, which shows up as display underflow.
//
// v1 serialized every phase of a rectangle on one state machine: read background,
// read foreground, write, next block - the AXI bus sat idle whenever the engine
// thought. v2 splits read and write into two engines joined by two block buffers
// (ping-pong): while the write engine streams block N, the read engine already
// fills block N+1. The AXI read and write channels are physically separate, so
// this is real concurrency, not reordering; read-ahead is bounded to one block
// because there are only two buffers. Per-pixel math lives in pixel_operator.
//
// This module talks plain 32-bit AXI (SIZE=2): the DDR master port is 128 bits
// wide, but the SoC there ignores narrow transfers, so the widening is done by
// axi_bridge_128 sitting between this engine and the port. Keeping the engine
// 32-bit leaves the proven datapath untouched.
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
localparam IDLE=0, CHECK_MUL=1, CHECK_ADD=2, CHECK=3, RUN=4, CACHE_START=5, CACHE_WAIT=6;
localparam R_IDLE=0, R_BG_AR=1, R_BG_RD=2, R_SRC_AR=3, R_SRC_RD=4, R_PUBLISH=5, R_DONE=6, R_SAMPLE=7;
localparam W_IDLE=0, W_WA=1, W_WD=2, W_WB=3;
reg [2:0] state;
reg [2:0] r_state, w_state;
reg done, error;
reg [31:0] error_code, cycles, pixels, sequence_id, scratch;
reg [31:0] cfg_op, cfg_src, cfg_dst, cfg_width, cfg_height;
reg [31:0] cfg_ss, cfg_ds, cfg_color, cfg_key, cfg_flags;
reg [8:0] cfg_cap;
// op4: cached affine ARGB sprite; inverse matrix in signed Q16.16.
// 70={textureH,textureW},74=u0,78=v0,7c=du/dx,80=dv/dx,
// 84=du/dy,88=dv/dy,8c=multiplyRGBA,90=addRGB. flags[8]=force cache reload.
reg [31:0] cfg_tex,cfg_u,cfg_v,cfg_du,cfg_dv,cfg_ru,cfg_rv,cfg_tint,cfg_add;
wire affine=(cfg_op==4);
reg signed [31:0] sample_u,sample_v,row_u,row_v;
reg [8:0] sample_received;
reg sample_partial,sample_nonzero;
reg b_copy[0:1];reg w_copy;
wire tex_ready,tex_error,tex_valid,tint_valid;
wire [31:0] tex_pixel,tint_pixel,cache_hits,cache_misses;
wire [31:0] tex_araddr;wire [7:0] tex_arlen;
wire tex_arvalid,tex_rready;
wire cache_loading=(state==CACHE_START)||(state==CACHE_WAIT);
wire sample_feed=(state==RUN)&&(r_state==R_SAMPLE)&&(r_index<r_beats);
sprite_cache texture_cache(
 .clk(clk),.reset(reset),.start(state==CACHE_START),.force_reload(cfg_flags[8]),
 .source(cfg_src),.width(cfg_tex[6:0]),.height(cfg_tex[22:16]),
 .ready(tex_ready),.error(tex_error),.hits(cache_hits),.misses(cache_misses),
 .araddr(tex_araddr),.arlen(tex_arlen),.arvalid(tex_arvalid),.arready(m_arready),
 .rdata(m_rdata),.rresp(m_rresp),.rlast(m_rlast),.rvalid(m_rvalid&&cache_loading),.rready(tex_rready),
 .sample_valid(sample_feed),.sample_u(sample_u),.sample_v(sample_v),.pixel_valid(tex_valid),.pixel(tex_pixel));
sprite_tint shade(.clk(clk),.reset(reset),.valid(tex_valid),.pixel(tex_pixel),
 .tint(cfg_tint),.add(cfg_add),.out_valid(tint_valid),.out_pixel(tint_pixel));
wire busy = state != IDLE;
wire access = psel && penable;
wire write = access && pwrite && !pslverror;
reg [31:0] source_rows, dest_rows;
reg [63:0] source_end, dest_end;
// Reserved DDR window for the engine. 640x360 ARGB frames are 0xE1000 bytes;
// the window covers FB0 (1 MiB), FB1 (2 MiB) and the sprite atlas at 3 MiB.
localparam DMA_BASE=32'h00100000, DMA_END=32'h00400000;
wire dimensions_ok = cfg_width>0 && cfg_width<=2048 && cfg_height>0 && cfg_height<=2048;
wire dest_ok = cfg_dst>=DMA_BASE && dest_end<=DMA_END && cfg_dst[1:0]==0 && cfg_ds[1:0]==0 && cfg_ds>=cfg_width*4 && cfg_ds<=65532;
wire source_ok = cfg_src>=DMA_BASE && source_end<=DMA_END && cfg_src[1:0]==0 && cfg_ss[1:0]==0 && cfg_ss>=cfg_width*4 && cfg_ss<=65532;
wire overlap = ({32'b0,cfg_src}<dest_end) && ({32'b0,cfg_dst}<source_end);
wire reads_source = (cfg_op==2) || (cfg_op==3);
wire tex_shape_ok=cfg_tex[15:0]>=1&&cfg_tex[15:0]<=64&&cfg_tex[31:16]>=1&&cfg_tex[31:16]<=64;
wire tex_source_ok=cfg_src[1:0]==0 &&
 ((cfg_src>=DMA_BASE && source_end<=DMA_END) || (cfg_src>=32'h00800000 && source_end<=32'h00d00000));

// ---- block stream: the read engine produces, the write engine consumes ----
reg [31:0] r_src, r_dst, r_src_row, r_dst_row;
reg [15:0] r_width, r_remaining, r_rows;
reg [8:0] r_beats;
reg [8:0] r_index;
reg r_buf, r_bg_phase, r_fatal;
reg [31:0] r_fatcode;
reg [31:0] rd_blocks;
reg [8:0] b_beats [0:1];
reg [31:0] b_dst [0:1];
reg b_last [0:1], b_valid [0:1], b_busy [0:1];
(* ram_style = "block" *) reg [31:0] fifo [0:511];   // {buf,index}: foreground/source pixels
(* ram_style = "block" *) reg [31:0] dfifo [0:511];  // {buf,index}: background/dst pixels (blend)

// One physical foreground write port shared by DDR and affine sampler.
// Separate procedural writes infer a multi-port register array in Efinity.
wire fg_write=state==RUN&&((r_state==R_SRC_RD&&m_rvalid)||(r_state==R_SAMPLE&&tint_valid));
wire [8:0] fg_address={r_buf,affine?sample_received[7:0]:r_index[7:0]};
always @(posedge clk)if(fg_write)fifo[fg_address]<=affine?tint_pixel:m_rdata;

// ---- write engine ----
reg [8:0] w_index;
reg [8:0] w_beats;
reg [31:0] w_dst, w_color, w_key;
reg w_buf, w_last;
reg [31:0] wr_blocks;
reg copy_op;

integer bi;

// Per-block burst length: capped by the 0x48 register and by the 4 KiB DDR
// boundary split. Computed from the live r_src/r_dst so every block - including
// the first one right after CHECK - honours the boundary rules.
reg [12:0] chunk;
always @* begin
 chunk = r_remaining < {7'b0,cfg_cap} ? r_remaining[12:0] : {4'b0,cfg_cap};
 if(chunk > ((13'd4096-{1'b0,r_dst[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_dst[11:0]})>>2;
 if(reads_source && chunk > ((13'd4096-{1'b0,r_src[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_src[11:0]})>>2;
end
wire [8:0] chunk8 = chunk[8:0];
// Same-cycle read error detection: the burst drains to m_rlast and only then
// stops, so the AXI slave is never left mid-burst with a silent master.
wire bg_err_now  = (r_state==R_BG_RD)  && m_rvalid && (m_rresp!=0 || (m_rlast != (r_index==r_beats-9'd1)));
wire src_err_now = (r_state==R_SRC_RD) && m_rvalid && (m_rresp!=0 || (m_rlast != (r_index==r_beats-9'd1)));

assign pready=1'b1;
// Configuration writes while busy and unaligned accesses are rejected.
assign pslverror=access && ((paddr[1:0]!=0) || (pwrite && busy && paddr!=16'h3c));
assign irq=done;
assign m_awaddr=w_dst;
assign m_awlen=w_beats[7:0]-8'd1;   // cap<=256 keeps beats 1..256 -> len 0..255
assign m_arlen=cache_loading?tex_arlen:r_beats[7:0]-8'd1;
assign m_awvalid=(w_state==W_WA);
// The background phase reads dst, the foreground phase reads src; both stay
// stable for a whole burst, so the single read port serves a blend as two
// sequential bursts, exactly like v1.
assign m_araddr=cache_loading?tex_araddr:(r_bg_phase ? r_dst : r_src);
assign m_arvalid=cache_loading?tex_arvalid:((r_state==R_BG_AR)||(r_state==R_SRC_AR));
assign m_bready=(w_state==W_WB);
assign m_rready=cache_loading?tex_rready:((r_state==R_BG_RD)||(r_state==R_SRC_RD));


// ---- pixel operator: the single source of truth for per-pixel math ----
// Solid fill bypasses the pipeline entirely: it has no reads to overlap and no
// key to apply, so the operator's drain bubbles would only slow the clear.
wire solid_op = (cfg_op==1);
wire [1:0] op_sel = (cfg_op==1) ? 2'd0 : ((cfg_op==2)||(affine&&w_copy)) ? 2'd1 : 2'd2;
wire [8:0] src_idx = {w_buf, w_index[7:0]};
wire [31:0] op_src = (cfg_op==1) ? 32'b0 : fifo[src_idx];
wire [31:0] op_dst = ((cfg_op==3)||(affine&&!w_copy)) ? dfifo[src_idx] : 32'b0;
wire op_in_valid = (w_state==W_WD) && !solid_op && (w_index < w_beats);
wire op_in_last = (w_index==w_beats-9'd1);
wire op_in_ready, op_out_valid, op_out_write, op_out_last;
wire [31:0] op_out_pixel;
pixel_operator u_pixel_operator(
 .clk(clk), .reset(reset),
 .in_valid(op_in_valid), .in_last(op_in_last), .op(op_sel), .key_en(cfg_flags[0]), .alpha_key(affine),
 .src_pixel(op_src), .dst_pixel(op_dst), .solid_pixel(w_color), .key_color(w_key),
 .in_ready(op_in_ready),
 .out_valid(op_out_valid), .out_last(op_out_last), .out_pixel(op_out_pixel),
 .out_write(op_out_write), .out_ready(m_wready)
);
wire bypass_feed = solid_op && (w_state==W_WD) && (w_index < w_beats);
wire bypass_last = bypass_feed && (w_index==w_beats-9'd1);
assign m_wvalid= solid_op ? bypass_feed : op_out_valid;
// A keyed-out pixel writes nothing at all (all-zero strobe).
wire [31:0] wr_pixel = solid_op ? w_color : op_out_pixel;
wire        wr_en    = solid_op ? 1'b1    : op_out_write;
wire        w_beat   = m_wvalid && m_wready;
assign m_wdata = wr_pixel;
assign m_wstrb = wr_en ? 4'hf : 4'h0;
assign m_wlast = solid_op ? bypass_last  : (op_out_valid && op_out_last);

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
  16'h44: prdata=cfg_flags;
  16'h48: prdata={23'b0,cfg_cap};
  16'h4c: prdata=32'h41464631; // AFF1
  16'h70:prdata=cfg_tex;16'h74:prdata=cfg_u;16'h78:prdata=cfg_v;
  16'h7c:prdata=cfg_du;16'h80:prdata=cfg_dv;16'h84:prdata=cfg_ru;
  16'h88:prdata=cfg_rv;16'h8c:prdata=cfg_tint;16'h90:prdata=cfg_add;
  16'h94:prdata=cache_hits;16'h98:prdata=cache_misses;
  default: prdata=0;
 endcase
end
always @(posedge clk) begin
 if(reset) begin
  state<=IDLE; r_state<=R_IDLE; w_state<=W_IDLE;
  done<=0; error<=0; error_code<=0; cycles<=0; pixels<=0; sequence_id<=0; scratch<=0;
  cfg_op<=0; cfg_src<=0; cfg_dst<=0; cfg_width<=0; cfg_height<=0; cfg_ss<=0; cfg_ds<=0;
  cfg_tex<=0;cfg_u<=0;cfg_v<=0;cfg_du<=0;cfg_dv<=0;cfg_ru<=0;cfg_rv<=0;cfg_tint<=32'hffffffff;cfg_add<=0;
  sample_u<=0;sample_v<=0;row_u<=0;row_v<=0;sample_received<=0;sample_partial<=0;sample_nonzero<=0;w_copy<=0;
  cfg_color<=0; cfg_key<=0; cfg_flags<=0; cfg_cap<=9'd32;
  r_src<=0; r_dst<=0; r_src_row<=0; r_dst_row<=0; r_width<=0; r_remaining<=0; r_rows<=0;
  r_beats<=0; r_index<=0; r_buf<=0; r_bg_phase<=0; r_fatal<=0; r_fatcode<=0; rd_blocks<=0;
  w_index<=0; w_beats<=0; w_dst<=0; w_color<=0; w_key<=0; w_buf<=0; w_last<=0; wr_blocks<=0;
  copy_op<=0;
  source_rows<=0; dest_rows<=0; source_end<=0; dest_end<=0;
  for(bi=0;bi<2;bi=bi+1) begin b_copy[bi]<=0; b_beats[bi]<=0; b_dst[bi]<=0; b_last[bi]<=0; b_valid[bi]<=0; b_busy[bi]<=0; end
 end else begin
  if(busy) cycles<=cycles+1;
  if(write) begin
   case(paddr)
    16'h70:cfg_tex<=pwdata;16'h74:cfg_u<=pwdata;16'h78:cfg_v<=pwdata;
    16'h7c:cfg_du<=pwdata;16'h80:cfg_dv<=pwdata;16'h84:cfg_ru<=pwdata;
    16'h88:cfg_rv<=pwdata;16'h8c:cfg_tint<=pwdata;16'h90:cfg_add<=pwdata;
    16'h0c: cfg_op<=pwdata;
    16'h10: cfg_src<=pwdata;
    16'h14: cfg_dst<=pwdata;
    16'h18: cfg_width<=pwdata;
    16'h1c: cfg_height<=pwdata;
    16'h20: cfg_ss<=pwdata;
    16'h24: cfg_ds<=pwdata;
    16'h28: cfg_color<=pwdata;
    16'h40: cfg_key<=pwdata;
    16'h44: cfg_flags<=pwdata;
    16'h48: cfg_cap<= (pwdata[8:0]==9'd0) ? 9'd32 : ((pwdata[8:0]>9'd256) ? 9'd256 : pwdata[8:0]);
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
    // (height-1)*stride overflows 16 bits for tall rectangles (479*2560), which would
    // truncate dest_end and let an out-of-range rectangle slip past the bounds check.
    source_rows<=affine?({16'b0,cfg_tex[15:0]}*{16'b0,cfg_tex[31:16]}*4):(cfg_height-32'd1)*cfg_ss;
    dest_rows<=(cfg_height-32'd1)*cfg_ds;
    state<=CHECK_ADD;
   end
   CHECK_ADD: begin
    source_end<={32'b0,cfg_src}+{32'b0,source_rows}+(affine?64'b0:{32'b0,cfg_width}*4);
    dest_end<={32'b0,cfg_dst}+{32'b0,dest_rows}+{32'b0,cfg_width}*4;
    state<=CHECK;
   end
   CHECK: begin
    if(!ddr_ready || !dimensions_ok || !dest_ok || (cfg_op<1 || cfg_op>4) ||
       ((cfg_op==2 || cfg_op==3) && (!source_ok || overlap)) ||
       (affine && (!tex_shape_ok || !tex_source_ok || overlap))) begin
     done<=1; error<=1; error_code<=1; state<=IDLE;
    end else begin
     copy_op<=(cfg_op==2);
     r_src<=cfg_src; r_dst<=cfg_dst; r_src_row<=cfg_src; r_dst_row<=cfg_dst;
     r_width<=cfg_width[15:0]; r_remaining<=cfg_width[15:0]; r_rows<=cfg_height[15:0];
     r_index<=0; r_buf<=0; r_bg_phase<=0; r_fatal<=0; r_fatcode<=0; rd_blocks<=0;
     r_state<=R_IDLE;
     w_index<=0; w_beats<=0; w_dst<=0; w_color<=cfg_color; w_key<=cfg_key;
     w_buf<=0; w_last<=0; wr_blocks<=0;
     w_state<=W_IDLE;
     for(bi=0;bi<2;bi=bi+1) begin b_valid[bi]<=0; b_busy[bi]<=0; end
     sample_u<=cfg_u;sample_v<=cfg_v;row_u<=cfg_u;row_v<=cfg_v;
     state<=affine?CACHE_START:RUN;
    end
   end
   CACHE_START:state<=CACHE_WAIT;
   CACHE_WAIT:if(tex_ready)begin
    if(tex_error)begin done<=1;error<=1;error_code<=5;state<=IDLE;end
    else state<=RUN;
   end
   RUN: begin
    // ---------------- read engine ----------------
    case(r_state)
     R_IDLE: if(!r_fatal && !b_valid[r_buf] && !b_busy[r_buf]) begin
      r_beats<=chunk8;
      if(cfg_op==1) begin
       // Solid fill reads nothing: publish the block straight away.
       b_beats[r_buf]<=chunk8; b_dst[r_buf]<=r_dst;
       b_last[r_buf]<=((r_remaining<={7'b0,chunk8}) && (r_rows==16'd1));
       b_valid[r_buf]<=1'b1; rd_blocks<=rd_blocks+1;
       if(r_remaining<={7'b0,chunk8}) begin
        if(r_rows==16'd1) r_state<=R_DONE;
        else begin
         r_rows<=r_rows-1; r_remaining<=r_width;
         r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
         r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
         r_buf<=~r_buf;
        end
       end else begin
        r_remaining<=r_remaining-{7'b0,chunk8};
        r_src<=r_src+{21'b0,chunk8,2'b00}; r_dst<=r_dst+{21'b0,chunk8,2'b00};
        r_buf<=~r_buf;
       end
      end
      else if(affine)begin r_index<=0;sample_received<=0;sample_partial<=0;sample_nonzero<=0;r_state<=R_SAMPLE;end
      else if(cfg_op==2) r_state<=R_SRC_AR;
      else begin r_bg_phase<=1'b1; r_state<=R_BG_AR; end
     end
     R_BG_AR: if(m_arready) begin r_index<=0; r_state<=R_BG_RD; end
     R_BG_RD: if(m_rvalid) begin
      dfifo[{r_buf,r_index[7:0]}]<=m_rdata[31:0];
      if(bg_err_now) begin r_fatal<=1; r_fatcode<=32'd4; end
      if(m_rlast) begin
       r_index<=0; r_bg_phase<=1'b0;
       r_state<= (r_fatal || bg_err_now) ? R_DONE : (affine?R_PUBLISH:R_SRC_AR);
      end else if(r_index<255) r_index<=r_index+1;
     end
     R_SRC_AR: if(m_arready) begin r_index<=0; r_state<=R_SRC_RD; end
     R_SRC_RD: if(m_rvalid) begin

      if(src_err_now) begin r_fatal<=1; r_fatcode<=32'd2; end
      if(m_rlast) begin
       r_index<=0;
       r_state<= (r_fatal || src_err_now) ? R_DONE : R_PUBLISH;
      end else if(r_index<255) r_index<=r_index+1;
     end
     R_SAMPLE:begin
      if(sample_feed)begin r_index<=r_index+1'b1;sample_u<=sample_u+$signed(cfg_du);sample_v<=sample_v+$signed(cfg_dv);end
      if(tint_valid)begin

       sample_received<=sample_received+1'b1;
       if(tint_pixel[31:24]!=0)sample_nonzero<=1;
       if(tint_pixel[31:24]!=0&&tint_pixel[31:24]!=255)sample_partial<=1;
       if(sample_received==r_beats-1'b1)begin
        r_index<=0;
        if(sample_partial||(tint_pixel[31:24]!=0&&tint_pixel[31:24]!=255))begin r_bg_phase<=1;r_state<=R_BG_AR;end
        else r_state<=R_PUBLISH;
       end
      end
     end
     R_PUBLISH: begin
      // Binary-alpha rows need no destination read. Entirely transparent rows
      // issue neither a read nor a write, while preserving ordered completion.
      if(!affine||sample_nonzero)begin
       b_beats[r_buf]<=r_beats; b_dst[r_buf]<=r_dst;b_copy[r_buf]<=affine&&!sample_partial;
       b_last[r_buf]<=((r_remaining<={7'b0,r_beats}) && (r_rows==16'd1));
       b_valid[r_buf]<=1'b1; rd_blocks<=rd_blocks+1;r_buf<=~r_buf;
      end
      if(r_remaining<={7'b0,r_beats}) begin
       if(r_rows==16'd1) r_state<=R_DONE;
       else begin
        r_rows<=r_rows-1; r_remaining<=r_width;
        r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
        r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
        row_u<=row_u+$signed(cfg_ru);row_v<=row_v+$signed(cfg_rv);
        sample_u<=row_u+$signed(cfg_ru);sample_v<=row_v+$signed(cfg_rv);
        r_state<=R_IDLE;
       end
      end else begin
       r_remaining<=r_remaining-{7'b0,r_beats};
       r_src<=r_src+{21'b0,r_beats,2'b00}; r_dst<=r_dst+{21'b0,r_beats,2'b00};
       r_state<=R_IDLE;
      end
     end
     R_DONE: ; // nothing left to read
     default: r_state<=R_IDLE;
    endcase

    // ---------------- write engine (independent, overlaps reads) ----------------
    case(w_state)
     W_IDLE: if(b_valid[w_buf]) begin
      b_valid[w_buf]<=1'b0; b_busy[w_buf]<=1'b1;
      w_copy<=b_copy[w_buf]; w_beats<=b_beats[w_buf]; w_dst<=b_dst[w_buf]; w_last<=b_last[w_buf];
      w_index<=0; w_state<=W_WA;
     end
     W_WA: if(m_awready) begin w_index<=0; w_state<=W_WD; end
     W_WD: begin
      if(solid_op) begin
       if(bypass_feed && m_wready) w_index<=w_index+1;
       if(bypass_last && m_wready) w_state<=W_WB;
      end else begin
       if(op_in_valid && op_in_ready) w_index<=w_index+1;
       if(op_out_valid && m_wready && op_out_last) w_state<=W_WB;
      end
     end
     W_WB: if(m_bvalid) begin
      b_busy[w_buf]<=1'b0;
      if(m_bresp!=0) begin
       state<=IDLE; done<=1; error<=1; error_code<=3;
       r_fatal<=1; // stop the read engine at the end of its current burst
      end else begin
       pixels<=pixels+w_beats; wr_blocks<=wr_blocks+1;
       if(w_last) begin state<=IDLE; done<=1; end
       else if(b_valid[~w_buf]) begin
        // fast-chain: the next block is already published, so take it without
        // the W_IDLE detour - the address beat goes out one cycle later.
        b_valid[~w_buf]<=1'b0; b_busy[~w_buf]<=1'b1;
        w_copy<=b_copy[~w_buf]; w_beats<=b_beats[~w_buf]; w_dst<=b_dst[~w_buf]; w_last<=b_last[~w_buf];
        w_buf<=~w_buf; w_index<=0; w_state<=W_WA;
       end else begin
        w_buf<=~w_buf; w_state<=W_IDLE;
       end
      end
     end
     default: w_state<=W_IDLE;
    endcase

    if(affine && r_state==R_DONE && w_state==W_IDLE && rd_blocks==wr_blocks &&
       !b_busy[0]&&!b_busy[1]&&!b_valid[0]&&!b_valid[1])begin state<=IDLE;done<=1;if(r_fatal)begin error<=1;error_code<=r_fatcode;end end
    // A read failure means the blit result is wrong: drain whatever burst the
    // write engine is on, then exit with the read error code.
    if(r_fatal && (w_state==W_IDLE) && !b_busy[0] && !b_busy[1] && !b_valid[0] && !b_valid[1]) begin
     state<=IDLE; done<=1; error<=1; error_code<=r_fatcode;
    end
   end
   IDLE: ; // start writes land here via the register-write case above
   default: state<=IDLE;
  endcase
 end
end
endmodule
