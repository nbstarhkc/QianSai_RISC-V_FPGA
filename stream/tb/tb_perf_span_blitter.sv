`timescale 1ns/1ps
module tb_perf_span_blitter;
 parameter PIX_COUNT=2;
 parameter PIPELINE=0;
 integer state_cycles[0:6];
 integer accepts=0, writes=0, consecutive=0, max_consecutive=0;
 integer pair_twos=0,wrun=0,max_wrun=0, fifo_high=0,op_stalls=0;
 wire pair_accept=dut.launch && dut.op_ready;
 always @(posedge clk)if(!reset)begin
  state_cycles[dut.state]<=state_cycles[dut.state]+1;
  if(pair_accept)begin
   accepts<=accepts+1;consecutive<=consecutive+1;
   if(consecutive+1>max_consecutive)max_consecutive<=consecutive+1;
  end else consecutive<=0;
  if(dut.wused>fifo_high)fifo_high<=dut.wused;
  if(dut.launch&&!dut.op_ready)op_stalls<=op_stalls+1;
  if(pair_accept&&dut.n==2)pair_twos<=pair_twos+1;
  if(m_wvalid&&m_wready)begin
   writes<=writes+1;wrun<=wrun+1;
   if(wrun+1>max_wrun)max_wrun<=wrun+1;
  end else wrun<=0;
 end
 reg clk=0;always #5 clk=~clk;
 reg reset=1;
 reg [31:0] rng; integer seed, cycles=0, completions=0, bcount=0, commands=0;
 reg cmd_valid=0; wire cmd_ready;
 reg right_clip=0;
 reg signed [15:0] ox=0,oy=0;
 reg [6:0] len=0;reg [31:0] payload=0, dst=0;
 reg [2:0] op=3;reg key_en=0;
 wire dv,dr,pv,pr,pl,sd,se;
 wire [31:0] da,pa,ma;wire [6:0] dc;wire [63:0] ps;wire [1:0] pc;wire [7:0] pm;
 wire mr;reg rv=0;reg [63:0] rd=0;
 reg [31:0] rom[0:255];
 perf_span_stream #(.SCREEN_WIDTH(1024),.SCREEN_HEIGHT(4),.DST_STRIDE_BYTES(4096),.OUTPUT_PIXELS(PIX_COUNT)) source(
 .clk(clk),.reset(reset),.cmd_valid(cmd_valid),.cmd_ready(cmd_ready),
 .cmd_origin_x(ox),.cmd_origin_y(oy),.cmd_dx(16'sd0),.cmd_dy(16'sd0),
 .cmd_len(len),.cmd_payload_addr(payload),.cmd_dst_base(dst),
 .cmd_key_en(key_en),.cmd_key_rgb(24'h123456),
 .desc_valid(dv),.desc_ready(dr),.desc_dst_addr(da),.desc_pixel_count(dc),
 .mem_req_valid(mr),.mem_req_ready(1'b1),.mem_req_addr(ma),
 .mem_rsp_valid(rv),.mem_rsp_data(rd),.pix_valid(pv),.pix_ready(pr),
 .pix_dst_addr(pa),.pix_src_rgba(ps),.pix_pixel_count(pc),.pix_wmask(pm),.pix_last(pl),
 .done_valid(sd),.done_error(se));
 always @(posedge clk)begin rv<=!reset&&mr;if(mr)rd<={rom[ma*2+1],rom[ma*2]};end
 wire [31:0] m_araddr,m_awaddr;wire [7:0] m_arlen,m_awlen,m_wstrb;
 wire m_arvalid,m_arready,m_awvalid,m_awready,m_rvalid,m_rready,m_rlast;
 wire m_wvalid,m_wready,m_wlast,m_bvalid,m_bready;wire [63:0] m_rdata,m_wdata;
 wire [1:0] m_rresp,m_bresp; wire busy,done,err;
 reg throughput=0;
 wire bridge_wready;wire write_gate=throughput || rng[4] || rng[5];
 assign m_wready=bridge_wready && write_gate;
 perf_span_blitter_w2 #(.PIPELINE(PIPELINE)) dut(
 .clk(clk),.reset(reset),.desc_valid(dv),.desc_ready(dr),.desc_dst_addr(da),.desc_pixel_count(dc),
 .cfg_op(op),.cfg_key_en(key_en),.cfg_alpha_key(1'b1),.cfg_key_color(32'h00123456),
 .pix_valid(pv),.pix_ready(pr),.pix_dst_addr(pa),.pix_src_rgba(ps),.pix_pixel_count(pc),.pix_wmask(pm),.pix_last(pl),
 .busy(busy),.done_valid(done),.done_error(err),
 .m_araddr(m_araddr),.m_arlen(m_arlen),.m_arvalid(m_arvalid),.m_arready(m_arready),
 .m_rdata(m_rdata),.m_rresp(m_rresp),.m_rlast(m_rlast),.m_rvalid(m_rvalid),.m_rready(m_rready),
 .m_awaddr(m_awaddr),.m_awlen(m_awlen),.m_awvalid(m_awvalid),.m_awready(m_awready),
 .m_wdata(m_wdata),.m_wstrb(m_wstrb),.m_wlast(m_wlast),.m_wvalid(m_wvalid),.m_wready(m_wready),
 .m_bresp(m_bresp),.m_bvalid(m_bvalid),.m_bready(m_bready));
 wire [31:0] a_ar,a_aw;wire [7:0] a_al,a_wl;wire [2:0] ars,aws;
 wire av,ay,wv,wy,wl,bv,by,arv,ary,rry;reg rrv=0,rrl=0;
 wire [127:0] wd;wire [15:0] ws;reg [127:0] rrd=0;
 reg bvalid=0;
 axi_bridge_w2 bridge(.clk(clk),.reset(reset),.e_fill(1'b0),.e_fill_color(32'b0),
 .e_araddr(m_araddr),.e_arlen(m_arlen),.e_arvalid(m_arvalid),.e_arready(m_arready),
 .e_rdata(m_rdata),.e_rresp(m_rresp),.e_rlast(m_rlast),.e_rvalid(m_rvalid),.e_rready(m_rready),
 .e_awaddr(m_awaddr),.e_awlen(m_awlen),.e_awvalid(m_awvalid),.e_awready(m_awready),
 .e_wdata(m_wdata),.e_wstrb(m_wstrb),.e_wlast(m_wlast),.e_wvalid(m_wvalid && write_gate),.e_wready(bridge_wready),
 .e_bresp(m_bresp),.e_bvalid(m_bvalid),.e_bready(m_bready),
 .s_araddr(a_ar),.s_arlen(a_al),.s_arsize(ars),.s_arvalid(arv),.s_arready(ary),
 .s_rdata(rrd),.s_rresp(2'b0),.s_rlast(rrl),.s_rvalid(rrv),.s_rready(rry),
 .s_awaddr(a_aw),.s_awlen(a_wl),.s_awsize(aws),.s_awvalid(av),.s_awready(ay),
 .s_wdata(wd),.s_wstrb(ws),.s_wlast(wl),.s_wvalid(wv),.s_wready(wy),
 .s_bresp(2'b0),.s_bvalid(bvalid),.s_bready(by));
 reg [7:0] mem[0:32767],gold[0:32767];
 reg ra=0,wa=0;integer rbase,ri,rn,wbase,wi,wn,delay_b=0;
 integer j;
 reg span_pending=0;
 reg [39:0] stalled_ar,stalled_aw;
 reg [72:0] stalled_w;
 reg ar_stall=0,aw_stall=0,w_stall=0;
 always @(posedge clk)if(!reset)begin
  if(dv&&dr)begin
   if(span_pending)$fatal(1,"next descriptor before previous B completion");
   span_pending<=1;
  end
  if(done)span_pending<=0;
  if(ar_stall && {m_araddr,m_arlen}!==stalled_ar)$fatal(1,"AR changed under stall");
  if(aw_stall && {m_awaddr,m_awlen}!==stalled_aw)$fatal(1,"AW changed under stall");
  if(w_stall && {m_wdata,m_wstrb,m_wlast}!==stalled_w)$fatal(1,"W changed under stall old=%h new=%h state=%d",stalled_w,{m_wdata,m_wstrb,m_wlast},dut.state);
  ar_stall<=m_arvalid&&!m_arready;stalled_ar<={m_araddr,m_arlen};
  aw_stall<=m_awvalid&&!m_awready;stalled_aw<={m_awaddr,m_awlen};
  w_stall<=m_wvalid&&!m_wready;stalled_w<={m_wdata,m_wstrb,m_wlast};
 end
 assign ary=!ra && !rrv && rng[0];assign ay=!wa && !bvalid && delay_b==0 && rng[1];
 assign wy=wa && rng[2];
 always @(posedge clk)begin
  rng<={rng[30:0],rng[31]^rng[21]^rng[1]^rng[0]};cycles<=cycles+1;
  if(!reset)begin
   if(arv&&ary)begin
    if(ars!=4 || a_ar[11:0]+(a_al+1)*16>4096)$fatal(1,"AR boundary");
    ra<=1;rbase<=a_ar;ri<=0;rn<=a_al+1;
   end
   if(ra && (!rrv||rry) && rng[3])begin
    rrv<=1;for(j=0;j<16;j=j+1)rrd[j*8+:8]<=mem[rbase+ri*16+j];
    rrl<=ri==rn-1;ri<=ri+1;if(ri==rn-1)ra<=0;
   end else if(rrv&&rry)rrv<=0;
   if(av&&ay)begin
    if(aws!=4 || a_aw[11:0]+(a_wl+1)*16>4096)$fatal(1,"AW boundary");
    wa<=1;wbase<=a_aw;wi<=0;wn<=a_wl+1;
   end
   if(wv&&wy)begin
    for(j=0;j<16;j=j+1)if(ws[j])mem[wbase+wi*16+j]<=wd[j*8+:8];
    if(wl!=(wi==wn-1))$fatal(1,"wide WLAST");
    wi<=wi+1;if(wl)begin wa<=0;delay_b<=17+(rng%31);end
   end
   if(delay_b>0)begin delay_b<=delay_b-1;if(delay_b==1)bvalid<=1;end
   if(bvalid&&by)begin bvalid<=0;bcount<=bcount+1;end
   if(done)begin
    if(err)$fatal(1,"unexpected done_error");
    if(bcount==0 || wa || delay_b!=0 || bvalid)$fatal(1,"completion before real B");
    completions<=completions+1;
   end
   if(cycles>300000)$fatal(1,"timeout state=%d",dut.state);
  end
 end
 function automatic [31:0] blend(input [31:0] f,b,input integer operation);
 integer k,a,c,v; reg [31:0] result;
 begin
  result=32'hff000000;a=f[31:24];
  for(k=0;k<3;k=k+1)begin
   if(operation==6)begin c=(f[k*8+:8]*a+127)/255;v=b[k*8+:8];if(c<v)c=v;end
   else c=(f[k*8+:8]*a+b[k*8+:8]*(255-a)+127)/255;
   result[k*8+:8]=c;
  end
  blend=result;
 end endfunction
 task run(input integer address,n,p,operation,ke);
 integer x,k,old_done;reg [31:0] f,b,g;
 begin
  for(x=0;x<n;x=x+1)begin
   f=rom[p+x];b=0;for(k=0;k<4;k=k+1)b[k*8+:8]=gold[address+x*4+k];
   g=blend(f,b,operation);
   if(f[31:24]==0 || (ke&&f[23:0]==24'h123456))g=b;
   for(k=0;k<4;k=k+1)gold[address+x*4+k]=g[k*8+:8];
  end
  old_done=completions;
  @(negedge clk);wait(cmd_ready);dst=right_clip?address-4092:address;ox=right_clip?1023:0;oy=0;len=right_clip?17:n;payload=p;op=operation;key_en=ke;cmd_valid=1;
  @(negedge clk);cmd_valid=0;
  wait(completions!=old_done);@(negedge clk);
  for(x=0;x<32768;x=x+1)if(mem[x]!==gold[x])$fatal(1,"byte mismatch addr=%h got=%h expected=%h",x,mem[x],gold[x]);
  commands=commands+1;
 end endtask
 integer i,t;
 initial begin
  for(i=0;i<7;i=i+1)state_cycles[i]=0;
  if(!$value$plusargs("SEED=%d",seed))seed=123;rng=seed?seed:1;
  for(i=0;i<32768;i=i+1)begin mem[i]=(i*37+i/7)&255;gold[i]=mem[i];end
  for(i=0;i<256;i=i+1)case(i%8)
   0:rom[i]=32'h80ff2010;1:rom[i]=32'h4010c0ff;2:rom[i]=32'h0000ffff;
   3:rom[i]=32'h80123456;4:rom[i]=32'hff01ee87;5:rom[i]=32'h01030507;
   6:rom[i]=32'hfeaa5533;7:rom[i]=32'h7f82e311;endcase
  repeat(10)@(negedge clk);reset=0;
  // Every lane, odd source, odd tails, page split, max length, overlap order.
  for(t=0;t<4;t=t+1)begin
   run(512+t*4,13,1,3,1);run(512+t*4,13,8,3,0);
   run(2048+t*4,17,0,6,1);
  end
  run(4092,17,1,3,1);run(8192-8,64,0,6,0);
  // A source pair may straddle a page split: preserve its upper lane across B.
  run(4092,64,0,3,1);
  // Opaque low / transparent or keyed high produces the mandatory tag8.
  run(18000,2,1,3,0);run(18012,2,2,6,1);
  for(t=0;t<32;t=t+1)run(20000+(t%4)*4,1+(t*13)%64,t%16,(t%2)?3:6,t%2);
  run(12288,1,2,3,0);run(12292,2,2,6,1);
  // A 17px input starting at x=1023 clips to the row's final single pixel.
  right_clip=1;run(16380,1,0,3,0);right_clip=0;
  throughput=1;
  for(t=0;t<64;t=t+1)run(24000,64,0,3,t%2);
  if(PIPELINE && PIX_COUNT==2 && (max_consecutive<16 || max_wrun<16))$fatal(1,"no sustained 2px throughput");
  $display("ELASTIC pair_twos=%0d max_write_run=%0d fifo_high=%0d op_stalls=%0d",pair_twos,max_wrun,fifo_high,op_stalls);
  $display("METRICS pipeline=%0d accepts=%0d writes=%0d max_consecutive=%0d IDLE=%0d SETUP=%0d AR=%0d AW=%0d RUN=%0d OUT=%0d B=%0d",PIPELINE,accepts,writes,max_consecutive,state_cycles[0],state_cycles[1],state_cycles[2],state_cycles[3],state_cycles[4],state_cycles[5],state_cycles[6]);
  $display("PASS span blitter PIX_COUNT=%0d seed=%0d commands=%0d cycles=%0d B=%0d (DDR included)",PIX_COUNT,seed,commands,cycles,bcount);
  $finish;
 end
endmodule
