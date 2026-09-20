`timescale 1ns/1ps
module tb_usb_gamepad_host;
    reg pclk=0,uclk=0,reset=1,locked=0;
    always #5 pclk=~pclk;
    always #10.4167 uclk=~uclk;
    reg [7:0] a=0;
    reg sel=0,en=0,wr=0;
    reg [31:0] wd=0;
    wire [31:0] rd;
    wire ready,err,dp_o,dm_o,oe;
    wire dp=oe?dp_o:1'b1;
    wire dm=oe?dm_o:1'b0;
    usb_gamepad_host #(.AUTONOMOUS(0)) dut(pclk,uclk,reset,locked,a,sel,en,wr,wd,rd,ready,err,dp,dm,dp_o,dm_o,oe);
    task access(input bit write_op,input [7:0] addr,input [31:0] data,output [31:0] result);
        integer watch;
        begin
            @(negedge pclk);sel=1;en=0;wr=write_op;a=addr;wd=data;
            @(negedge pclk);en=1;watch=0;
            do begin @(posedge pclk);watch++;if(watch>200) $fatal(1,"APB timeout");end while(!ready);
            if(err) $fatal(1,"APB error");result=rd;
            @(negedge pclk);sel=0;en=0;
        end
    endtask
    reg [31:0] value;
    integer tokens=0;
    reg prev_oe=0;
    always @(posedge uclk) begin prev_oe<=oe;if(oe&&!prev_oe) tokens<=tokens+1;end
    initial begin
        #100;reset=0;locked=1;#500;
        access(0,8'hfc,0,value);if(value!=32'h55534231) $fatal(1,"ID");
        access(1,0,32'h1e8,value);#500;
        access(0,4,0,value);if(value[1:0]!=1) $fatal(1,"FS attach detection");
        access(1,0,32'hc4,value);#1000;
        if(!oe || dp || dm) $fatal(1,"USB bus reset SE0");
        access(1,0,32'h1e8,value);#500;
        if(oe || !dp || dm) $fatal(1,"Bus release");
        access(1,8'h14,0,value);
        access(1,8'h18,32'he0690220,value);#100000;
        access(0,8'h1c,0,value);
        if(!value[28] || !value[29]) $fatal(1,"IN no-response timeout %x",value);
        access(1,0,32'h1e9,value);tokens=0;#3100000;
        if(tokens<2) $fatal(1,"SOF not running autonomously");
        locked=0;#100;if(oe) $fatal(1,"Outputs active after lock loss");
        locked=1;#500;access(0,8'hfc,0,value);
        $display("PASS: ID, attach, reset, release, IN timeout, SOF, PLL lock loss");$finish;
    end
    initial begin #5000000;$fatal(1,"Watchdog");end
endmodule
