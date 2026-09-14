`timescale 1ns/1ps
// One outstanding burst. Prefer scanout at burst boundaries; never switch a
// stalled AR payload or redirect a response before its accepted RLAST.
// The DDR master port is 128 bits wide, but the two clients issue different
// transfer sizes (scanout 16 B full-width bursts, blitter 4 B narrow bursts),
// so ARSIZE is part of the arbitrated payload and travels with the burst.
module axi_read_mux(
 input wire clk, reset,
 input wire [31:0] a_addr, b_addr,
 input wire [7:0] a_len, b_len,
 input wire [2:0] a_size, b_size,
 input wire a_valid, b_valid,
 output wire a_ready, b_ready,
 output wire [127:0] a_data, b_data,
 output wire [1:0] a_resp, b_resp,
 output wire a_last, b_last, a_rvalid, b_rvalid,
 input wire a_rready, b_rready,
 output wire [31:0] m_addr,
 output wire [7:0] m_len,
 output wire [2:0] m_size,
 output wire m_valid,
 input wire m_ready,
 input wire [127:0] m_data,
 input wire [1:0] m_resp,
 input wire m_last, m_rvalid,
 output wire m_rready
);
reg [1:0] state;
reg owner;
assign m_addr=owner ? b_addr : a_addr;
assign m_len=owner ? b_len : a_len;
assign m_size=owner ? b_size : a_size;
assign m_valid=state==1 && (owner ? b_valid : a_valid);
assign a_ready=state==1 && !owner && m_ready;
assign b_ready=state==1 && owner && m_ready;
assign a_data=m_data; assign b_data=m_data;
assign a_resp=m_resp; assign b_resp=m_resp;
assign a_last=m_last; assign b_last=m_last;
assign a_rvalid=state==2 && !owner && m_rvalid;
assign b_rvalid=state==2 && owner && m_rvalid;
assign m_rready=state==2 && (owner ? b_rready : a_rready);
always @(posedge clk) begin
 if(reset) begin state<=0; owner<=0; end
 else case(state)
  0: if(a_valid || b_valid) begin owner<=b_valid; state<=1; end
  1: if(m_valid && m_ready) state<=2;
  2: if(m_rvalid && m_rready && m_last) state<=0;
 endcase
end
endmodule
