`timescale 1ns/1ps
// CPU -> USB request mailbox for one thing: a rumble level. The board runs at
// 100% of its logic capacity, so this is as small as the job allows - a single
// 16-bit register ({right, left} motor strengths), the request toggle, and the
// crossing logic. Endpoint, PID and the report template live in the packet
// engine because every 360 output report uses the same eight-byte shape.
module usb_gamepad_outbox (
    input uclk, pclk, ureset, preset,
    input wr1,                    // one-cycle strobe on the level write (b0)
    input [7:0] level_p,
    input wr_cmd,                 // one-cycle strobe on the command write (b4)
    input [12:0] cmd_p,           // {pid[7:0], ep[3:0], data1}
    output reg pending,
    output reg [7:0] level_u,
    output reg [12:0] cmd_u,
    input ack                     // engine toggles this once the packet is sent
);
    reg [7:0] lvl_q;
    reg [12:0] cmd_q;
    reg req_p, req_prev, ack_prev;
    (* async_reg="true" *) reg req_meta, req_sync, ack_sync;

    always @(posedge pclk or posedge preset) begin
        if(preset) begin lvl_q<=0; cmd_q<=13'h0692; req_p<=0; end
        else begin
            /* Default command: PID OUT on endpoint 2, DATA0 - what the wired 360
               pad uses. A wrong guess costs one application reflash, not a
               bitstream, because the firmware can rewrite it. */
            if(wr_cmd) cmd_q<=cmd_p;
            if(wr1) begin lvl_q<=level_p; req_p<=!req_p; end
        end
    end

    always @(posedge uclk or posedge ureset) begin
        if(ureset) begin
            pending<=0; level_u<=0; cmd_u<=13'h0692; req_meta<=0; req_sync<=0; req_prev<=0; ack_sync<=0;
        end else begin
            req_meta<=req_p; req_sync<=req_meta;
            ack_sync<=ack;
            // Latched on the crossing: the APB side held it still for two uclk
            // cycles before the request could arrive.
            if(req_sync!=req_prev) begin level_u<=lvl_q; cmd_u<=cmd_q; req_prev<=req_sync; pending<=1; end
            /* Clear on the ack's EDGE, not its level: the ack is a toggle that
               stays high after the first transfer, so a level test retired every
               later request in the same cycle it arrived - only the very first
               packet ever left the port, which is exactly why the pad started
               buzzing and then would not stop. */
            if(ack_sync!=ack_prev) begin ack_prev<=ack_sync; pending<=0; end
        end
    end
endmodule
