`timescale 1ns/1ps
module tb_usb_autonomous_host;
    reg pclk=0,uclk=0,reset=1,locked=0;
    always #5 pclk=~pclk;
    always #10.4167 uclk=~uclk;
    wire [31:0] data;
    wire ready,error,dp,dm,oe;
    wire input_dp=oe ? dp : 1'b1;
    wire input_dm=oe ? dm : 1'b0;
    usb_gamepad_host dut(pclk,uclk,reset,locked,8'h80,1'b0,1'b0,1'b0,32'b0,
        data,ready,error,input_dp,input_dm,dp,dm,oe);
    defparam dut.autonomous.controller.MS_CYCLES=480;
    defparam dut.autonomous.controller.DEBOUNCE_MS=2;
    defparam dut.autonomous.controller.RESET_MS=2;
    integer resets=0,setup_tokens=0;
    always @(posedge uclk) if(!reset && locked) begin
        if(dut.host.usb_ctrl_phy_opmode_q==2) resets++;
        if(dut.host.usb_xfer_token_wr_q && dut.host.usb_xfer_token_pid_bits_q==8'h2d) setup_tokens++;
    end
    initial begin
        #100;reset=0;locked=1;
        #2000000;
        if(resets==0 || setup_tokens==0) $fatal(1,"Autonomous controller cannot reach real USB host: resets=%d setup=%d state=%d",resets,setup_tokens,dut.autonomous.controller.state);
        if(dut.autonomous.controller.errors==0) $fatal(1,"Missing physical device response not detected");
        if(!ready || data[5:0]!=0) $fatal(1,"APB must remain responsive and neutral");
        locked=0;#100;if(oe || data!=0) $fatal(1,"Lock loss output/snapshot reset");
        $display("PASS: autonomous controller drives real host/PHY reset and SETUP; missing device timeout; always-ready APB; PLL loss");$finish;
    end
endmodule
