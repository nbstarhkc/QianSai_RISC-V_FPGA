`timescale 1ns/1ps
module tb_usb_gamepad_io;
    reg clk=0,pclk=0,reset=1;
    always #5 clk=~clk;
    always #7 pclk=~pclk;
    reg req=0,write_op=0;reg [7:0] addr=0;reg [31:0] data=0;
    wire done,error;wire [31:0] result,awaddr,wdata,araddr;wire [3:0] wstrb;
    wire awvalid,wvalid,arvalid,bready,rready;
    reg awready=0,wready=0,arready=0,bvalid=0,rvalid=0;
    reg [31:0] rdata=0;reg [1:0] bresp=0,rresp=0;
    reg have_aw=0,have_w=0;reg [7:0] saved_addr;reg [31:0] saved_data;
    reg [31:0] mem[0:63];integer writes=0,reads=0;
    usb_host_reg_io dut(clk,reset,req,write_op,addr,data,done,error,result,
        awvalid,awaddr,awready,wvalid,wdata,wstrb,wready,bvalid,bresp,bready,
        arvalid,araddr,arready,rvalid,rdata,rresp,rready);
    always @(negedge clk) begin
        awready<=!have_aw && !bvalid && $urandom_range(0,2)==0;
        wready<=!have_w && !bvalid && $urandom_range(0,2)==0;
        arready<=!rvalid && $urandom_range(0,2)==0;
    end
    always @(posedge clk) begin
        if(reset) begin have_aw<=0;have_w<=0;bvalid<=0;rvalid<=0;end
        else begin
            if(awvalid && awready) begin saved_addr<=awaddr[7:0];have_aw<=1;end
            if(wvalid && wready) begin saved_data<=wdata;have_w<=1;end
            if(have_aw && have_w && !bvalid) begin
                mem[saved_addr[7:2]]<=saved_data;have_aw<=0;have_w<=0;
                bvalid<=1;bresp<=saved_addr==8'hfc ? 2 : 0;writes++;
            end
            if(bvalid && bready) bvalid<=0;
            if(arvalid && arready) begin rvalid<=1;rdata<=mem[araddr[7:2]];rresp<=araddr==8'hfc ? 2 : 0;reads++;end
            if(rvalid && rready) rvalid<=0;
        end
    end
    task command(input bit wr,input [7:0] a,input [31:0] value);
        integer timeout;
        begin
            @(negedge clk);req=1;write_op=wr;addr=a;data=value;timeout=0;
            do begin @(negedge clk);timeout++;if(timeout>100) $fatal(1,"IO timeout");end while(!done);
            if(error!=(a==8'hfc)) $fatal(1,"IO error propagation");
            if(!wr && result!==value) $fatal(1,"IO payload mismatch");
            req=0;repeat(3) @(negedge clk);
        end
    endtask
    reg [31:0] pattern=0;
    wire [127:0] source={~pattern,pattern,~pattern,pattern};
    wire [127:0] snapshot;
    usb_gamepad_snapshot cdc(clk,pclk,reset,reset,source,snapshot);
    always @(posedge clk) if(!reset) pattern<=pattern+1;
    integer snapshots=0;
    always @(negedge pclk) if(!reset && snapshot!=0) begin
        /* Four alternating words; a torn capture would break the word-to-word
           relation, which is what this checks (the old self-referential
           concatenation only worked with an odd word count). */
        if(!(snapshot[31:0]==~snapshot[63:32] && snapshot[63:32]==~snapshot[95:64]
             && snapshot[95:64]==~snapshot[127:96]))
            $fatal(1,"Torn input snapshot");
        snapshots++;
    end
    reg [31:0] value;
    initial begin
        #100;reset=0;
        for(integer i=0;i<80;i++) begin value=$urandom;command(1,(i%64)*4,value);command(0,(i%64)*4,value);end
        if(writes!=80 || reads!=80 || snapshots<100) $fatal(1,"Missing/duplicate IO or snapshots");
        #3;reset=1;#1;if(snapshot!=0) $fatal(1,"Stale snapshot on reset");
        $display("PASS: register master randomized AW/W stalls and errors; atomic asynchronous snapshots and reset");$finish;
    end
    initial begin #1000000;$fatal(1,"Watchdog");end
endmodule
