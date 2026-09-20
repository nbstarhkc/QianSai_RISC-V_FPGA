`timescale 1ns/1ps
module tb_apb_usb_cdc;
    reg pclk=0,uclk=0,arst=1;
    always #5 pclk=~pclk;
    always #10.4167 uclk=~uclk;
    reg [7:0] paddr=0;
    reg psel=0,penable=0,pwrite=0;
    reg [31:0] pwdata=0;
    wire [31:0] prdata;
    wire pready,pslverror,awv,wv,arv,br,rr;
    wire [31:0] awa,wd,ara;
    wire [3:0] ws;
    reg awr=0,wr=0,arr=0,bv=0,rv=0;
    reg [31:0] rd=0;
    reg [1:0] bs=0,rs=0;
    apb_usb_cdc dut(pclk,uclk,arst,paddr,psel,penable,pwrite,pwdata,prdata,
        pready,pslverror,awv,awa,awr,wv,wd,ws,wr,bv,bs,br,arv,ara,arr,rv,rd,rs,rr);
    reg have_a=0,have_w=0;
    reg [7:0] saved_a;
    reg [31:0] saved_w,mem[0:63];
    integer writes=0,reads=0;
    always @(negedge uclk) begin
        awr<=($urandom_range(0,3)==0) && !have_a && !bv;
        wr<=($urandom_range(0,3)==0) && !have_w && !bv;
        arr<=($urandom_range(0,3)==0) && !rv;
    end
    always @(posedge uclk) begin
        if(arst) begin have_a<=0;have_w<=0;bv<=0;rv<=0;writes<=0;reads<=0;end
        else begin
            if(awv && awr) begin have_a<=1;saved_a<=awa[7:0];end
            if(wv && wr) begin have_w<=1;saved_w<=wd;end
            if(have_a && have_w && !bv && $urandom_range(0,3)==0) begin
                mem[saved_a>>2]<=saved_w;bv<=1;bs<=saved_a==8'hfc ? 2 : 0;
                have_a<=0;have_w<=0;writes<=writes+1;
            end
            if(bv && br) bv<=0;
            if(arv && arr) begin
                rd<=mem[ara[7:2]];rv<=1;rs<=ara[7:0]==8'hfc ? 2 : 0;reads<=reads+1;
            end
            if(rv && rr) rv<=0;
        end
    end
    task access(input bit write_op,input [7:0] a,input [31:0] d,input bit error);
        integer watchdog;
        begin
            @(negedge pclk);psel=1;penable=0;pwrite=write_op;paddr=a;pwdata=d;
            @(negedge pclk);penable=1;watchdog=0;
            do begin @(posedge pclk);watchdog=watchdog+1;if(watchdog>300) $fatal(1,"APB timeout");end while(!pready);
            if(pslverror!==error) $fatal(1,"Error response mismatch");
            if(!write_op && prdata!==d) $fatal(1,"CDC payload mismatch %x != %x",prdata,d);
            @(negedge pclk);psel=0;penable=0;
        end
    endtask
    reg [31:0] value;
    initial begin
        #100;@(negedge pclk);arst=0;
        for(integer i=0;i<200;i=i+1) begin
            value=$urandom;
            access(1,(i%63)*4,value,0);
            access(0,(i%63)*4,value,0);
        end
        access(1,8'hfc,32'h12345678,1);access(0,8'hfc,32'h12345678,1);
        if(writes!=201 || reads!=201) $fatal(1,"Duplicate/lost request %d %d",writes,reads);
        @(negedge pclk);arst=1;#47;@(negedge pclk);arst=0;
        access(1,8'h10,32'hcafef00d,0);access(0,8'h10,32'hcafef00d,0);
        $display("PASS: 402 randomized CDC transfers, error responses, reset recovery");$finish;
    end
    initial begin #2000000;$fatal(1,"Watchdog");end
endmodule
