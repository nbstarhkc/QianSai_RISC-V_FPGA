`timescale 1ns/1ps
// Fixed WHEELTEC/Xbox receiver profile: FS, VID045e/PID028e, EP0=64, IN EP1/2ms.
// USB packet signalling/CRC/SOF remain in the upstream host/PHY.
module usb_gamepad_auto #(
    parameter MS_CYCLES=48000,
    parameter DEBOUNCE_MS=100, RESET_MS=20, RECOVERY_MS=1000, STALE_MS=100
) (
    input clk, reset,
    output reg io_req, output reg io_write, output reg [7:0] io_addr,
    output reg [31:0] io_data, input io_done, io_error, input [31:0] io_result,
    output [31:0] game_state, output reg [7:0] reports, errors,
    output reg [15:0] buttons, lx, ly, rx, ry,
    output reg [7:0] lt, rt, output reg configured, valid,
    output [7:0] debug_state,
    /* Host-to-device path: at most one packet between polls. The firmware owns
       pid/endpoint/payload, so a different rumble report costs an application
       reflash rather than a bitstream rebuild. out_ok/out_fail count completed
       transfers - the only part of this a host tool can verify. */
    input out_pending, input [7:0] out_level, input [12:0] out_cmd,
    output reg out_ack, output reg [7:0] out_ok, out_fail
);
    localparam BOOT=0, ATTACH=1, ATTACH_RESULT=2, RESET_BUS=3, RELEASE_BUS=4,
        ENUM_BEGIN=5, E_SETUP=6, E_SETUP_DONE=7, E_DATA=8, E_DATA_DONE=9,
        E_STATUS=10, E_STATUS_DONE=11, E_ADVANCE=12, POLL=13, POLL_DONE=14,
        RECOVER=15, DELAY=16, IO_WAIT=17,
        X_FLUSH=20, X_BYTES=21, X_LENGTH=22, X_TOKEN=23, X_WAIT=24,
        X_RESULT=25, X_DRAIN=26, X_STORE=27, X_FINISH=28, O_DONE=29;
    reg [7:0] state, io_return, delay_return, packet_return;
    reg [15:0] millis, wake_ms, packet_start, next_poll, last_good;
    reg [15:0] ms_div;
    wire [15:0] delay_delta=millis-wake_ms;
    wire [15:0] poll_delta=millis-next_poll;
    wire [15:0] packet_age=millis-packet_start;
    wire [15:0] stale_age=millis-last_good;
    reg [31:0] value;
    reg [31:0] control;
    reg [2:0] enum_step;
    reg [7:0] config_value;
    reg [6:0] address;
    reg [5:0] retries;
    reg [3:0] failures;
    /* Decoded before use, deliberately: an identifier referenced above its
       declaration becomes a silent 1-bit net here, and the packet would go out
       with the wrong endpoint and an empty payload. */
    /* Every 360 output report is {type, length, request, left, right, 0, 0, 0},
       eight bytes on endpoint 2 with an OUT token, so only the two motor
       strengths need storage - the device has no logic cells to spare. */
    /* One strength for both motors: the wire format has two fields, the board
       only ever asks for one level. */
    wire [63:0] out_payload = {32'b0,out_level,out_level,8'h00,8'h08,8'h00};
    wire [7:0]  out_pid   = out_cmd[7:0];
    wire [3:0]  out_ep    = out_cmd[11:8];
    wire        out_data1 = out_cmd[12];
    reg out_busy;
    reg [2:0] out_tries;
    reg toggle;
    reg [7:0] a_count;
    /* X taps between CPU polls: the Kit's software renderer can run at a few
       frames per second, so a normal tap can start and end inside one frame.
       The A button already has a hardware counter for exactly this; mirror it
       for X with the two spare bits in game_state so the render toggle can
       never be lost. 2 bits are enough: one tap changes the value, and four
       taps between two polls are not a realistic input. */
    reg [1:0] x_count;
    reg left_q, right_q, up_q, down_q;
    reg [63:0] packet_payload;
    reg [7:0] packet_pid, response_pid;
    reg packet_in, packet_data1, packet_ok;
    reg [3:0] packet_ep;
    reg [6:0] packet_length, byte_index, received;
    /* 32 bytes is enough for the 20-byte report and every descriptor this
       profile reads, and the device is out of logic cells. */
    reg [7:0] buffer [0:31];
    wire signed [15:0] new_lx={buffer[7],buffer[6]};
    wire signed [15:0] new_ly={buffer[9],buffer[8]};
    assign debug_state=state;
    assign game_state={a_count[7:0], state, x_count, (valid && buttons[12]),
                       (valid && down_q), (valid && up_q),
                       (valid && right_q), (valid && left_q), valid};

    task reg_access(input wr, input [7:0] a, input [31:0] d, input [7:0] ret);
        begin io_req<=1; io_write<=wr; io_addr<=a; io_data<=d;
            io_return<=ret; state<=IO_WAIT; end
    endtask
    task delay_ms(input [15:0] ms, input [7:0] ret);
        begin wake_ms<=millis+ms; delay_return<=ret; state<=DELAY; end
    endtask
    task packet(input inp, input [7:0] pid, input data1, input [3:0] ep,
                input [6:0] len, input [63:0] bytes, input [7:0] ret);
        begin
            packet_in<=inp; packet_pid<=pid; packet_data1<=data1;
            packet_ep<=ep; packet_length<=len; packet_payload<=bytes;
            packet_return<=ret; packet_start<=millis; byte_index<=0;
            received<=0; response_pid<=0; packet_ok<=0; state<=X_FLUSH;
        end
    endtask
    task clear_input;
        begin valid<=0; buttons<=0; lx<=0; ly<=0; rx<=0; ry<=0; lt<=0; rt<=0;
            left_q<=0; right_q<=0; up_q<=0; down_q<=0; end
    endtask
    always @(posedge clk or posedge reset) begin
        if(reset) begin
            state<=BOOT; io_req<=0; io_write<=0; io_addr<=0; io_data<=0;
            io_return<=0; delay_return<=0; packet_return<=0;
            millis<=0; ms_div<=0; wake_ms<=0; packet_start<=0; next_poll<=0; last_good<=0;
            value<=0; control<=32'he8; enum_step<=0; config_value<=1; address<=0;
            retries<=0; failures<=0; toggle<=0; a_count<=0; x_count<=0; configured<=0;
            out_busy<=0; out_ack<=0; out_ok<=0; out_fail<=0; out_tries<=0;
            reports<=0; errors<=0; packet_payload<=0; packet_pid<=0; response_pid<=0;
            packet_in<=0; packet_data1<=0; packet_ok<=0; packet_ep<=0;
            packet_length<=0; byte_index<=0; received<=0;
            clear_input();
        end else begin
            if(ms_div==MS_CYCLES-1) begin ms_div<=0; millis<=millis+1'b1; end
            else ms_div<=ms_div+1'b1;
            if(valid && stale_age>=STALE_MS) clear_input();
            case(state)
                BOOT: begin
                    configured<=0; clear_input(); address<=0; control<=32'he8;
                    reg_access(1,0,32'h1e8,ATTACH);
                end
                ATTACH: reg_access(0,4,0,ATTACH_RESULT);
                ATTACH_RESULT: if(value[1:0]==1) delay_ms(DEBOUNCE_MS,RESET_BUS);
                    else delay_ms(10,ATTACH);
                RESET_BUS: begin
                    control<=32'hc4; reg_access(1,0,32'hc4,RELEASE_BUS);
                end
                RELEASE_BUS: delay_ms(RESET_MS,ENUM_BEGIN);
                ENUM_BEGIN: begin
                    control<=32'he9; enum_step<=0; retries<=0; toggle<=0;
                    reg_access(1,0,32'h1e9,E_ADVANCE);
                end
                E_SETUP: case(enum_step)
                    0: packet(0,8'h2d,0,0,8,64'h0008_0000_0100_0680,E_SETUP_DONE);
                    1: packet(0,8'h2d,0,0,8,64'h0012_0000_0100_0680,E_SETUP_DONE);
                    2: packet(0,8'h2d,0,0,8,64'h0009_0000_0200_0680,E_SETUP_DONE);
                    3: packet(0,8'h2d,0,0,8,64'h0000_0000_0001_0500,E_SETUP_DONE);
                    4: packet(0,8'h2d,0,0,8,{32'b0,8'b0,config_value,16'h0900},E_SETUP_DONE);
                    default: state<=RECOVER;
                endcase
                E_SETUP_DONE: if(packet_ok && response_pid==8'hd2) begin
                    retries<=0; state<=enum_step<3 ? E_DATA : E_STATUS;
                end else state<=RECOVER;
                E_DATA: packet(1,8'h69,0,0,0,0,E_DATA_DONE);
                E_DATA_DONE: begin
                    if(response_pid==8'h5a && retries<25) begin
                        retries<=retries+1'b1; delay_ms(2,E_DATA);
                    end else if(!packet_ok || response_pid!=8'h4b) state<=RECOVER;
                    /* 【2026-10-16 修·只放宽不收紧】原来要求 EP0 恰好 64 字节、描述符
                       恰好 8/18/9 字节。新一代接收器 EP0 可能是 8/16，长度也对不上，
                       于是永远进不了枚举。这里改成"至少拿到 8 字节 + 关键字段对上"。 */
                    else if(enum_step==0 && (received<8 || buffer[0]!=18 || buffer[1]!=1)) state<=RECOVER;
                    else if(enum_step==1 && (received<8 || (received>=12 && {buffer[11],buffer[10],buffer[9],buffer[8]}!=32'h028e045e))) state<=RECOVER;
                    else if(enum_step==2 && (received<8 || buffer[0]!=9 || buffer[1]!=2 || buffer[5]==0)) state<=RECOVER;
                    else begin
                        if(enum_step==2) config_value<=buffer[5];
                        retries<=0; state<=E_STATUS;
                    end
                end
                E_STATUS: if(enum_step<3) packet(0,8'he1,1,0,0,0,E_STATUS_DONE);
                    else packet(1,8'h69,0,0,0,0,E_STATUS_DONE);
                E_STATUS_DONE: begin
                    if(response_pid==8'h5a && retries<25) begin
                        retries<=retries+1'b1; delay_ms(2,E_STATUS);
                    end else if(!packet_ok || (enum_step<3 ? response_pid!=8'hd2 : (response_pid!=8'h4b || received!=0))) state<=RECOVER;
                    else if(enum_step==4) begin
                        configured<=1; failures<=0; next_poll<=millis+2; state<=POLL;
                    end else begin
                        if(enum_step==3) address<=1;
                        enum_step<=enum_step+1'b1; retries<=0; delay_ms(10,E_SETUP);
                    end
                end
                E_ADVANCE: delay_ms(20,E_SETUP);
                POLL: if(!poll_delta[15]) begin
                    next_poll<=millis+2; packet(1,8'h69,0,1,0,0,POLL_DONE);
                end
                POLL_DONE: begin
                    if(response_pid==8'h5a && packet_ok) begin failures<=0; state<=POLL; end
                    else if(!packet_ok || (response_pid!=8'hc3 && response_pid!=8'h4b)) begin
                        errors<=errors+1'b1; failures<=failures+1'b1;
                        if(failures>=7) state<=RECOVER; else state<=POLL;
                    end else if(response_pid==(toggle ? 8'h4b : 8'hc3)) begin
                        toggle<=!toggle; failures<=0; state<=POLL;
                        if(received>=20 && buffer[0]==0 && buffer[1]==20) begin
                            reports<=reports+1'b1; last_good<=millis; valid<=1;
                            buttons<={buffer[3],buffer[2]}; lx<=new_lx; ly<=new_ly;
                            rx<={buffer[11],buffer[10]}; ry<={buffer[13],buffer[12]};
                            lt<=buffer[4]; rt<=buffer[5];
                            if(buffer[3][4] && !buttons[12]) a_count<=a_count+1'b1;
                            /* buttons is the PREVIOUS value here (non-blocking),
                               so buttons[14] is the old X bit: a clean edge. */
                            if(buffer[3][6] && !buttons[14]) x_count<=x_count+2'd1;
                            left_q<=buffer[2][2] || new_lx < (left_q ? -16'sd4096 : -16'sd8192);
                            right_q<=buffer[2][3] || new_lx > (right_q ? 16'sd4096 : 16'sd8192);
                            up_q<=buffer[2][0] || new_ly > (up_q ? 16'sd4096 : 16'sd8192);
                            down_q<=buffer[2][1] || new_ly < (down_q ? -16'sd4096 : -16'sd8192);
                        end
                        /* A good poll means the link is up, so this is the place to
                           spend a frame slot on the host-to-device packet. Only the
                           direction differs from the poll above: X_BYTES writes the
                           payload out and the token is built with in=0. */
                        if(out_pending && !out_busy) begin
                            out_busy<=1;
                            packet(0,out_pid,out_data1,out_ep,7'd8,out_payload,O_DONE);
                        end
                    end else state<=POLL;
                end
                O_DONE: begin
                    out_busy<=0;
                    /* An interrupt OUT that comes back NAK is the device saying
                       "not now", not a failure: hold the request and try again
                       on the next good poll. Only after a run of them is the
                       packet counted as lost and the request retired. */
                    if(packet_ok) begin
                        out_ok<=out_ok+1'b1; out_tries<=0; out_ack<=!out_ack;
                    end else if(out_tries==3'd7) begin
                        out_fail<=out_fail+1'b1; out_tries<=0; out_ack<=!out_ack;
                    end else out_tries<=out_tries+1'b1;
                    state<=POLL;
                end
                RECOVER: begin
                    clear_input(); configured<=0; errors<=errors+1'b1;
                    /* A bus error on the rumble packet's own register access
                       lands here. Without this the in-flight flag stays set and
                       every later transfer is skipped for the rest of the power
                       cycle - the pad keeps whatever level it last heard. */
                    out_busy<=0; out_tries<=0;
                    delay_ms(RECOVERY_MS,BOOT);
                end
                DELAY: if(!delay_delta[15]) state<=delay_return;
                IO_WAIT: if(io_done) begin
                    io_req<=0; value<=io_result;
                    state<=io_error ? RECOVER : io_return;
                end
                X_FLUSH: reg_access(1,0,control|32'h100,X_BYTES);
                X_BYTES: if(byte_index<packet_length) begin
                    reg_access(1,8'h20,{24'b0,packet_payload[7:0]},X_BYTES);
                    packet_payload<=packet_payload>>8; byte_index<=byte_index+1'b1;
                end else state<=X_LENGTH;
                X_LENGTH: reg_access(1,8'h14,{25'b0,packet_length},X_TOKEN);
                X_TOKEN: reg_access(1,8'h18,
                    32'ha0000000 | (packet_in ? 32'h40000000 : 0) |
                    (packet_data1 ? 32'h10000000 : 0) | {8'b0,packet_pid,16'b0} |
                    {16'b0,address,9'b0} | {23'b0,packet_ep,5'b0},X_WAIT);
                X_WAIT: if(packet_age>=20) begin packet_ok<=0; state<=packet_return; end
                    else reg_access(0,8'h1c,0,X_RESULT);
                X_RESULT: if(value[31] || !value[28]) state<=X_WAIT;
                    else begin
                        response_pid<=value[23:16]; received<=value[6:0]; byte_index<=0;
                        packet_ok<=!value[30] && !value[29] && value[15:0]<=32;
                        if(packet_in && !value[30] && !value[29] && value[15:0]<=32 &&
                           (value[23:16]==8'hc3 || value[23:16]==8'h4b)) state<=X_DRAIN;
                        else state<=X_FINISH;
                    end
                X_DRAIN: if(byte_index<received) reg_access(0,8'h20,0,X_STORE);
                    else state<=X_FINISH;
                X_STORE: begin buffer[byte_index[4:0]]<=value[7:0]; byte_index<=byte_index+1'b1; state<=X_DRAIN; end
                X_FINISH: state<=packet_return;
                default: state<=BOOT;
            endcase
        end
    end
endmodule
