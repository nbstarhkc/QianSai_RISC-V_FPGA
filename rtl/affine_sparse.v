// Affine sampling and DDR composition run independently in ordered 128-word
// banks. A bank stays owned until its final write RESPONSE retires. Texture
// contents and command parameters remain immutable until done.
module affine_sparse(
 input wire clk,reset,start,
 input wire [31:0] dst,width,height,stride,m00,m01,m10,m11,u0,v0,
 input wire [6:0] sw,sh,
 input wire wrap,opq,
 input wire [2:0] op,
 input wire [31:0] color_key,
 input wire [7:0] alpha,cap,
 output wire [11:0] tex_addr,
 input wire [31:0] tex_data,
 output reg done,
 output reg [31:0] error,skipped,overlap_cycles,
 output wire [31:0] araddr,awaddr,wdata,
 output wire [7:0] arlen,awlen,
 output wire arvalid,rready,awvalid,wvalid,wlast,bready,
 output wire [3:0] wstrb,
 input wire arready,awready,wready,rvalid,rlast,bvalid,
 input wire [31:0] rdata,
 input wire [1:0] rresp,bresp
);
localparam P_WAIT=0,P_SAMPLE=1,P_DRAIN=2,P_END=3;
localparam C_WAIT=0,C_SCAN=1,C_MERGE=2,C_PREP=3,C_AR=4,C_RD=5,
           C_AW=6,C_W=7,C_B=8,C_RELEASE=9,C_END=10;
reg running,pbank,cbank;
reg [1:0] ps;
reg [3:0] cs;
reg [1:0] full;
reg [7:0] mask[0:1],length[0:1];
reg [31:0] address[0:1];
reg final_block[0:1];
(* ram_style="block" *) reg [31:0] samples[0:255];
(* ram_style="block" *) reg [31:0] destinations[0:127];
reg [31:0] px,py,pdst,prow,pu,pv,ru,rv;
reg [7:0] plen,issued;
reg sample_valid,sample_inside,sample_bank,sample_last;
reg [6:0] sample_index;
wire [31:0] prem=width-px;
wire [10:0] ppage=(13'd4096-{1'b0,pdst[11:0]})>>2;
wire [7:0] pcap=prem<cap ? prem[7:0] : cap;
wire [7:0] pcount=ppage<pcap ? ppage[7:0] : pcap;
wire signed [15:0] sx=pu[31:16],sy=pv[31:16];
wire inside_tex=wrap || (sx>=0 && sy>=0 && sx<$signed({9'b0,sw}) && sy<$signed({9'b0,sh}));
wire [5:0] tx=wrap ? sx[5:0]&(sw[5:0]-6'd1) : sx[5:0];
wire [5:0] ty=wrap ? sy[5:0]&(sh[5:0]-6'd1) : sy[5:0];
assign tex_addr=ty*sw+tx;
wire [31:0] source_word=sample_inside ? tex_data : 32'd0;
function [7:0] div255;
 input [15:0] n;reg [15:0] t;
 begin t=n+{8'b0,n[15:8]}+16'd1;div255=t[15:8];end
endfunction
wire [7:0] effective_alpha=div255(source_word[31:24]*alpha+16'd127);
// Match the existing operator write masks exactly. In particular MOD ignores
// global alpha, and ALPHA may write even if rounded effective alpha is zero.
wire contributes=opq ? source_word!=color_key :
                  op==5 ? source_word[31:24]!=0 :
                  op==3 ? source_word[31:24]!=0 && alpha!=0 : effective_alpha!=0;
reg [3:0] segment,run_end;
reg [7:0] run_first,run_length,read_index,input_index;
reg [31:0] run_address;
reg read_error;
wire [7:0] segment_start={segment,4'b0};
wire [8:0] segment_end={1'b0,segment_start}+9'd16;
wire [7:0] segment_length=segment_end>length[cbank] ? length[cbank]-segment_start : 8'd16;
wire [8:0] merged_end={1'b0,run_end,4'b0};
wire [7:0] bounded_end=merged_end>length[cbank] ? length[cbank] : merged_end[7:0];
wire in_valid=running && cs==C_W && input_index<run_length;
wire in_ready,out_valid,out_last,out_write;
wire [31:0] out_pixel;
wire input_fire=in_valid && in_ready;
wire [7:0] next_input=input_index+(input_fire ? 8'd1 : 8'd0);
wire [7:0] source_index=run_first+next_input;
reg [31:0] source_q,dest_q;
always @(posedge clk) begin
 source_q<=samples[{cbank,source_index[6:0]}];
 dest_q<=destinations[next_input[6:0]];
 if(rvalid && rready) destinations[read_index[6:0]]<=rdata;
end
pixel_operator_v2 blend(.clk(clk),.reset(reset),.in_valid(in_valid),.in_ready(in_ready),
 .in_last(input_index==run_length-1),.op(opq ? 3'd2 : op),
 .src_pixel(source_q),.dst_pixel(dest_q),.solid_pixel(32'd0),
 .color_key(color_key),.global_alpha(alpha),.out_valid(out_valid),
 .out_ready(wready),.out_last(out_last),.out_pixel(out_pixel),.out_write(out_write));
assign araddr=run_address;assign awaddr=run_address;
assign arlen=run_length-1;assign awlen=run_length-1;
assign arvalid=running && cs==C_AR;assign rready=running && cs==C_RD;
assign awvalid=running && cs==C_AW;assign wvalid=out_valid;
assign wdata=out_pixel;assign wlast=out_last;assign wstrb=out_write ? 4'hf : 4'h0;
assign bready=running && cs==C_B;
always @(posedge clk) begin
 if(reset) begin
  running<=0;done<=0;error<=0;skipped<=0;overlap_cycles<=0;
  ps<=P_END;cs<=C_END;pbank<=0;cbank<=0;full<=0;sample_valid<=0;
  sample_inside<=0;sample_bank<=0;sample_index<=0;sample_last<=0;
  px<=0;py<=0;pdst<=0;prow<=0;pu<=0;pv<=0;ru<=0;rv<=0;plen<=0;issued<=0;
  mask[0]<=0;mask[1]<=0;length[0]<=0;length[1]<=0;
  address[0]<=0;address[1]<=0;final_block[0]<=0;final_block[1]<=0;
  segment<=0;run_end<=0;run_first<=0;run_length<=0;run_address<=0;
  read_index<=0;input_index<=0;read_error<=0;
 end else begin
  done<=0;
  if(start && !running) begin
   running<=1;error<=0;skipped<=0;overlap_cycles<=0;
   ps<=P_WAIT;cs<=C_WAIT;pbank<=0;cbank<=0;full<=0;sample_valid<=0;
   px<=0;py<=0;pdst<=dst;prow<=dst;pu<=u0;pv<=v0;ru<=u0;rv<=v0;
  end else if(running) begin
   sample_valid<=0;
   if(ps==P_SAMPLE && (cs==C_RD || cs==C_W || cs==C_B)) overlap_cycles<=overlap_cycles+1;
   // Parent texture RAM has a synchronous read port. Its returned word and
   // these delayed coordinates belong to the same accepted sampling request.
   if(sample_valid) begin
    samples[{sample_bank,sample_index}]<=source_word;
    if(contributes) mask[sample_bank][sample_index[6:4]]<=1;
    if(sample_last) begin full[sample_bank]<=1;ps<=P_WAIT;pbank<=~pbank;
     if(final_block[sample_bank]) ps<=P_END;
    end
   end
   case(ps)
    P_WAIT: if(!full[pbank]) begin
     mask[pbank]<=0;length[pbank]<=pcount;address[pbank]<=pdst;
     final_block[pbank]<=px+pcount==width && py+1==height;
     plen<=pcount;issued<=0;ps<=P_SAMPLE;
    end
    P_SAMPLE: begin
     sample_valid<=1;sample_inside<=inside_tex;sample_bank<=pbank;
     sample_index<=issued[6:0];sample_last<=issued+1==plen;
     issued<=issued+1;pu<=pu+m00;pv<=pv+m10;
     if(issued+1==plen) begin
      ps<=P_DRAIN;px<=px+plen;pdst<=pdst+plen*4;
      if(px+plen==width) begin
       px<=0;py<=py+1;prow<=prow+stride;pdst<=prow+stride;
       ru<=ru+m01;rv<=rv+m11;pu<=ru+m01;pv<=rv+m11;
      end
     end
    end
    default: ;
   endcase
   case(cs)
    C_WAIT: if(full[cbank]) begin segment<=0;cs<=C_SCAN;end
    C_SCAN: begin
     if(segment==8 || segment_start>=length[cbank]) cs<=C_RELEASE;
     else if(!mask[cbank][segment[2:0]]) begin
      skipped<=skipped+segment_length;segment<=segment+1;
     end else begin run_first<=segment_start;run_end<=segment+1;cs<=C_MERGE;end
    end
    C_MERGE: begin
     if(run_end<8 && merged_end<length[cbank] && mask[cbank][run_end[2:0]]) run_end<=run_end+1;
     else begin
      run_length<=bounded_end-run_first;run_address<=address[cbank]+run_first*4;
      segment<=run_end;input_index<=0;read_index<=0;read_error<=0;cs<=C_PREP;
     end
    end
    C_PREP: cs<=opq ? C_AW : C_AR;
    C_AR: if(arready) cs<=C_RD;
    C_RD: if(rvalid) begin
     read_index<=read_index+1;
     if(rresp!=0 || rlast!=(read_index==run_length-1)) read_error<=1;
     if(rlast) begin
      if(read_error || rresp!=0 || read_index!=run_length-1) begin error<=2;cs<=C_END;end
      else cs<=C_AW;
     end
    end
    C_AW: if(awready) cs<=C_W;
    C_W: begin
     if(input_fire) input_index<=input_index+1;
     if(out_valid && wready && out_last) cs<=C_B;
    end
    C_B: if(bvalid) begin
     if(bresp!=0) begin error<=3;cs<=C_END;end
     else cs<=C_SCAN;
    end
    C_RELEASE: begin
     full[cbank]<=0;cbank<=~cbank;
     cs<=final_block[cbank] ? C_END : C_WAIT;
    end
    C_END: begin running<=0;done<=1;sample_valid<=0;end
    default: ;
   endcase
  end
 end
end
endmodule
