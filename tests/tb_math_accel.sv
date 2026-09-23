`timescale 1ns/1ps
module tb_math_accel;
    reg clk=0, reset=1, psel=0, penable=0, pwrite=0;
    reg [7:0] paddr=0;
    reg [31:0] pwdata=0;
    wire [31:0] prdata;
    wire pready, pslverr;
    integer errors=0, tests=0, seed=32'h31323334;

    math_accel dut(.clk(clk),.reset(reset),.paddr(paddr),.psel(psel),
        .penable(penable),.pwrite(pwrite),.pwdata(pwdata),
        .prdata(prdata),.pready(pready),.pslverr(pslverr));
    always #5 clk=~clk;
    initial begin #10000000; $display("TIMEOUT: tests=%0d",tests); $fflush; $finish; end

    task automatic apb_write(input [7:0] addr,input [31:0] data);
        begin
            @(negedge clk); psel=1; penable=0; paddr=addr; pwrite=1; pwdata=data;
            @(negedge clk); penable=1;
            @(posedge clk);
            @(negedge clk); psel=0; penable=0; pwrite=0;
        end
    endtask

    task automatic apb_read(input [7:0] addr,output [31:0] data);
        begin
            @(negedge clk); psel=1; penable=0; paddr=addr; pwrite=0; pwdata=0;
            @(negedge clk); penable=1;
            @(posedge clk); #1;
            while(!pready) @(posedge clk);
            data=prdata;
            @(negedge clk); psel=0; penable=0; pwrite=0;
        end
    endtask

    /* Reference floor(sqrt(n)) by binary search on root*root <= n. Deliberately
       NOT the digit recurrence the RTL uses: the previous reference copied the
       RTL's trial value (2*root+1 instead of 4*root+1), so both were wrong in
       the same way and the test passed while 99.99% of lengths were too large. */
    function automatic [16:0] isqrt(input [31:0] n);
        reg [63:0] lo, hi, mid;
        begin
            lo=0; hi=64'd65536;
            while(lo<hi) begin
                mid=(lo+hi+1)>>1;
                if(mid*mid<=n) lo=mid; else hi=mid-1;
            end
            isqrt=lo[16:0];
        end
    endfunction

    task automatic check(input integer dx,input integer dy,input integer speed);
        integer n, ex, ey, avx, avy;
        reg [31:0] raw;
        begin
            n=isqrt(dx*dx+dy*dy);
            if(n==0) begin ex=0; ey=0; end
            else begin ex=dx*speed/n; ey=dy*speed/n; end
            apb_write(8'h04,{dy[15:0],dx[15:0]}); apb_write(8'h0c,speed);
            if(tests<3) $display("DBG before packed=%h spd=%h sum=%0d",dut.packed_in,dut.speedin,dut.square_sum); $fflush;
            apb_read(8'h14,raw); avx=$signed(raw[15:0]);
            avy=$signed(raw[31:16]);
            if(avx!==ex || avy!==ey) begin
                $display("MISMATCH dx=%0d dy=%0d speed=%0d got=(%0d,%0d) exp=(%0d,%0d)",
                    dx,dy,speed,avx,avy,ex,ey); errors=errors+1;
            end
            tests=tests+1;
        end
    endtask

    integer i, x, y, s, raw;
    initial begin
        reset=1; repeat(4) @(negedge clk); reset=0;
        apb_read(8'h00,raw);
        if(raw!==32'h56454331) begin $display("FAIL signature %08x",raw); errors=errors+1; end
        /* Check unaligned access triggers pslverr */
        @(negedge clk); psel=1; penable=0; paddr=8'h01; pwrite=0;
        @(negedge clk); penable=1;
        @(posedge clk); #1;
        if(!pslverr) begin $display("FAIL pslverr not asserted on unaligned addr"); errors=errors+1; end
        @(negedge clk); psel=0; penable=0;
        /* Check recovery from unread 0x14 in S_DONE */
        apb_write(8'h04,{16'd0,16'd100}); apb_write(8'h0c,32'd50);
        repeat(60) @(posedge clk); /* Wait for S_DONE without reading 0x14 */
        check(100,0,50); /* Overwrite in S_DONE, must recover and succeed */
        check(0,0,1); check(32767,0,32767); check(0,-32768,32767);
        check(32767,32767,32767); check(-32767,-32767,12345); check(16,0,32767);
        for(i=0;i<5000;i=i+1) begin
            seed=seed^(seed<<13); seed=seed^(seed>>17); seed=seed^(seed<<5);
            x=(seed & 32'hffff);
            seed=seed^(seed<<13); seed=seed^(seed>>17); seed=seed^(seed<<5);
            y=(seed & 32'hffff);
            seed=seed^(seed<<13); seed=seed^(seed>>17); seed=seed^(seed<<5);
            s=(seed & 32'h7fff);
            check($signed(x[15:0]),$signed(y[15:0]),$signed(s[15:0]));
        end
        if(errors==0) $display("math_accel PASS (%0d vectors)",tests);
        else $display("math_accel FAIL (%0d/%0d)",errors,tests);
        $finish(errors!=0);
    end
endmodule
