`timescale 1ns/1ps
module tb_usb_gamepad_auto;
    reg clk=0,reset=1;
    always #5 clk=~clk;
    wire req,wr; wire [7:0] addr; wire [31:0] data;
    reg done=0,error=0; reg [31:0] result=0;
    wire [31:0] game,reports,errors;
    wire [15:0] buttons,lx,ly,rx,ry; wire [7:0] lt,rt,debug_state;
    wire configured,valid;
    wire [7:0] reports8,errors8;
    reg out_pending=0; reg [7:0] out_level=0; reg [12:0] out_cmd=0;
    wire out_ack; wire [7:0] out_ok,out_fail;
    usb_gamepad_auto #(.MS_CYCLES(1000),.DEBOUNCE_MS(3),.RESET_MS(2),
        .RECOVERY_MS(5),.STALE_MS(20)) dut(clk,reset,req,wr,addr,data,done,error,result,
        game,reports8,errors8,buttons,lx,ly,rx,ry,lt,rt,configured,valid,debug_state,
        out_pending,out_level,out_cmd,out_ack,out_ok,out_fail);
    assign reports={24'b0,reports8}; assign errors={24'b0,errors8};
    reg attached=1,device_configured=0;
    integer fault=0,setup_count=0,poll_count=0,rx_index=0,tx_count=0,tx_length=0;
    reg [7:0] tx[0:7],buf_rx[0:63];
    reg [31:0] status=32'h10000000;
    reg [7:0] request_type=0,request_code=0,desc_type=0;
    integer wanted=0,device_address=0;
    reg dev_toggle=0;
    reg [15:0] pad_buttons=0; reg signed [15:0] pad_x=0,pad_y=0;
    reg busy=0; integer latency=0;
    reg saved_wr; reg [7:0] saved_addr; reg [31:0] saved_data;
    task transaction(input [31:0] token);
        integer n,j; reg [7:0] pid;
        begin
            n=0; pid=8'hd2; rx_index=0;
            for(j=0;j<64;j++) buf_rx[j]=0;
            if(token[15:9]!=device_address) $fatal(1,"Wrong USB address %x expected %d",token,device_address);
            if(token[23:16]==8'h2d) begin
                if(tx_length!=8 || tx_count!=8 || token[28]) $fatal(1,"Invalid SETUP packet");
                request_type=tx[0];request_code=tx[1];desc_type=tx[3];wanted={tx[7],tx[6]};
                setup_count++;
            end else if(token[23:16]==8'h69 && token[8:5]==0) begin
                pid=8'h4b;
                if(request_code==6) begin
                    n=wanted;
                    if(desc_type==1) begin
                        buf_rx[0]=18;buf_rx[1]=1;buf_rx[7]=64;
                        buf_rx[8]=8'h5e;buf_rx[9]=4;buf_rx[10]=8'h8e;buf_rx[11]=2;
                        if(fault==5) buf_rx[8]=0;
                    end else begin
                        buf_rx[0]=9;buf_rx[1]=2;buf_rx[2]=32;buf_rx[4]=1;buf_rx[5]=1;
                    end
                end else if(request_code==5) device_address=tx[2];
                else if(request_code==9) begin device_configured=1;dev_toggle=0;end
                else $fatal(1,"Unexpected control IN");
            end else if(token[23:16]==8'h69 && token[8:5]==1) begin
                if(!device_configured) $fatal(1,"Polled before configured");
                poll_count++; n=32;
                pid=dev_toggle ? 8'h4b : 8'hc3;
                if(fault==1) begin pid=8'h5a;n=0;end
                else if(fault==2) pid=dev_toggle ? 8'hc3 : 8'h4b;
                else if(fault==0 || fault==4) dev_toggle=!dev_toggle;
                buf_rx[0]=0;buf_rx[1]=20;
                buf_rx[2]=pad_buttons[7:0];buf_rx[3]=pad_buttons[15:8];
                buf_rx[6]=pad_x[7:0];buf_rx[7]=pad_x[15:8];
                buf_rx[8]=pad_y[7:0];buf_rx[9]=pad_y[15:8];
                if(fault==4) buf_rx[1]=0;
            end else if(token[23:16]==8'he1) begin
                if(tx_length!=0 || !token[28]) $fatal(1,"Bad control status OUT");
            end else $fatal(1,"Unexpected token %x",token);
            status=32'h10000000 | (pid<<16) | n;
            if(!attached) status=32'h30000000;
            if(fault==3 && token[8:5]==1) status=status|32'h40000000;
        end
    endtask
    always @(posedge clk) begin
        done<=0;
        if(reset) begin busy<=0;latency<=0;end
        else if(!busy && req) begin
            busy<=1;latency<=$urandom_range(1,5);
            saved_wr<=wr;saved_addr<=addr;saved_data<=data;
        end else if(busy && latency>0) begin
            latency<=latency-1;
            if(latency==1) begin
                done<=1;result<=0;
                if(saved_wr) begin
                    case(saved_addr)
                        0: begin
                            if(saved_data[8]) tx_count=0;
                            if(saved_data==32'hc4) begin device_address=0;device_configured=0;end
                        end
                        8'h20: begin if(tx_count>=8) $fatal(1,"TX overflow");tx[tx_count]=saved_data[7:0];tx_count++;end
                        8'h14: tx_length=saved_data;
                        8'h18: transaction(saved_data);
                        default: $fatal(1,"Unexpected register write %x",saved_addr);
                    endcase
                end else case(saved_addr)
                    4: result<=attached ? 1 : 0;
                    8'h1c: result<=status;
                    8'h20: begin if(rx_index>=64) $fatal(1,"RX overrun");result<=buf_rx[rx_index];rx_index++;end
                    default: $fatal(1,"Unexpected register read %x",saved_addr);
                endcase
            end
        end else if(busy && !req) busy<=0;
    end
    task wait_reports(input integer count);
        integer target,timeout;
        begin target=reports+count;timeout=0;
            while(reports<target) begin @(posedge clk); timeout++;
                if(timeout>500000) $fatal(1,"Reports timeout state=%d enum=%d setup=%d",debug_state,dut.enum_step,setup_count);
            end
            @(negedge clk);
        end
    endtask
    integer before_count,old_a;
    initial begin
        #100;reset=0;
        wait_reports(2);
        if(setup_count!=5 || !configured || !valid || errors) $fatal(1,"Enumeration");
        pad_x=-16000;pad_y=16000;pad_buttons=16'h1000;
        wait_reports(2);
        if(game[5:0]!=6'b101011 || game[31:16]!=1) $fatal(1,"Movement/A mapping %x",game);
        pad_x=-6000;pad_y=6000;wait_reports(1);
        if(!game[1] || !game[3]) $fatal(1,"Hysteresis hold");
        pad_x=-3000;pad_y=3000;pad_buttons=0;wait_reports(1);
        if(game[5:1]!=0) $fatal(1,"Release/deadzone");
        pad_buttons=16'h1000;wait_reports(1);pad_buttons=0;wait_reports(1);
        if(game[31:16]!=2) $fatal(1,"Short A press count");
        fault=2;before_count=reports;old_a=game[31:16];pad_buttons=16'h1000;
        repeat(7000) @(posedge clk);
        if(reports!=before_count || game[31:16]!=old_a) $fatal(1,"Duplicate DATA accepted");
        fault=0;pad_buttons=0;wait_reports(2);
        fault=3;before_count=reports;repeat(8000) @(posedge clk);
        if(reports!=before_count) $fatal(1,"CRC failure accepted");
        fault=0;wait_reports(2);
        fault=1;repeat(25000) @(posedge clk);
        if(valid || game[5:0]!=0) $fatal(1,"Stale input retained after NAK");
        fault=0;wait_reports(2);
        attached=0;repeat(50000) @(posedge clk);
        if(valid || configured || game[5:0]!=0) $fatal(1,"Disconnect not cleared");
        attached=1;wait_reports(2);
        if(setup_count<10) $fatal(1,"Re-enumeration not performed");
        $display("PASS: hardware enumeration, directions/deadzone, short A, duplicate/CRC/NAK, stale clear, reconnect");$finish;
    end
    initial begin #20000000;$fatal(1,"Watchdog state=%d",debug_state);end
endmodule
