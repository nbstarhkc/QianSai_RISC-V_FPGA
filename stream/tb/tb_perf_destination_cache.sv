`timescale 1ns/1ps
module tb_perf_destination_cache;
parameter SLOTS=8;
parameter SECTOR_LOAD=0;
parameter COALESCE=0;
reg clk=0;always #5 clk=~clk;
reg reset=1,cmd_valid=0,cmd_flush=0,done_ready=0;
wire cmd_ready,done_valid,done_error,fault;
reg [31:0] cfg_fb_base=32'h100000,cfg_stride=2560;
reg [15:0] cfg_screen_width=640,cfg_screen_height=360;
reg e_fill=0;reg [31:0] e_fill_color=0;
reg [31:0] e_awaddr=0,e_araddr=0;
reg [7:0] e_awlen=0,e_arlen=0;
reg e_awvalid=0,e_arvalid=0,e_wvalid=0,e_wlast=0,e_bready=0,e_rready=0;
wire e_awready,e_arready,e_wready,e_bvalid,e_rvalid,e_rlast;
reg [63:0] e_wdata=0;reg [7:0] e_wstrb=0;
wire [63:0] e_rdata;wire [1:0] e_bresp,e_rresp;
wire [31:0] s_awaddr,s_araddr;wire [7:0] s_awlen,s_arlen;wire [2:0] s_awsize,s_arsize;
wire s_awvalid,s_arvalid,s_wvalid,s_wlast,s_rready,s_bready;
wire [127:0] s_wdata;wire [15:0] s_wstrb;
reg s_awready=0,s_arready=0,s_wready=0,s_rvalid=0,s_rlast=0,s_bvalid=0;
reg [127:0] s_rdata=0;reg [1:0] s_rresp=0,s_bresp=0;
perf_destination_cache_w2 #(.SLOTS(SLOTS),.SECTOR_LOAD(SECTOR_LOAD),.COALESCE(COALESCE)) dut(.*);
reg [7:0] mem[0:921599],oracle[0:921599];
integer seed=1,rng,cyc=0,readleft=0,readaddr=0,writeaddr=0,bdelay=0;
integer writeleft=0;reg savedlast;
integer awseen=0,wseen=0,writes=0,reads=0;
reg [127:0] savedw;reg [15:0] savedmask;
// Independent randomized ready, stable response payload until handshake.
always @(negedge clk)begin
 if(!reset)begin
 s_awready=($random(rng)&3)!=0&&!awseen&&!s_bvalid&&bdelay==0;
 s_wready=($random(rng)&3)!=0&&!wseen&&!s_bvalid&&bdelay==0;
 s_arready=($random(rng)&3)!=0&&readleft==0&&!s_rvalid;
 if(!s_rvalid&&readleft>0&&($random(rng)&3)!=0)begin
 for(integer j=0;j<16;j=j+1)s_rdata[j*8+:8]=mem[readaddr+j];
 s_rlast=readleft==1;s_rvalid=1;
 end
 if(bdelay>0)begin bdelay=bdelay-1;if(bdelay==0)s_bvalid=1;end
 end
end
always @(posedge clk)begin
 cyc=cyc+1;if(cyc>3000000)$fatal(1,"timeout state=%d",dut.state);
 if(!reset)begin
 if(s_arvalid&&s_arready)begin
 if(s_araddr<cfg_fb_base||s_araddr+(s_arlen+1)*16>cfg_fb_base+921600||s_araddr[11:0]+(s_arlen+1)*16>4096||s_arlen>3||s_araddr[5:0]+(s_arlen+1)*16>64)$fatal(1,"AR bounds addr=%h len=%d row=%d tag=%d",s_araddr,s_arlen,dut.row,dut.newtag);
 readaddr=s_araddr-cfg_fb_base;readleft=s_arlen+1;reads=reads+1;
 end
 if(s_rvalid&&s_rready)begin s_rvalid<=0;readleft=readleft-1;readaddr=readaddr+16;end
 if(s_awvalid&&s_awready)begin
 if(s_awaddr<cfg_fb_base||s_awaddr+(s_awlen+1)*16>cfg_fb_base+921600||s_awlen>3||s_awaddr[5:0]+(s_awlen+1)*16>64)$fatal(1,"AW bounds");
 awseen=1;writeaddr=s_awaddr-cfg_fb_base;writeleft=s_awlen+1;
 end
 if(s_wvalid&&s_wready)begin wseen=1;savedw=s_wdata;savedmask=s_wstrb;savedlast=s_wlast;end
 if(awseen&&wseen)begin
 for(integer j=0;j<16;j=j+1)if(savedmask[j])mem[writeaddr+j]=savedw[j*8+:8];
 if(savedlast!=(writeleft==1))$fatal(1,"wide WLAST mismatch");
 writeleft=writeleft-1;writeaddr=writeaddr+16;wseen=0;
 if(writeleft==0)begin awseen=0;bdelay=7+($unsigned($random(rng))%12);writes=writes+1;end
 end
 if(s_bvalid&&s_bready)s_bvalid<=0;
 if(done_valid&&(bdelay!=0||s_bvalid||awseen||wseen))$fatal(1,"EARLY DONE");
 end
end
task command(input bit flush);begin
 @(negedge clk);cmd_flush=flush;cmd_valid=1;
 do @(posedge clk);while(!cmd_ready);
 @(negedge clk);cmd_valid=0;
 wait(done_valid);if(done_error||fault)$fatal(1,"command error");
 repeat(3)@(posedge clk);
 @(negedge clk);done_ready=1;@(negedge clk);done_ready=0;
end endtask
task store(input integer off,input [63:0] data,input [7:0] mask,input bit pair);begin
 @(negedge clk);e_awaddr=cfg_fb_base+off;e_awlen=pair?1:0;e_awvalid=1;
 do @(posedge clk);while(!e_awready);
 @(negedge clk);e_awvalid=0;e_wdata=data;e_wstrb=mask;e_wlast=1;e_wvalid=1;
 do @(posedge clk);while(!e_wready);
 for(integer j=0;j<4;j=j+1)if(mask[j])oracle[off+j]=data[j*8+:8];
 if(pair&&mask[7:4]!=8)for(integer j=0;j<4;j=j+1)if(mask[j+4])oracle[off+4+j]=data[32+j*8+:8];
 @(negedge clk);e_wvalid=0;e_bready=1;
 do @(posedge clk);while(!e_bvalid);
 if(e_bresp!=0)$fatal(1,"local B error");
 @(negedge clk);e_bready=0;
end endtask
task checkread(input integer off,input integer count);integer pos,n;begin
 @(negedge clk);e_araddr=cfg_fb_base+off;e_arlen=count-1;e_arvalid=1;
 do @(posedge clk);while(!e_arready);
 @(negedge clk);e_arvalid=0;pos=off;
 while(count>0)begin
 e_rready=($random(rng)&3)!=0;
 @(posedge clk);
 if(e_rvalid&&e_rready)begin
 n=(count>1&&pos%16!=12)?2:1;
 for(integer j=0;j<n*4;j=j+1)if(e_rdata[j*8+:8]!==oracle[pos+j])$fatal(1,"READ off=%d byte=%d got=%h exp=%h",pos,j,e_rdata[j*8+:8],oracle[pos+j]);
 if(e_rlast!=(count==n))$fatal(1,"RLAST");
 pos=pos+n*4;count=count-n;
 end
 @(negedge clk);
 end
 e_rready=0;
end endtask
task hitburst;integer start,accepted;begin
 // Prewarm the tile and assert eight consecutive pair commits, no bubbles.
 checkread(25600,16);
 @(negedge clk);e_awaddr=cfg_fb_base+25600;e_awlen=15;e_awvalid=1;
 do @(posedge clk);while(!e_awready);
 @(negedge clk);e_awvalid=0;e_wvalid=1;e_wdata=64'hffeeddcc11223344;e_wstrb=255;
 start=cyc;
 for(accepted=0;accepted<8;accepted=accepted+1)begin
 e_wlast=accepted==7;
 @(posedge clk);if(!e_wready)$fatal(1,"hit write throughput bubble");
 for(integer j=0;j<8;j=j+1)oracle[25600+accepted*8+j]=e_wdata[j*8+:8];
 @(negedge clk);
 end
 if(cyc-start!=8)$fatal(1,"hit burst cycle count");
 e_wvalid=0;e_bready=1;do @(posedge clk);while(!e_bvalid);
 @(negedge clk);e_bready=0;checkread(25600,16);
 // Continuous ready must deliver 8 pairs without a cycle bubble.
 @(negedge clk);e_araddr=cfg_fb_base+25600;e_arlen=15;e_arvalid=1;
 do @(posedge clk);while(!e_arready);
 @(negedge clk);e_arvalid=0;e_rready=1;
 do @(posedge clk);while(!e_rvalid);
 for(accepted=1;accepted<8;accepted=accepted+1)begin
 @(posedge clk);if(!e_rvalid)$fatal(1,"hit read throughput bubble");
 end
 @(negedge clk);e_rready=0;
end endtask
integer errcase=0,readmark,writemark;
integer off;reg [63:0] data;reg [7:0] mask;
initial begin
 if($value$plusargs("SEED=%d",seed))begin end rng=seed;
 for(integer j=0;j<921600;j=j+1)begin mem[j]=(j*37+j/2560)%256;oracle[j]=mem[j];end
 repeat(5)@(negedge clk);reset=0;command(0);
 if($value$plusargs("ERROR=%d",errcase))begin
 if(errcase==1)begin
 @(negedge clk);e_araddr=cfg_fb_base+921600;e_arvalid=1;
 do @(posedge clk);while(!e_arready);
 @(negedge clk);e_arvalid=0;wait(e_rvalid);
 if(!fault||e_rresp==0)$fatal(1,"invalid AR not rejected");
 end else if(errcase==2)begin
 @(negedge clk);e_awaddr=cfg_fb_base;e_awvalid=1;
 do @(posedge clk);while(!e_awready);
 @(negedge clk);e_awvalid=0;e_wdata=0;e_wstrb=15;e_wlast=0;e_wvalid=1;
 do @(posedge clk);while(!e_wready);
 @(negedge clk);e_wvalid=0;wait(e_bvalid);
 if(!fault||e_bresp==0)$fatal(1,"WLAST error not rejected");
 end else if(errcase==3)begin
 s_rresp=2;
 @(negedge clk);e_araddr=cfg_fb_base;e_arvalid=1;
 do @(posedge clk);while(!e_arready);
 @(negedge clk);e_arvalid=0;wait(fault);wait(dut.state==12);
 end else if(errcase==4)begin
 store(0,64'habcdef,8'h0f,0);s_bresp=2;
 @(negedge clk);cmd_valid=1;cmd_flush=1;
 do @(posedge clk);while(!cmd_ready);
 @(negedge clk);cmd_valid=0;wait(fault);
 end
 repeat(5)@(posedge clk);
 if(s_awvalid||s_arvalid||done_valid)$fatal(1,"failclosed violated");
 $display("PASS error case=%d",errcase);$finish;
 end
 if(SECTOR_LOAD)begin
 // Exact demand-read accounting: same sector reuses data, next sector loads1,
 // partial W to another cold sector loads1, fence adds no reads.
 readmark=reads;checkread(0,1);
 if(reads-readmark!=1)$fatal(1,"cold sector must read exactly one128bit word");
 checkread(4,2);if(reads-readmark!=1)$fatal(1,"sector hit reloaded");
 checkread(16,1);if(reads-readmark!=2)$fatal(1,"second sector demand count");
 store(32,64'habcdef0123456789,8'h03,0);
 if(reads-readmark!=3)$fatal(1,"partial W did not load exactly one sector");
 command(1);if(reads-readmark!=3)$fatal(1,"fence issued reads");
 end
 if(SECTOR_LOAD&&COALESCE)begin
 // A valid DIRTY sector is a hard barrier: loading its two cold neighbors
 // must not overwrite it with stale DDR, even inside a single local AR span.
 store(512+16,64'hdecafbad12345678,8'hff,1);
 readmark=reads;checkread(512,16);
 if(reads-readmark!=2)$fatal(1,"valid sector must split read run");
 // Four cold contiguous sectors -> one AR, all four words written -> one B.
 readmark=reads;checkread(768,16);
 if(reads-readmark!=1)$fatal(1,"contiguous row failed AR coalescing");
 command(1);writemark=writes;
 for(integer c=0;c<8;c=c+1)store(768+c*8,64'hfe123456ab7890cd,8'hff,1);
 command(1);if(writes-writemark!=1)$fatal(1,"four dirty words must share one B");
 checkread(512,16);checkread(768,16);
 end
 // Boundary pair across tile, row, 4KiB and last visible row; tag8 and partial.
 hitburst;
 store(60,64'h11223344aabbccdd,8'hff,1);checkread(60,2);
 store(2556,64'hffff12341122ffff,8'h3c,1);checkread(2556,2);
 store(4092,64'hffff12341122ffff,8'h8f,1);checkread(4092,2);
 store(921592,64'h12345678ffeeddcc,8'hff,1);checkread(921592,2);
 // Different-color real MAX RMW performed by the external pixel operator,
 // never substituted by COPY inside the cache. Includes alpha channel bytes.
 for(integer t=0;t<80;t=t+1)begin
 off=((t*37)%360)*2560+((t*53)%638)*4;
 checkread(off,2);
 for(integer j=0;j<8;j=j+1)begin
 data[j*8+:8]=(((t*19+j*41)%256)*(32+t%224)+127)/255;
 if(data[j*8+:8]<oracle[off+j])data[j*8+:8]=oracle[off+j];
 end
 mask=(t%3==0)?8'h8f:((t%3==1)?8'h35:8'hff);
 store(off,data,mask,1);checkread(off,2);
 end
 command(1);
 for(integer j=0;j<921600;j=j+1)if(mem[j]!==oracle[j])$fatal(1,"DDR oracle byte=%d got=%h exp=%h",j,mem[j],oracle[j]);
 command(1); // clean fence must write nothing and retain residency
 $display("PASS destination cache slots=%0d sector=%0d coalesce=%0d seed=%0d cycles=%0d reads=%0d writes=%0d",SLOTS,SECTOR_LOAD,COALESCE,seed,cyc,reads,writes);$finish;
end
endmodule
