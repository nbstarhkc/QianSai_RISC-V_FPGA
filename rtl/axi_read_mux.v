// Two outstanding bursts. Arbitration is ROUND-ROBIN at AR acceptance
// (a = blit engine, b = video scanout).
//
// Why not strict scanout priority: a scanout line burst is ~160 beats and the
// scanout requests continuously, so with "b wins whenever it asks" the blit
// engine's AR could wait a whole line (or several) for every 32-pixel chunk.
// On the board that showed up as heavy-phase frames of 350-900 ms where the
// engine's own cycle counter reported only ~10 ms of work (>95% stalled on
// reads). Round-robin gives the engine every other burst, which is far more
// than the scanout needs (it consumes ~80 MB/s out of a much faster DDR).
//
// The downstream port MUST preserve read response ordering (the top ties ARID
// to zero). Never switch a stalled AR payload or redirect before accepted RLAST.
module axi_read_mux(
 input wire clk, reset,
 input wire [31:0] a_addr, b_addr,
 input wire [7:0] a_len, b_len,
 input wire a_valid, b_valid,
 output wire a_ready, b_ready,
 output wire [31:0] a_data, b_data,
 output wire [1:0] a_resp, b_resp,
 output wire a_last, b_last, a_rvalid, b_rvalid,
 input wire a_rready, b_rready,
 output wire [31:0] m_addr,
 output wire [7:0] m_len,
 output wire m_valid,
 input wire m_ready,
 input wire [31:0] m_data,
 input wire [1:0] m_resp,
 input wire m_last, m_rvalid,
 output wire m_rready
);
// Two in-flight reads share one fixed AXI ID at the Sapphire port. AXI orders
// responses for that ID, so a two-entry owner FIFO suffices (no data reorder).
// AR ownership/payload are latched independently of the active R response.
reg issue_valid, issue_owner, last_owner;
reg [31:0] issue_addr;
reg [7:0] issue_len;
reg owners [0:1];
reg rd_ptr, wr_ptr;
reg [1:0] count;
wire next_owner = b_valid && (!a_valid || !last_owner);
wire owner = owners[rd_ptr];
wire push = m_valid && m_ready;
wire pop = m_rvalid && m_rready && m_last;
assign m_addr=issue_addr;
assign m_len=issue_len;
assign m_valid=issue_valid;
assign a_ready=issue_valid && !issue_owner && m_ready;
assign b_ready=issue_valid && issue_owner && m_ready;
assign a_data=m_data; assign b_data=m_data;
assign a_resp=m_resp; assign b_resp=m_resp;
assign a_last=m_last; assign b_last=m_last;
assign a_rvalid=(count!=0) && !owner && m_rvalid;
assign b_rvalid=(count!=0) && owner && m_rvalid;
assign m_rready=(count!=0) && (owner ? b_rready : a_rready);
always @(posedge clk) begin
 if(reset) begin
  issue_valid<=0; issue_owner<=0; last_owner<=0;
  issue_addr<=0; issue_len<=0; rd_ptr<=0; wr_ptr<=0; count<=0;
  owners[0]<=0; owners[1]<=0;
 end else begin
  if(!issue_valid && count<2 && (a_valid || b_valid)) begin
   issue_valid<=1; issue_owner<=next_owner;
   issue_addr<=next_owner ? b_addr : a_addr;
   issue_len<=next_owner ? b_len : a_len;
  end
  if(push) begin
   issue_valid<=0; last_owner<=issue_owner;
   owners[wr_ptr]<=issue_owner; wr_ptr<=~wr_ptr;
  end
  if(pop) rd_ptr<=~rd_ptr;
  case({push,pop})
   2'b10: count<=count+1'b1;
   2'b01: count<=count-1'b1;
   default: ;
  endcase
 end
end
endmodule
