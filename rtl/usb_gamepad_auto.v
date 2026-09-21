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
    output [31:0] game_state, output reg [31:0] reports, errors,
    output reg [15:0] buttons, lx, ly, rx, ry,
    output reg [7:0] lt, rt, output reg configured, valid,
    output [7:0] debug_state
);
    localparam BOOT=0, ATTACH=1, ATTACH_RESULT=2, RESET_BUS=3, RELEASE_BUS=4,
        ENUM_BEGIN=5, E_SETUP=6, E_SETUP_DONE=7, E_DATA=8, E_DATA_DONE=9,
        E_STATUS=10, E_STATUS_DONE=11, E_ADVANCE=12, POLL=13, POLL_DONE=14,
        RECOVER=15, DELAY=16, IO_WAIT=17,
        X_FLUSH=20, X_BYTES=21, X_LENGTH=22, X_TOKEN=23, X_WAIT=24,
        X_RESULT=25, X_DRAIN=26, X_STORE=27, X_FINISH=28;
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
    reg toggle;
    reg [15:0] a_count;
    reg left_q, right_q, up_q, down_q;
    reg [63:0] packet_payload;
    reg [7:0] packet_pid, response_pid;
    reg packet_in, packet_data1, packet_ok;
    reg [3:0] packet_ep;
    reg [6:0] packet_length, byte_index, received;
    reg [7:0] buffer [0:63];
    wire signed [15:0] new_lx={buffer[7],buffer[6]};
    wire signed [15:0] new_ly={buffer[9],buffer[8]};
    assign debug_state=state;
    assign game_state={a_count, state, 2'b0, (valid && buttons[12]),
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
            retries<=0; failures<=0; toggle<=0; a_count<=0; configured<=0;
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
                    else if(enum_step==0 && (received!=8 || buffer[0]!=18 || buffer[1]!=1 || buffer[7]!=64)) state<=RECOVER;
                    else if(enum_step==1 && (received!=18 || {buffer[11],buffer[10],buffer[9],buffer[8]}!=32'h028e045e)) state<=RECOVER;
                    else if(enum_step==2 && (received!=9 || buffer[0]!=9 || buffer[1]!=2 || buffer[5]==0)) state<=RECOVER;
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
                    state<=POLL;
                    if(response_pid==8'h5a && packet_ok) failures<=0;
                    else if(!packet_ok || (response_pid!=8'hc3 && response_pid!=8'h4b)) begin
                        errors<=errors+1'b1; failures<=failures+1'b1;
                        if(failures>=7) state<=RECOVER;
                    end else if(response_pid==(toggle ? 8'h4b : 8'hc3)) begin
                        toggle<=!toggle; failures<=0;
                        if(received>=20 && buffer[0]==0 && buffer[1]==20) begin
                            reports<=reports+1'b1; last_good<=millis; valid<=1;
                            buttons<={buffer[3],buffer[2]}; lx<=new_lx; ly<=new_ly;
                            rx<={buffer[11],buffer[10]}; ry<={buffer[13],buffer[12]};
                            lt<=buffer[4]; rt<=buffer[5];
                            if(buffer[3][4] && !buttons[12]) a_count<=a_count+1'b1;
                            left_q<=buffer[2][2] || new_lx < (left_q ? -16'sd4096 : -16'sd8192);
                            right_q<=buffer[2][3] || new_lx > (right_q ? 16'sd4096 : 16'sd8192);
                            up_q<=buffer[2][0] || new_ly > (up_q ? 16'sd4096 : 16'sd8192);
                            down_q<=buffer[2][1] || new_ly < (down_q ? -16'sd4096 : -16'sd8192);
                        end
                    end
                end
                RECOVER: begin
                    clear_input(); configured<=0; errors<=errors+1'b1;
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
                        packet_ok<=!value[30] && !value[29] && value[15:0]<=64;
                        if(packet_in && !value[30] && !value[29] && value[15:0]<=64 &&
                           (value[23:16]==8'hc3 || value[23:16]==8'h4b)) state<=X_DRAIN;
                        else state<=X_FINISH;
                    end
                X_DRAIN: if(byte_index<received) reg_access(0,8'h20,0,X_STORE);
                    else state<=X_FINISH;
                X_STORE: begin buffer[byte_index[5:0]]<=value[7:0]; byte_index<=byte_index+1'b1; state<=X_DRAIN; end
                X_FINISH: state<=packet_return;
                default: state<=BOOT;
            endcase
        end
    end
endmodule
