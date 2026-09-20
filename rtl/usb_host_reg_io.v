`timescale 1ns/1ps
// Single register command to AXI-Lite, with independent address/data handshakes.
module usb_host_reg_io (
    input clk, reset, req, write_op, input [7:0] addr, input [31:0] data,
    output reg done, output reg error, output reg [31:0] result,
    output reg awvalid, output [31:0] awaddr, input awready,
    output reg wvalid, output [31:0] wdata, output [3:0] wstrb, input wready,
    input bvalid, input [1:0] bresp, output bready,
    output reg arvalid, output [31:0] araddr, input arready,
    input rvalid, input [31:0] rdata, input [1:0] rresp, output rready
);
    reg [2:0] state;
    reg [7:0] address;
    reg [31:0] payload;
    reg [15:0] watchdog;
    assign awaddr={24'b0,address}; assign araddr={24'b0,address};
    assign wdata=payload; assign wstrb=4'hf;
    assign bready=state==2; assign rready=state==4;
    always @(posedge clk or posedge reset) begin
        if(reset) begin
            state<=0; done<=0; error<=0; result<=0; address<=0; payload<=0;
            awvalid<=0; wvalid<=0; arvalid<=0; watchdog<=0;
        end else begin
            done<=0;
            if(state!=0 && state!=5) watchdog<=watchdog+1'b1;
            case(state)
                0: if(req) begin
                    address<=addr; payload<=data; error<=0; watchdog<=0;
                    if(write_op) begin awvalid<=1; wvalid<=1; state<=1; end
                    else begin arvalid<=1; state<=3; end
                end
                1: begin
                    if(awready) awvalid<=0;
                    if(wready) wvalid<=0;
                    if((!awvalid || awready) && (!wvalid || wready)) state<=2;
                end
                2: if(bvalid) begin error<=|bresp; done<=1; state<=5; end
                3: if(arready) begin arvalid<=0; state<=4; end
                4: if(rvalid) begin result<=rdata; error<=|rresp; done<=1; state<=5; end
                5: if(!req) state<=0;
                default: state<=0;
            endcase
            // The local host is always responsive; a fault is reported, never CPU-stalling.
            if(&watchdog && state!=0 && state!=5) begin
                error<=1; done<=1; awvalid<=0; wvalid<=0; arvalid<=0; state<=5;
            end
        end
    end
endmodule
