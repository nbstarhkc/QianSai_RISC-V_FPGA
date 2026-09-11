// ARGB8888 bring-up engine: APB3 commands, AXI4 INCR bursts and a 16-word buffer.
// DMA is restricted to reserved DDR 0x00100000..0x003fffff. COPY is non-overlapping.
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
localparam IDLE=0, PREP=1, RA=2, RD=3, WA=4, WD=5, WB=6, NEXT=7, CHECK_MUL=8, CHECK_ADD=9, CHECK=10;
reg [3:0] state;
reg done, error;
reg [31:0] error_code, cycles, pixels, sequence_id, scratch;
reg [31:0] cfg_op, cfg_src, cfg_dst, cfg_width, cfg_height;
reg [31:0] cfg_ss, cfg_ds, cfg_color;
reg [31:0] src, dst, src_row, dst_row, ss, ds, color;
reg [15:0] width, remaining, rows;
reg copy_op, read_failed;
reg [4:0] beats, index;
reg [31:0] fifo[0:15];
wire busy = state != IDLE;
wire access = psel && penable;
wire write = access && pwrite && !pslverror;
reg [31:0] source_rows, dest_rows;
reg [63:0] source_end, dest_end;
wire dimensions_ok = cfg_width>0 && cfg_width<=2048 && cfg_height>0 && cfg_height<=2048;
wire dest_ok = cfg_dst>=32'h100000 && dest_end<=64'h400000 && cfg_dst[1:0]==0 && cfg_ds[1:0]==0 && cfg_ds>=cfg_width*4 && cfg_ds<=65532;
wire source_ok = cfg_src>=32'h100000 && source_end<=64'h400000 && cfg_src[1:0]==0 && cfg_ss[1:0]==0 && cfg_ss>=cfg_width*4 && cfg_ss<=65532;
wire overlap = ({32'b0,cfg_src}<dest_end) && ({32'b0,cfg_dst}<source_end);
reg [12:0] chunk;
always @* begin
 chunk = remaining<16 ? remaining : 13'd16;
 if(chunk > ((13'd4096-{1'b0,dst[11:0]})>>2)) chunk=(13'd4096-{1'b0,dst[11:0]})>>2;
 if(copy_op && chunk > ((13'd4096-{1'b0,src[11:0]})>>2)) chunk=(13'd4096-{1'b0,src[11:0]})>>2;
end
assign pready=1'b1;
// Configuration writes while busy and unaligned accesses are rejected.
assign pslverror=access && ((paddr[1:0]!=0) || (pwrite && busy && paddr!=16'h3c));
assign irq=done;
assign m_awaddr=dst;
assign m_araddr=src;
assign m_awlen={3'b0,beats}-8'd1;
assign m_arlen={3'b0,beats}-8'd1;
assign m_awvalid=state==WA;
assign m_arvalid=state==RA;
assign m_wvalid=state==WD;
assign m_wdata=copy_op ? fifo[index[3:0]] : color;
assign m_wstrb=4'hf;
assign m_wlast=index==beats-1;
assign m_bready=state==WB;
assign m_rready=state==RD;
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
  default: prdata=0;
 endcase
end
always @(posedge clk) begin
 if(reset) begin
  state<=IDLE; done<=0; error<=0; error_code<=0; cycles<=0; pixels<=0; sequence_id<=0; scratch<=0;
  cfg_op<=0; cfg_src<=0; cfg_dst<=0; cfg_width<=0; cfg_height<=0; cfg_ss<=0; cfg_ds<=0; cfg_color<=0;
  src<=0; dst<=0; src_row<=0; dst_row<=0; ss<=0; ds<=0; color<=0;
  width<=0; remaining<=0; rows<=0; copy_op<=0; read_failed<=0; beats<=0; index<=0;
  source_rows<=0; dest_rows<=0; source_end<=0; dest_end<=0;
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
    if(!ddr_ready || !dimensions_ok || !dest_ok || (cfg_op!=1 && cfg_op!=2) || (cfg_op==2 && (!source_ok || overlap))) begin
     done<=1; error<=1; error_code<=1; state<=IDLE;
    end else begin
     src<=cfg_src; dst<=cfg_dst; src_row<=cfg_src; dst_row<=cfg_dst;
     width<=cfg_width[15:0]; remaining<=cfg_width[15:0]; rows<=cfg_height[15:0];
     ss<=cfg_ss; ds<=cfg_ds; color<=cfg_color; copy_op<=cfg_op==2; state<=PREP;
    end
   end
   PREP: begin beats<=chunk[4:0]; index<=0; read_failed<=0; state<=copy_op ? RA : WA; end
   RA: if(m_arready) state<=RD;
   RD: if(m_rvalid) begin
    if(index<beats) fifo[index[3:0]]<=m_rdata;
    if(m_rresp!=0 || (m_rlast != (index==beats-1))) read_failed<=1;
    if(m_rlast) begin
     index<=0;
     if(read_failed || m_rresp!=0 || index!=beats-1) begin
      state<=IDLE; done<=1; error<=1; error_code<=2;
     end else state<=WA;
    end else if(index<31) index<=index+1;
   end
   WA: if(m_awready) begin index<=0; state<=WD; end
   WD: if(m_wready) begin
    if(index==beats-1) state<=WB;
    else index<=index+1;
   end
   WB: if(m_bvalid) begin
    if(m_bresp!=0) begin state<=IDLE; done<=1; error<=1; error_code<=3; end
    else begin pixels<=pixels+beats; state<=NEXT; end
   end
   NEXT: begin
    if(remaining==beats) begin
     if(rows==1) begin state<=IDLE; done<=1; end
     else begin
      rows<=rows-1; remaining<=width;
      src_row<=src_row+ss; dst_row<=dst_row+ds;
      src<=src_row+ss; dst<=dst_row+ds; state<=PREP;
     end
    end else begin remaining<=remaining-beats; src<=src+beats*4; dst<=dst+beats*4; state<=PREP; end
   end
  endcase
 end
end
endmodule
