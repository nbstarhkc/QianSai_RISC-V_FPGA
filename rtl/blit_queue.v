`timescale 1ns/1ps
module blit_queue(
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
// Ordered APB
// command FIFO. Legacy mode at reset preserves the original register
// interface and boot tests. In queued mode configuration writes update staging;
// writing 0x5c snapshots all 20 words, including burst cap. No framebuffer reads
// or CPU writes may cross a queue fence. A failed descriptor stops the queue.
// 50 QBL1 ID, 54 enable (idle only), 58 {fault,active,count}, 5c submit,
// 60 cumulative engine cycles, 64 completed commands, 68 first error code.
localparam Q_IDLE=0,Q_CONFIG=1,Q_START=2,Q_WAIT=3,Q_CYCLES=4,Q_ERROR=5;
reg enabled, fault;
reg [2:0] state;
reg [3:0] wp,rp;reg [4:0] index;
reg [4:0] count;
reg [639:0] staging, head;
(* ram_style = "block" *) reg [639:0] fifo [0:15];
reg [31:0] total_cycles,completed,first_error;
wire [31:0] core_data;
wire core_error,core_irq;
wire access=psel && penable;
wire extended=(paddr>=16'h0050&&paddr<16'h0070);
wire active=(state!=Q_IDLE);
wire push=access && pwrite && paddr==16'h005c && enabled && count<16 && !fault;
wire pop=enabled && state==Q_IDLE && count!=0 && !fault;
reg [15:0] core_addr;
reg [31:0] core_wdata;
reg core_sel,core_enable,core_write;
wire idle_safe=!active && count==0 && !core_irq_busy;
wire core_irq_busy=core_data[0]; // core address is STATUS while queued and idle
function [15:0] cfg_addr;
 input [4:0] n;
 begin case(n)
  0:cfg_addr=16'h0c; 1:cfg_addr=16'h10; 2:cfg_addr=16'h14;
  3:cfg_addr=16'h18; 4:cfg_addr=16'h1c; 5:cfg_addr=16'h20;
  6:cfg_addr=16'h24; 7:cfg_addr=16'h28; 8:cfg_addr=16'h40;
  9:cfg_addr=16'h44; 10:cfg_addr=16'h48;
  11:cfg_addr=16'h70;12:cfg_addr=16'h74;13:cfg_addr=16'h78;14:cfg_addr=16'h7c;
  15:cfg_addr=16'h80;16:cfg_addr=16'h84;17:cfg_addr=16'h88;18:cfg_addr=16'h8c;default:cfg_addr=16'h90;
 endcase end
endfunction
always @* begin
 core_addr=16'h04; core_wdata=0; core_sel=0; core_enable=0; core_write=0;
 if(!enabled && !extended) begin
  core_addr=paddr; core_wdata=pwdata; core_sel=psel;
  core_enable=penable; core_write=pwrite;
 end else if(enabled) begin
  case(state)
   Q_CONFIG: begin
    core_addr=cfg_addr(index); core_wdata=head[31:0];
    core_sel=1; core_enable=1; core_write=1;
   end
   Q_START: begin core_addr=16'h08; core_wdata=1; core_sel=1; core_enable=1; core_write=1; end
   Q_ERROR: core_addr=16'h34;
   Q_CYCLES: core_addr=16'h2c;
   default: core_addr=16'h04;
  endcase
 end
 if(enabled&&!active&&(paddr==16'h94||paddr==16'h98))core_addr=paddr;
 prdata=core_data;
 if(enabled && !extended) begin
  prdata=0;
  case(paddr)
   16'h00:prdata=32'h424c5431;
   16'h04:prdata={28'b0,ddr_ready,fault,(!active && count==0),(active || count!=0)};
   16'h0c:prdata=staging[31:0]; 16'h10:prdata=staging[63:32];
   16'h14:prdata=staging[95:64]; 16'h18:prdata=staging[127:96];
   16'h1c:prdata=staging[159:128]; 16'h20:prdata=staging[191:160];
   16'h24:prdata=staging[223:192]; 16'h28:prdata=staging[255:224];
   16'h40:prdata=staging[287:256]; 16'h44:prdata=staging[319:288];
   16'h48:prdata=staging[351:320];
   16'h4c:prdata=32'h41464631;16'h94,16'h98:prdata=core_data;
   16'h70:prdata=staging[383:352];16'h74:prdata=staging[415:384];16'h78:prdata=staging[447:416];
   16'h7c:prdata=staging[479:448];16'h80:prdata=staging[511:480];16'h84:prdata=staging[543:512];
   16'h88:prdata=staging[575:544];16'h8c:prdata=staging[607:576];16'h90:prdata=staging[639:608];
   default:prdata=0;
  endcase
 end
 case(paddr)
  16'h50:prdata=32'h51424c31;
  16'h54:prdata={31'b0,enabled};
  16'h58:prdata={22'b0,fault,active,3'b0,count};
  16'h60:prdata=total_cycles;
  16'h64:prdata=completed;
  16'h68:prdata=first_error;
  default:begin end
 endcase
end
assign pready=1'b1;
assign pslverror=access && ((paddr[1:0]!=0) ||
 (!enabled && !extended && core_error) ||
 (pwrite && paddr==16'h54 && (!idle_safe || fault)) ||
 (pwrite && paddr==16'h5c && (!enabled || count==16 || fault)));
assign irq=enabled ? (fault || (completed!=0 && !active && count==0)) : core_irq;
always @(posedge clk) begin
 if(reset) begin
  enabled<=0; fault<=0; state<=Q_IDLE; wp<=0; rp<=0; index<=0; count<=0;
  staging<=0; staging[351:320]<=32; head<=0;
  total_cycles<=0; completed<=0; first_error<=0;
 end else begin
  if(access && pwrite && !pslverror) begin
   case(paddr)
    16'h0c:staging[31:0]<=pwdata; 16'h10:staging[63:32]<=pwdata;
    16'h14:staging[95:64]<=pwdata; 16'h18:staging[127:96]<=pwdata;
    16'h1c:staging[159:128]<=pwdata; 16'h20:staging[191:160]<=pwdata;
    16'h24:staging[223:192]<=pwdata; 16'h28:staging[255:224]<=pwdata;
    16'h40:staging[287:256]<=pwdata; 16'h44:staging[319:288]<=pwdata;
    16'h48:staging[351:320]<=pwdata;
    16'h70:staging[383:352]<=pwdata;16'h74:staging[415:384]<=pwdata;16'h78:staging[447:416]<=pwdata;
    16'h7c:staging[479:448]<=pwdata;16'h80:staging[511:480]<=pwdata;16'h84:staging[543:512]<=pwdata;
    16'h88:staging[575:544]<=pwdata;16'h8c:staging[607:576]<=pwdata;16'h90:staging[639:608]<=pwdata;
    16'h54:enabled<=pwdata[0];
    default:begin end
   endcase
  end
  case({push,pop})
   2'b10:count<=count+1'b1;
   2'b01:count<=count-1'b1;
   default:begin end
  endcase
  if(push) begin fifo[wp]<=staging; wp<=wp+1'b1; end
  if(pop) begin head<=fifo[rp]; rp<=rp+1'b1; index<=0; state<=Q_CONFIG; end
  case(state)
   Q_CONFIG:begin
    head<=head>>32;
    if(index==19) state<=Q_START; else index<=index+1'b1;
   end
   Q_START:state<=Q_WAIT;
   Q_WAIT:if(core_data[1]) begin
    if(core_data[2]) begin fault<=1; state<=Q_ERROR; end
    else state<=Q_CYCLES;
   end
   Q_ERROR:begin first_error<=core_data; state<=Q_CYCLES; end
   Q_CYCLES:begin total_cycles<=total_cycles+core_data; completed<=completed+1'b1; state<=Q_IDLE; end
   default:begin end
  endcase
 end
end
blit_dma core(
 .clk(clk),.reset(reset),.ddr_ready(ddr_ready),
 .paddr(core_addr),.psel(core_sel),.penable(core_enable),.pwrite(core_write),
 .pwdata(core_wdata),.prdata(core_data),.pready(),.pslverror(core_error),.irq(core_irq),
 .m_awaddr(m_awaddr),.m_awlen(m_awlen),.m_awvalid(m_awvalid),.m_awready(m_awready),.m_wdata(m_wdata),.m_wstrb(m_wstrb),.m_wlast(m_wlast),.m_wvalid(m_wvalid),.m_wready(m_wready),.m_bresp(m_bresp),.m_bvalid(m_bvalid),.m_bready(m_bready),.m_araddr(m_araddr),.m_arlen(m_arlen),.m_arvalid(m_arvalid),.m_arready(m_arready),.m_rdata(m_rdata),.m_rresp(m_rresp),.m_rlast(m_rlast),.m_rvalid(m_rvalid),.m_rready(m_rready));
endmodule
