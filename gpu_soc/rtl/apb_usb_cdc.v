`timescale 1ns/1ps
// One outstanding APB request. Mailbox payloads remain stable until acknowledged.
module apb_usb_cdc (
    input pclk, input uclk, input arst,
    input [7:0] paddr, input psel, input penable, input pwrite,
    input [31:0] pwdata, output [31:0] prdata,
    output pready, output pslverror,
    output reg awvalid, output [31:0] awaddr, input awready,
    output reg wvalid, output [31:0] wdata, output [3:0] wstrb,
    input wready, input bvalid, input [1:0] bresp, output bready,
    output reg arvalid, output [31:0] araddr, input arready,
    input rvalid, input [31:0] rdata, input [1:0] rresp, output rready
);
    reg req, ack, busy, done;
    reg [7:0] req_addr;
    reg [31:0] req_data, result, result_p;
    reg req_write, error_u, error_p;
    (* async_reg = "true" *) reg ack_meta, ack_sync;
    (* async_reg = "true" *) reg req_meta, req_sync;
    reg [2:0] state;
    localparam IDLE=0, WRITE=1, BRESP=2, READ=3, RRESP=4;
    (* async_reg = "true" *) reg [1:0] preset_sync, ureset_sync;
    always @(posedge pclk or posedge arst)
        if (arst) preset_sync <= 2'b11;
        else preset_sync <= {preset_sync[0], 1'b0};
    always @(posedge uclk or posedge arst)
        if (arst) ureset_sync <= 2'b11;
        else ureset_sync <= {ureset_sync[0], 1'b0};
    assign prdata = result_p;
    assign pready = done;
    assign pslverror = done && error_p;
    assign awaddr = {24'b0, req_addr};
    assign araddr = {24'b0, req_addr};
    assign wdata = req_data;
    assign wstrb = 4'hf;
    assign bready = state == BRESP;
    assign rready = state == RRESP;
    always @(posedge pclk or posedge preset_sync[1]) begin
        if (preset_sync[1]) begin
            req<=0; busy<=0; done<=0; req_addr<=0; req_data<=0;
            req_write<=0; result_p<=0; error_p<=0; ack_meta<=0; ack_sync<=0;
        end else begin
            ack_meta<=ack; ack_sync<=ack_meta;
            if (!busy && psel && penable) begin
                req_addr<=paddr; req_data<=pwdata; req_write<=pwrite;
                req<=~req; busy<=1;
            end
            if (busy && !done && ack_sync==req) begin
                result_p<=result; error_p<=error_u; done<=1;
            end
            if (done && psel && penable) begin
                busy<=0; done<=0;
            end
        end
    end
    always @(posedge uclk or posedge ureset_sync[1]) begin
        if (ureset_sync[1]) begin
            req_meta<=0; req_sync<=0; ack<=0; state<=IDLE;
            awvalid<=0; wvalid<=0; arvalid<=0; result<=0; error_u<=0;
        end else begin
            req_meta<=req; req_sync<=req_meta;
            case (state)
                IDLE: if (req_sync!=ack) begin
                    if (req_write) begin awvalid<=1; wvalid<=1; state<=WRITE; end
                    else begin arvalid<=1; state<=READ; end
                end
                WRITE: begin
                    if (awready) awvalid<=0;
                    if (wready) wvalid<=0;
                    if ((!awvalid || awready) && (!wvalid || wready)) state<=BRESP;
                end
                BRESP: if (bvalid) begin
                    result<=0; error_u<=|bresp; ack<=req_sync; state<=IDLE;
                end
                READ: if (arready) begin arvalid<=0; state<=RRESP; end
                RRESP: if (rvalid) begin
                    result<=rdata; error_u<=|rresp; ack<=req_sync; state<=IDLE;
                end
                default: state<=IDLE;
            endcase
        end
    end
endmodule
