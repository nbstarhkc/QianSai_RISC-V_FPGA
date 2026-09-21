`timescale 1ns/1ps
// Bundled mailbox: source holds the complete input snapshot until acknowledged.
module usb_gamepad_snapshot (
    input uclk, pclk, ureset, preset,
    input [223:0] data_u, output reg [223:0] data_p
);
    reg [223:0] mailbox;
    reg req, ack;
    (* async_reg="true" *) reg req_meta, req_sync, ack_meta, ack_sync;
    always @(posedge uclk or posedge ureset) begin
        if(ureset) begin mailbox<=0; req<=0; ack_meta<=0; ack_sync<=0; end
        else begin
            ack_meta<=ack; ack_sync<=ack_meta;
            if(ack_sync==req) begin mailbox<=data_u; req<=!req; end
        end
    end
    always @(posedge pclk or posedge preset) begin
        if(preset) begin data_p<=0; ack<=0; req_meta<=0; req_sync<=0; end
        else begin
            req_meta<=req; req_sync<=req_meta;
            if(req_sync!=ack) begin data_p<=mailbox; ack<=req_sync; end
        end
    end
endmodule
