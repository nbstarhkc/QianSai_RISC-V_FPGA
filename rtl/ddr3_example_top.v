//***************************************************************/
//
// Moudel Name    : ddr3_example_top.v
// Version        : 1.1
// Date Created   : 2023-02-23 10:37:59
// Last Modified  : 2023-02-24 15:27:41
// Abstract       : ---
//
//***************************************************************/
//Modification History
//1.initial
//***************************************************************/
`include "ddr3_controller/ddr3_parameter.vh"
`include "rtl/perf_monitor.v"

`define Efinity_Debug
`timescale 1ps/1ps
// `define SOFT_JTAG

module ddr3_example_top #
(
parameter                       RANK_RATIO         = 1,       // # of unique CS outputs per rank
parameter                       CK_RATIO           = `CK_RATIO, 
parameter                       ASYN_AXI_CLK       = `ASYN_AXI_CLK, 
parameter                       RANKS              = `RANKS,
parameter                       CK_WIDTH           = `CK_WIDTH,       // # of CK/CK# outputs to memory   
parameter                       CKE_WIDTH          = `CKE_WIDTH,       // # of cke outputs
parameter                       CS_WIDTH           = `CS_WIDTH,       // # of unique CS outputs
parameter                       BANK_WIDTH         = `BANK_WIDTH,       // # of bank bits
parameter                       ROW_WIDTH          = `ROW_WIDTH,       // DRAM address bus width
parameter                       COL_WIDTH          = `COL_WIDTH,      // column address width
parameter                       DM_WIDTH           = `DM_WIDTH,       // # of DM (data mask)
parameter                       DQS_WIDTH          = `DQS_WIDTH,       // # of DQS (strobe)
parameter                       DQ_WIDTH           = `DQ_WIDTH,      // # of DQ (data)
parameter                       ODT_WIDTH          = `ODT_WIDTH,
parameter                       DQ_CNT_WIDTH       = `DQ_CNT_WIDTH,       // = ceil(log2(DQ_WIDTH))
parameter                       DQS_CNT_WIDTH      = `DQS_CNT_WIDTH,       // = ceil(log2(DQS_WIDTH))  
parameter                       DRAM_WIDTH         = `DRAM_WIDTH,       // # of DQ per DQS   
parameter                       DATA_WIDTH         = `DATA_WIDTH,
parameter                       ADDR_WIDTH         = `ADDR_WIDTH,    
parameter                       AXI_ID_WIDTH       = `AXI_ID_WIDTH,
parameter                       AXI_ADDR_WIDTH     = `AXI_ADDR_WIDTH,
parameter                       AXI_DATA_WIDTH     = `AXI_DATA_WIDTH
)
(

   // Clock and reset ports
   input                              axi_clk,      
   input                              core_clk,     // CORE CLK @ 100MHz
   // FPGA USB Full-Speed host (WHEELTEC 2.4 GHz receiver on J28 D+/D-).
   input                              usb_clk48,    // PLL_BL0, 48 MHz, asynchronous
   input                              usb_locked,
   input                              usb_dp_in, usb_dm_in,
   output                             usb_dp_out, usb_dm_out,
   output                             usb_dp_oe, usb_dm_oe,
   input                              sdram_clk,    // SDRAM CK @ 400MHz
   input                              rx_cal_clk,   // SDRAM CK @ 400MHz
   input                              tx_cal_clk,   // SDRAM CK @ 400MHz
   input                              tx_cal_clk_90edge,   // SDRAM CK @ 400MHz
   input                              pll_locked,
   input                              user_pll_locked,
   input                              hdmi_tx_locked,
   input                              hdmi_tx_slow_clk,
   output [9:0] tmds_data0_o, tmds_data1_o, tmds_data2_o, tmds_clk_o,
   output tmds_data0_TX_OE, tmds_data1_TX_OE, tmds_data2_TX_OE, tmds_clk_TX_OE,
   output tmds_data0_TX_RST, tmds_data1_TX_RST, tmds_data2_TX_RST, tmds_clk_TX_RST,
  //  input                              peripheralClk,
   //&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&
   output  wire                       system_uart_0_io_txd,
   input                              system_uart_0_io_rxd,   
   input  [3:0]                       soc_gpio_IN,
   output [3:0]                       soc_gpio_OUT,
   output [3:0]                       soc_gpio_OE,
   input  [2:0]                       key_i,
    // debug core ports
`ifdef  Efinity_Debug  //&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&& 
`ifdef SOFT_JTAG
  input                               io_jtag_tms,
  input                               io_jtag_tdi,
  output  wire                        io_jtag_tdo,
  input                               io_jtag_tck,
`else
  input                               jtag_inst1_CAPTURE ,
  input                               jtag_inst1_DRCK    ,
  input                               jtag_inst1_RESET   ,
  input                               jtag_inst1_RUNTEST ,
  input                               jtag_inst1_SEL     ,
  input                               jtag_inst1_SHIFT   ,
  input                               jtag_inst1_TCK     ,
  input                               jtag_inst1_TDI     ,
  input                               jtag_inst1_TMS     ,
  input                               jtag_inst1_UPDATE  ,
  output                              jtag_inst1_TDO     ,
`endif 

`endif  //&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&&
   // PLL status flags  
   output [2:0]                       pll_shift,  
   output [4:0]                       pll_shift_sel,
   output                             pll_shift_ena,  
   // memory interface ports
   output                             ddr_ck_hi,
   output                             ddr_ck_lo,
   output                             ddr_reset_n,
   output [CKE_WIDTH-1:0]             ddr_cke,     
   output [ROW_WIDTH-1:0]             ddr_addr,
   output [BANK_WIDTH-1:0]            ddr_ba,
   output                             ddr_cas_n,

   output [CS_WIDTH*RANK_RATIO-1:0]   ddr_cs_n,
   output                             ddr_ras_n,
   output                             ddr_we_n,
   
   input  [DQS_WIDTH-1:0]             ddr_dqs_in_hi,
   input  [DQS_WIDTH-1:0]             ddr_dqs_in_lo,
   input  [DQ_WIDTH-1:0]              ddr_dq_in_hi,
   input  [DQ_WIDTH-1:0]              ddr_dq_in_lo,
   
   output [DQS_WIDTH-1:0]             ddr_dqs_oe,
   output [DQS_WIDTH-1:0]             ddr_dqs_oe_n,
   output [DQ_WIDTH-1:0]              ddr_dq_oe,  
   output [DQS_WIDTH-1:0]             ddr_dqs_out_hi,
   output [DQS_WIDTH-1:0]             ddr_dqs_out_lo,
   output [DQ_WIDTH-1:0]              ddr_dq_out_hi,
   output [DQ_WIDTH-1:0]              ddr_dq_out_lo,
   output [DM_WIDTH-1:0]              ddr_dm_hi,
   output [DM_WIDTH-1:0]              ddr_dm_lo,
   output [ODT_WIDTH-1:0]             ddr_odt,

   input                              system_spi_0_io_data_0_IN,
   input                              system_spi_0_io_data_1_IN,
   output                             system_spi_0_io_ss,
   output                             system_spi_0_io_sclk_write,
   output                             system_spi_0_io_data_0_OUT,
   output                             system_spi_0_io_data_0_OE,
   output                             system_spi_0_io_data_1_OUT,
   output                             system_spi_0_io_data_1_OE

   );


      
//Parameter Define
parameter FREQ = 200;			// default is 100 MHz.  Redefine as needed.
`ifndef SIM
    localparam CNT_INIT = 1.5*FREQ*1000;
`else
    localparam CNT_INIT = 10;
`endif    
  localparam   AIW               = AXI_ID_WIDTH      ;
  localparam   ADW               = AXI_DATA_WIDTH    ;
  localparam   ABN               = AXI_DATA_WIDTH/8   ;
  /////////////////////////////////////////////////////////
  // Wire declarations
  reg  [19:0]                       cnt;    
  wire                              clk;
  wire                              rst;
  wire                              mmcm_locked;
  reg                               aresetn;
  wire                              app_sr_active;
  wire                              app_ref_ack;
  wire                              app_zq_ack;

  wire                              cal_done;

  // Slave Interface Write Address Ports
  wire [AXI_ID_WIDTH-1:0]           s_axi_awid;
  wire [AXI_ADDR_WIDTH-1:0]         s_axi_awaddr;
  wire [7:0]                        s_axi_awlen;
  wire [2:0]                        s_axi_awsize;
  wire [1:0]                        s_axi_awburst;
  wire [0:0]                        s_axi_awlock;
  wire [3:0]                        s_axi_awcache;
  wire [2:0]                        s_axi_awprot;
  wire                              s_axi_awvalid;
  wire                              s_axi_awready;
   // Slave Interface Write Data Ports
  wire [AXI_DATA_WIDTH-1:0]         s_axi_wdata;
  wire [(AXI_DATA_WIDTH/8)-1:0]     s_axi_wstrb;
  wire                              s_axi_wlast;
  wire                              s_axi_wvalid;
  wire                              s_axi_wready;
   // Slave Interface Write Response Ports
  wire                              s_axi_bready;
  wire [AXI_ID_WIDTH-1:0]           s_axi_bid;
  wire [1:0]                        s_axi_bresp;
  wire                              s_axi_bvalid;
   // Slave Interface Read Address Ports
  wire [AXI_ID_WIDTH-1:0]           s_axi_arid;
  wire [AXI_ADDR_WIDTH-1:0]         s_axi_araddr;
  wire [7:0]                        s_axi_arlen;
  wire [2:0]                        s_axi_arsize;
  wire [1:0]                        s_axi_arburst;
  wire [0:0]                        s_axi_arlock;
  wire [3:0]                        s_axi_arcache;
  wire [2:0]                        s_axi_arprot;
  wire                              s_axi_arvalid;
  wire                              s_axi_arready;
   // Slave Interface Read Data Ports
  wire                              s_axi_rready;
  wire [AXI_ID_WIDTH-1:0]           s_axi_rid;
  wire [AXI_DATA_WIDTH-1:0]         s_axi_rdata;
  wire [1:0]                        s_axi_rresp;
  wire                              s_axi_rlast;
  wire                              s_axi_rvalid;


//***************************************************************************
  wire [2:0]                        vio_pll_shift;  
  wire [4:0]                        vio_pll_shift_sel;
  wire                              vio_pll_shift_ena; 
  wire                              pos_pll_shift_ena; 
  wire [2:0]                        phy_pll_shift;  
  wire [4:0]                        phy_pll_shift_sel;
  wire                              phy_pll_shift_ena; 
  wire                              ddr_reset; 
  wire                              sys_rst;
  wire  [2:0]                       phy_wr_pll_shift;
  wire                              idelay_ld       ;
  wire                              mpr_rdlvl_dly   ;
  wire  [7:0]                       wrlvl_dq_check  ;
  wire  [7:0]                       rd_level_dqs_check;  
  wire  [2:0]                       rdlvl_shift;  
  wire  [2:0]                       wrlvl_shift;  
  wire  [15:0]                      debug_fifo;  
  wire  [15:0]                      overflow_fifo;  
  wire  [6:0]                       init_cur_state;  
  wire  [35:0]                      ddr_debug_port;  
  wire                              app_rdy;  
  wire                              user_clk;  
  wire                              ddr_rstn;  
  wire                                phy_rddata_valid;
  wire [2*CK_RATIO*DQ_WIDTH-1:0]      phy_rd_data;
  wire [2*CK_RATIO*DATA_WIDTH-1:0]    app_rd_data_to_axi; 
  wire                                app_rd_data_end;
  wire                                app_rd_data_valid;
  wire [2*CK_RATIO*DQ_WIDTH-1:0]      rd_data;          
  wire                                rd_data_en;            
  wire                                rd_data_end;   
   
  
// Start of User Design top instance
//***************************************************************************
// The User design is instantiated below. The memory interface ports are
// connected to the top-level and the application interface ports are
// connected to the traffic generator module. This provides a reference
// for connecting the memory controller to system.
//***************************************************************************
always @(posedge user_clk or negedge sys_rst) begin
	if (!sys_rst)
		cnt <= 0;
    else if (cnt != CNT_INIT) 
        cnt <= cnt + 20'd1;
	else 
        cnt <= cnt;
end
assign ddr_rstn = (cnt == CNT_INIT);


generate
if (ASYN_AXI_CLK) begin
assign user_clk = axi_clk;

end else begin
assign user_clk = core_clk;
end
endgenerate
//***************************************************************************
// The traffic generation module instantiated below drives traffic (patterns)
// on the application interface of the memory controller
//***************************************************************************
//***************************************************************************

assign sys_rst       = pll_locked & user_pll_locked;

//***************************************************************************
ddr3_top                 u_ddr3_top
      (
      
    .axi_clk                (user_clk             ),
    .core_clk               (core_clk            ),
    .sdram_clk              (sdram_clk           ),  
    .rx_cal_clk             (rx_cal_clk          ),
    .tx_cal_clk             (tx_cal_clk          ),
    .tx_cal_clk_90edge      (tx_cal_clk_90edge   ),
    .rstn                   (ddr_rstn            ),      
    .pll_shift              (pll_shift           ),
    .pll_shift_sel          (pll_shift_sel       ),
    .pll_shift_ena          (pll_shift_ena       ), 
///////////////DDR BUS
    .ddr_ck_hi              (ddr_ck_hi           ),
    .ddr_ck_lo              (ddr_ck_lo           ),
    .ddr_cke                (ddr_cke             ),    
    .ddr_reset_n            (ddr_reset_n         ),
    .ddr_cs_n               (ddr_cs_n            ),
    .ddr_ras_n              (ddr_ras_n           ),
    .ddr_cas_n              (ddr_cas_n           ),
    .ddr_we_n               (ddr_we_n            ),     
    .ddr_addr               (ddr_addr            ),
    .ddr_ba                 (ddr_ba              ),

    .ddr_dqs_oe             (ddr_dqs_oe          ),
    .ddr_dqs_oe_n           (ddr_dqs_oe_n        ),
    .ddr_dq_oe              (ddr_dq_oe           ),
    .ddr_dqs_in_hi          (ddr_dqs_in_hi       ),
    .ddr_dqs_in_lo          (ddr_dqs_in_lo       ),
    .ddr_dq_in_hi           (ddr_dq_in_hi        ),
    .ddr_dq_in_lo           (ddr_dq_in_lo        ),

    .ddr_dqs_out_hi         (ddr_dqs_out_hi      ),
    .ddr_dqs_out_lo         (ddr_dqs_out_lo      ),
    .ddr_dq_out_hi          (ddr_dq_out_hi       ),
    .ddr_dq_out_lo          (ddr_dq_out_lo       ),
    
    .ddr_dm_hi              (ddr_dm_hi           ),
    .ddr_dm_lo              (ddr_dm_lo           ),
    .ddr_odt                (ddr_odt             ),

// Application interface ports
       .app_sr_req                     (1'b0),
       .app_ref_req                    (1'b0),
       .app_zq_req                     (1'b0),
       .app_sr_active                  (app_sr_active),
       .app_ref_ack                    (app_ref_ack),
       .app_zq_ack                     (app_zq_ack),

// Slave Interface Write Address Ports
       .s_axi_awid                     (s_axi_awid        ),
       .s_axi_awaddr                   (s_axi_awaddr      ),
       .s_axi_awlen                    (s_axi_awlen       ),
       .s_axi_awsize                   (s_axi_awsize      ),
       .s_axi_awburst                  (s_axi_awburst     ),
       .s_axi_awlock                   (s_axi_awlock      ),
       .s_axi_awcache                  (s_axi_awcache     ),
       .s_axi_awprot                   (s_axi_awprot      ),
       .s_axi_awqos                    (4'h0              ),
       .s_axi_awvalid                  (s_axi_awvalid     ),
       .s_axi_awready                  (s_axi_awready     ),
// Slave Interface Write Data Ports
       .s_axi_wdata                    (s_axi_wdata       ),
       .s_axi_wstrb                    (s_axi_wstrb       ),
       .s_axi_wlast                    (s_axi_wlast       ),
       .s_axi_wvalid                   (s_axi_wvalid      ),
       .s_axi_wready                   (s_axi_wready      ),
// Slave Interface Write Response Ports
       .s_axi_bid                      (s_axi_bid         ),
       .s_axi_bresp                    (s_axi_bresp       ),
       .s_axi_bvalid                   (s_axi_bvalid      ),
       .s_axi_bready                   (s_axi_bready      ),
// Slave Interface Read Address Ports
       .s_axi_arid                     (s_axi_arid        ),
       .s_axi_araddr                   (s_axi_araddr      ),
       .s_axi_arlen                    (s_axi_arlen       ),
       .s_axi_arsize                   (s_axi_arsize      ),
       .s_axi_arburst                  (s_axi_arburst     ),
       .s_axi_arlock                   (s_axi_arlock      ),
       .s_axi_arcache                  (s_axi_arcache     ),
       .s_axi_arprot                   (s_axi_arprot      ),
       .s_axi_arqos                    (4'h0              ),
       .s_axi_arvalid                  (s_axi_arvalid     ),
       .s_axi_arready                  (s_axi_arready     ),
// Slave Interface Read Data Ports
       .s_axi_rid                      (s_axi_rid         ),
       .s_axi_rdata                    (s_axi_rdata       ),
       .s_axi_rresp                    (s_axi_rresp       ),
       .s_axi_rlast                    (s_axi_rlast       ),
       .s_axi_rvalid                   (s_axi_rvalid      ),
       .s_axi_rready                   (s_axi_rready      ),
//DEBUG       
       .wrlvl_dq_check                 (wrlvl_dq_check    ) ,
       .rd_level_dqs_check             (rd_level_dqs_check) ,
       .rdlvl_shift                    (rdlvl_shift) ,
       .wrlvl_shift                    (wrlvl_shift) ,
       .init_cur_state                 (init_cur_state    ) ,
       .idelay_ld                      (idelay_ld         ) ,
       .mpr_rdlvl_dly                  (mpr_rdlvl_dly     ) ,
       .ddr_debug_port                 (ddr_debug_port    ) ,
       .cal_done                       (cal_done          ) 
       );
// End of User Design top instance

//***************************************************************************


//***************************************************************************
wire soc_reset;
wire [15:0] apb_paddr;
wire [31:0] apb_pwdata, apb_prdata;
wire apb_psel, apb_penable, apb_pready, apb_pwrite, apb_pslverror;
wire dma_irq;
// blit engine AXI (32-bit, SIZE=2) - goes to the width bridge, not the port
wire [31:0] dma_awaddr;
wire [7:0] dma_awlen;
wire dma_awvalid;
wire dma_awready;
wire [63:0] dma_wdata; wire [31:0] dma_fill_color;
wire dma_fill;
wire [7:0] dma_wstrb;
wire dma_wlast;
wire dma_wvalid;
wire dma_wready;
wire [1:0] dma_bresp;
wire dma_bvalid;
wire dma_bready;
wire [31:0] dma_araddr;
wire [7:0] dma_arlen;
wire dma_arvalid;
wire dma_arready;
wire [63:0] dma_rdata;
wire [1:0] dma_rresp;
wire dma_rlast;
wire dma_rvalid;
wire dma_rready;
// bridge AXI (full-width, SIZE=4 for the 16-byte DDR port)
wire [31:0] br_awaddr;
wire [7:0] br_awlen;
wire [2:0] br_awsize;
wire br_awvalid;
wire br_awready;
wire [127:0] br_wdata;
wire [15:0] br_wstrb;
wire br_wlast;
wire br_wvalid;
wire br_wready;
wire [1:0] br_bresp;
wire br_bvalid;
wire br_bready;
wire [31:0] br_araddr;
wire [7:0] br_arlen;
wire [2:0] br_arsize;
wire br_arvalid;
wire br_arready;
wire [127:0] br_rdata;
wire [1:0] br_rresp;
wire br_rlast;
wire br_rvalid;
wire br_rready;
wire [3:0] gpio_inputs = {1'b1, key_i};   /* KEY1..KEY3 -> SoC GPIO0 read, bit3 tied high */
wire [31:0] shared_araddr, video_araddr;
wire [127:0] shared_rdata, video_rdata;
wire [7:0] shared_arlen, video_arlen;
wire [2:0] shared_arsize, video_arsize;
wire shared_arvalid, shared_arready, shared_rvalid, shared_rready, shared_rlast;
wire video_arvalid, video_arready, video_rvalid, video_rready, video_rlast;
wire [1:0] shared_rresp, video_rresp;
// Third read client: blit_queue DDR command-ring fetch (128-bit, 16 B beats).
wire [31:0] fq_araddr;
wire [7:0]  fq_arlen;
wire [2:0]  fq_arsize;
wire        fq_arvalid, fq_arready, fq_rlast, fq_rvalid, fq_rready;
wire [127:0] fq_rdata;
wire [1:0]  fq_rresp;
wire [31:0] blit_prdata, video_prdata, perf_prdata;
wire perf_ready;
wire blit_error, video_error, perf_error;
wire video_select=apb_paddr[15:8]==8'h01;
wire perf_select=apb_paddr[15:8]==8'h02;
wire math_select=apb_paddr[15:8]==8'h03;
// The standalone USB experiment used page 8'h02; here 8'h02 is PER1 and 8'h03
// is the math accelerator, so the autonomous gamepad host lives on 8'h04.
wire usb_select=apb_paddr[15:8]==8'h04;
wire [31:0] usb_prdata;
wire usb_ready, usb_error, usb_oe;
wire [31:0] math_prdata;
wire math_ready, math_error;
/* Page 0x09: sprite_batch.  It turns 4 compact sprites per op9 descriptor
   into ordinary affine commands through the same queue staging path. */
wire sb_select=apb_paddr[15:8]==8'h09;
wire [31:0] sb_prdata; wire sb_ready, sb_error, sb_busy;
wire sb_stb_we; wire [5:0] sb_stb_idx; wire [31:0] sb_stb_data; wire sb_go;
wire fe_we; wire [1:0] fe_slot; wire [31:0] fe_data; wire fe_kick;
wire [13:0] dma_perf_events;
assign apb_prdata=sb_select ? sb_prdata : usb_select ? usb_prdata : math_select ? math_prdata : perf_select ? perf_prdata : video_select ? video_prdata : blit_prdata;
assign apb_pslverror=sb_select ? sb_error : usb_select ? usb_error : math_select ? math_error : perf_select ? perf_error : video_select ? video_error : blit_error;
wire blit_ready;
assign apb_pready=sb_select ? sb_ready : usb_select ? usb_ready : math_select ? math_ready : video_select ? 1'b1 : perf_select ? perf_ready : blit_ready;
assign usb_dp_oe=usb_oe;
assign usb_dm_oe=usb_oe;
usb_gamepad_host usb_host (
 .pclk(user_clk),.uclk(usb_clk48),.reset(soc_reset),.locked(usb_locked),
 .paddr(apb_paddr[7:0]),.psel(apb_psel && usb_select),.penable(apb_penable),
 .pwrite(apb_pwrite),.pwdata(apb_pwdata),.prdata(usb_prdata),
 .pready(usb_ready),.pslverror(usb_error),.dp_in(usb_dp_in),.dm_in(usb_dm_in),
 .dp_out(usb_dp_out),.dm_out(usb_dm_out),.oe(usb_oe)
);
wire [31:0] perf_events;
reg [2:0] perf_read_out; reg perf_write_pending,perf_response_pending;
always @(posedge user_clk)begin
 if(soc_reset)begin perf_read_out<=0;perf_write_pending<=0;perf_response_pending<=0;end
 else begin
  // Four outstanding bursts require three bits, including the value four.
  // track an outstanding count rather than one pending bit: a single bit was
  // cleared by the first RLAST even while the second burst was still returning,
  // under-counting shared_read_gap. Same-cycle issue+retire nets to no change.
  case({shared_arvalid&&shared_arready,shared_rvalid&&shared_rready&&shared_rlast})
   2'b10: perf_read_out<=perf_read_out+3'd1;
   2'b01: perf_read_out<=perf_read_out-3'd1;
   default: perf_read_out<=perf_read_out;
  endcase
  if(br_awvalid&&br_awready)perf_write_pending<=1;
  if(br_wvalid&&br_wready&&br_wlast)begin perf_write_pending<=0;perf_response_pending<=1;end
  if(br_bvalid&&br_bready)perf_response_pending<=0;
 end
end
assign perf_events[16]=shared_rvalid&&shared_rready;
assign perf_events[17]=video_rvalid&&video_rready;
assign perf_events[18]=br_rvalid&&br_rready;
assign perf_events[19]=br_arvalid&&!br_arready;
assign perf_events[20]=shared_arvalid&&!shared_arready;
assign perf_events[21]=(perf_read_out!=3'd0)&&!shared_rvalid;
assign perf_events[22]=shared_rvalid&&!shared_rready;
assign perf_events[23]=br_awvalid&&br_awready;
assign perf_events[24]=br_wvalid&&br_wready;
assign perf_events[25]=br_wvalid&&!br_wready;
assign perf_events[26]=perf_write_pending&&!br_wvalid;
assign perf_events[27]=perf_response_pending&&!br_bvalid;
assign perf_events[28]=shared_arvalid&&shared_arready;
assign perf_events[29]=video_arvalid&&!video_arready;
assign perf_events[30]=br_awvalid&&!br_awready;
assign perf_events[31]=br_bvalid&&br_bready;
perf_monitor u_perf(
 .clk(user_clk),.reset(soc_reset),.events(perf_events),
 .paddr(apb_paddr[7:0]),.psel(apb_psel&&perf_select),.penable(apb_penable),.pwrite(apb_pwrite),
 .pwdata(apb_pwdata),.prdata(perf_prdata),.pready(perf_ready),.pslverror(perf_error));
math_accel u_math_accel(
 .clk(user_clk),.reset(soc_reset),
 .paddr(apb_paddr[7:0]),.psel(apb_psel&&math_select),.penable(apb_penable),.pwrite(apb_pwrite),
 .pwdata(apb_pwdata),.prdata(math_prdata),.pready(math_ready),.pslverr(math_error));
soc u_sapphire_soc(
    .userInterruptA(dma_irq),
    .axiA_awready(1'b0), .axiA_wready(1'b0), .axiA_bvalid(1'b0), .axiA_bid(8'b0), .axiA_bresp(2'b0),
    .axiA_arready(1'b0), .axiA_rvalid(1'b0), .axiA_rdata(32'b0), .axiA_rid(8'b0), .axiA_rresp(2'b0), .axiA_rlast(1'b0), .axiAInterrupt(1'b0),
    .system_i2c_0_io_scl_read(1'b1), .system_i2c_0_io_sda_read(1'b1),
    .io_ddrMasters_0_clk(user_clk),
    .io_ddrMasters_0_aw_payload_prot(3'b0),
    .io_ddrMasters_0_aw_payload_qos(4'b0),
    .io_ddrMasters_0_aw_payload_cache(4'b0),
    .io_ddrMasters_0_aw_payload_lock(1'b0),
    .io_ddrMasters_0_aw_payload_burst(2'b01),
    .io_ddrMasters_0_aw_payload_size(br_awsize),
    .io_ddrMasters_0_aw_payload_region(4'b0),
    .io_ddrMasters_0_aw_payload_id(4'b0),
    .io_ddrMasters_0_ar_payload_prot(3'b0),
    .io_ddrMasters_0_ar_payload_qos(4'b0),
    .io_ddrMasters_0_ar_payload_cache(4'b0),
    .io_ddrMasters_0_ar_payload_lock(1'b0),
    .io_ddrMasters_0_ar_payload_burst(2'b01),
    .io_ddrMasters_0_ar_payload_size(shared_arsize),
    .io_ddrMasters_0_ar_payload_region(4'b0),
    .io_ddrMasters_0_ar_payload_id(4'b0),
    .io_ddrMasters_0_aw_payload_addr(br_awaddr),
    .io_ddrMasters_0_aw_payload_len(br_awlen),
    .io_ddrMasters_0_aw_valid(br_awvalid),
    .io_ddrMasters_0_aw_ready(br_awready),
    .io_ddrMasters_0_w_payload_data(br_wdata),
    .io_ddrMasters_0_w_payload_strb(br_wstrb),
    .io_ddrMasters_0_w_payload_last(br_wlast),
    .io_ddrMasters_0_w_valid(br_wvalid),
    .io_ddrMasters_0_w_ready(br_wready),
    .io_ddrMasters_0_b_payload_resp(br_bresp),
    .io_ddrMasters_0_b_valid(br_bvalid),
    .io_ddrMasters_0_b_ready(br_bready),
    .io_ddrMasters_0_ar_payload_addr(shared_araddr),
    .io_ddrMasters_0_ar_payload_len(shared_arlen),
    .io_ddrMasters_0_ar_valid(shared_arvalid),
    .io_ddrMasters_0_ar_ready(shared_arready),
    .io_ddrMasters_0_r_payload_data(shared_rdata),
    .io_ddrMasters_0_r_payload_resp(shared_rresp),
    .io_ddrMasters_0_r_payload_last(shared_rlast),
    .io_ddrMasters_0_r_valid(shared_rvalid),
    .io_ddrMasters_0_r_ready(shared_rready),

    .io_asyncReset                      (!sys_rst),
    .io_systemClk                       (user_clk                           ),

    //UART 0
    .system_uart_0_io_txd               (system_uart_0_io_txd               ),
    .system_uart_0_io_rxd               (system_uart_0_io_rxd               ),
    .io_memoryClk                       (user_clk                           ),
    .io_memoryReset                     (                                   ),
    .io_systemReset                     (soc_reset),
    //External Memory AXI4 Interface
    .io_ddrA_aw_payload_prot            (s_axi_awprot),//(                                  ),
    .io_ddrA_aw_payload_qos             (                                  ),//(                                  ),
    .io_ddrA_aw_payload_cache           (s_axi_awcache),//(                                  ),
    .io_ddrA_aw_payload_lock            (s_axi_awlock                     ),//(m1_axi_awlock                     ),
    .io_ddrA_aw_payload_burst           (s_axi_awburst                    ),//(m1_axi_awburst                    ),
    .io_ddrA_aw_payload_size            (s_axi_awsize                     ),//(m1_axi_awsize                     ),
    .io_ddrA_aw_payload_len             (s_axi_awlen                      ),//(m1_axi_awlen                      ),
    .io_ddrA_aw_payload_region          (                                 ),//(                                  ),
    .io_ddrA_aw_payload_id              (s_axi_awid                       ),//(m1_axi_awid                       ),
    .io_ddrA_aw_payload_addr            (s_axi_awaddr                     ),//(m1_axi_awaddr                     ),
    .io_ddrA_aw_ready                   (s_axi_awready                    ),//(m1_axi_awready                    ),
    .io_ddrA_aw_valid                   (s_axi_awvalid                    ),//(m1_axi_awvalid                    ),
    .io_ddrA_w_payload_last             (s_axi_wlast                      ),//(m1_axi_wlast                      ),
    .io_ddrA_w_ready                    (s_axi_wready                     ),//(m1_axi_wready                     ),
    .io_ddrA_w_valid                    (s_axi_wvalid                     ),  //(m1_axi_wvalid                     ),    
    .io_ddrA_w_payload_strb             (s_axi_wstrb                      ),//(m1_axi_wstrb                      ),
    .io_ddrA_w_payload_data             (s_axi_wdata                      ),//(m1_axi_wdata                      ),
    .io_ddrA_b_payload_resp             (s_axi_bresp),//(                                  ),
    .io_ddrA_b_payload_id               (s_axi_bid                        ),//(m1_axi_bid                        ),
    .io_ddrA_b_ready                    (s_axi_bready                     ),//(m1_axi_bready                     ),
    .io_ddrA_b_valid                    (s_axi_bvalid                     ),//(m1_axi_bvalid                     ),
    .io_ddrA_ar_payload_prot            (s_axi_arprot),//(                                  ),
    .io_ddrA_ar_payload_qos             (                                 ),//(                                  ),
    .io_ddrA_ar_payload_cache           (s_axi_arcache),//(                                  ),
    .io_ddrA_ar_payload_region          (                                 ),//(                                  ),
    .io_ddrA_ar_payload_lock            (s_axi_arlock                     ),//(m1_axi_arlock                     ),
    .io_ddrA_ar_payload_burst           (s_axi_arburst                    ),//(m1_axi_arburst                    ),
    .io_ddrA_ar_payload_size            (s_axi_arsize                     ),//(m1_axi_arsize                     ),
    .io_ddrA_ar_payload_len             (s_axi_arlen                      ),//(m1_axi_arlen                      ),
    .io_ddrA_ar_payload_id              (s_axi_arid                       ),//(m1_axi_arid                       ),
    .io_ddrA_ar_payload_addr            (s_axi_araddr                     ),//(m1_axi_araddr                     ),
    .io_ddrA_ar_ready                   (s_axi_arready                    ),//(m1_axi_arready                    ),
    .io_ddrA_ar_valid                   (s_axi_arvalid                    ),//(m1_axi_arvalid                    ),
    .io_ddrA_r_payload_last             (s_axi_rlast                      ),//(m1_axi_rlast                      ),
    .io_ddrA_r_payload_resp             (s_axi_rresp                      ),//(m1_axi_rresp                      ),
    .io_ddrA_r_payload_id               (s_axi_rid                        ),//(m1_axi_rid                        ),
    .io_ddrA_r_payload_data             (s_axi_rdata                      ),//(m1_axi_rdata                      ),
    .io_ddrA_r_ready                    (s_axi_rready                     ),//(m1_axi_rready                     ),
    .io_ddrA_r_valid                    (s_axi_rvalid                     ),//(m1_axi_rvalid                     ),
     //SPI 0
    .system_spi_0_io_sclk_write         (system_spi_0_io_sclk_write         ),
    .system_spi_0_io_data_0_writeEnable (system_spi_0_io_data_0_OE ),
    .system_spi_0_io_data_0_read        (system_spi_0_io_data_0_IN        ),
    .system_spi_0_io_data_0_write       (system_spi_0_io_data_0_OUT       ),
    .system_spi_0_io_data_1_writeEnable (system_spi_0_io_data_1_OE ),
    .system_spi_0_io_data_1_read        (system_spi_0_io_data_1_IN        ),
    .system_spi_0_io_data_1_write       (system_spi_0_io_data_1_OUT       ),
    .system_spi_0_io_data_2_writeEnable (                                   ),
    .system_spi_0_io_data_2_read        (1'b0),
    .system_spi_0_io_data_2_write       (                                   ),
    .system_spi_0_io_data_3_writeEnable (                                   ),
    .system_spi_0_io_data_3_read        (1'b0),
    .system_spi_0_io_data_3_write       (                                   ),
    .system_spi_0_io_ss                 (system_spi_0_io_ss                 ),
    //APB 0
    .io_apbSlave_0_PADDR                (apb_paddr                          ),
    .io_apbSlave_0_PSEL                 (apb_psel                           ),
    .io_apbSlave_0_PENABLE              (apb_penable                        ),
    .io_apbSlave_0_PREADY               (apb_pready                         ),
    .io_apbSlave_0_PWRITE               (apb_pwrite                         ),
    .io_apbSlave_0_PWDATA               (apb_pwdata                         ),
    .io_apbSlave_0_PRDATA               (apb_prdata                         ),
    .io_apbSlave_0_PSLVERROR            (apb_pslverror                      ),

    .system_gpio_0_io_write             ( soc_gpio_OUT                      ),//,
    .system_gpio_0_io_read              ( gpio_inputs                       ),//
    .system_gpio_0_io_writeEnable       ( soc_gpio_OE                       ),//, 


    //Hard Jtag Tap
    .jtagCtrl_tck                       (jtag_inst1_TCK                     ),
    .jtagCtrl_tdi                       (jtag_inst1_TDI                     ),
    .jtagCtrl_tdo                       (jtag_inst1_TDO                     ),
    .jtagCtrl_enable                    (jtag_inst1_SEL                     ),
    .jtagCtrl_capture                   (jtag_inst1_CAPTURE                 ),
    .jtagCtrl_shift                     (jtag_inst1_SHIFT                   ),
    .jtagCtrl_update                    (jtag_inst1_UPDATE                  ),
    .jtagCtrl_reset                     (jtag_inst1_RESET                   )

);


blit_queue_w2 #(.FAST_FILL(1),.TILE_BUFFER(0),.RING_SLOTS(256),.SLOT_SHIFT(11)) u_blit_dma( // 64-bit pair writes; 256 x 2 KiB ring
    .m_fill(dma_fill),.m_fill_color(dma_fill_color),
    .perf_events(dma_perf_events),
    .clk(user_clk), .reset(soc_reset), .ddr_ready(cal_done), .irq(dma_irq),
    .paddr(apb_paddr), .psel(apb_psel && !video_select && !perf_select && !math_select && !usb_select && !sb_select), .penable(apb_penable), .pwrite(apb_pwrite),
    .pwdata(apb_pwdata), .prdata(blit_prdata), .pready(blit_ready), .pslverror(blit_error),
    .m_awaddr(dma_awaddr),
    .m_awlen(dma_awlen),
    .m_awvalid(dma_awvalid),
    .m_awready(dma_awready),
    .m_wdata(dma_wdata),
    .m_wstrb(dma_wstrb),
    .m_wlast(dma_wlast),
    .m_wvalid(dma_wvalid),
    .m_wready(dma_wready),
    .m_bresp(dma_bresp),
    .m_bvalid(dma_bvalid),
    .m_bready(dma_bready),
    .m_araddr(dma_araddr),
    .m_arlen(dma_arlen),
    .m_arvalid(dma_arvalid),
    .m_arready(dma_arready),
    .m_rdata(dma_rdata),
    .m_rresp(dma_rresp),
    .m_rlast(dma_rlast),
    .m_rvalid(dma_rvalid),
    .m_rready(dma_rready),
    .f_araddr(fq_araddr),.f_arlen(fq_arlen),.f_arsize(fq_arsize),
    .f_arvalid(fq_arvalid),.f_arready(fq_arready),
    .f_rdata(fq_rdata),.f_rresp(fq_rresp),.f_rlast(fq_rlast),
    .f_rvalid(fq_rvalid),.f_rready(fq_rready),
    .sb_stb_we(sb_stb_we),.sb_stb_idx(sb_stb_idx[4:0]),.sb_stb_data(sb_stb_data),
    .sb_go(sb_go),
    .fe_we(fe_we),.fe_slot(fe_slot),.fe_data(fe_data),.fe_kick(fe_kick),
    .sp_idle(~sb_busy)
);
sprite_batch #(.NSPR(16),.NCELL(32),.RAW_CLIP_H(480)) u_sprite_batch(
 .clk(user_clk),.reset(soc_reset),
 .paddr(apb_paddr[7:0]),.psel(apb_psel && sb_select),
 .penable(apb_penable),.pwrite(apb_pwrite),.pwdata(apb_pwdata),
 .prdata(sb_prdata),.pready(sb_ready),.pslverr(sb_error),
 .sb_stb_we(sb_stb_we),.sb_stb_idx(sb_stb_idx),.sb_stb_data(sb_stb_data),
 .sb_go(sb_go),
 .fe_we(fe_we),.fe_slot(fe_slot),.fe_data(fe_data),.fe_kick(fe_kick),
 .busy(sb_busy),
 .sp_push(1'b0),.sp_sx(32'sd0),.sp_sy(32'sd0),.sp_sc(32'sd0),.sp_inv(32'sd0),
 .sp_ang(10'd0),.sp_cell(6'd0),.sp_alpha(8'd0),.sp_ready()
);
assign perf_events[13:0]=dma_perf_events;
assign perf_events[15:14]=2'b0;

//***************************************************************************


//***************************************************************************

axi_bridge_w2 #(.FAST_FILL(1)) u_axi_bridge(
 .e_fill(dma_fill),.e_fill_color(dma_fill_color),
 .clk(user_clk), .reset(soc_reset),
 .e_awaddr(dma_awaddr), .e_awlen(dma_awlen), .e_awvalid(dma_awvalid), .e_awready(dma_awready),
 .e_wdata(dma_wdata), .e_wstrb(dma_wstrb), .e_wlast(dma_wlast), .e_wvalid(dma_wvalid), .e_wready(dma_wready),
 .e_bresp(dma_bresp), .e_bvalid(dma_bvalid), .e_bready(dma_bready),
 .e_araddr(dma_araddr), .e_arlen(dma_arlen), .e_arvalid(dma_arvalid), .e_arready(dma_arready),
 .e_rdata(dma_rdata), .e_rresp(dma_rresp), .e_rlast(dma_rlast), .e_rvalid(dma_rvalid), .e_rready(dma_rready),
 .s_awaddr(br_awaddr), .s_awlen(br_awlen), .s_awsize(br_awsize), .s_awvalid(br_awvalid), .s_awready(br_awready),
 .s_wdata(br_wdata), .s_wstrb(br_wstrb), .s_wlast(br_wlast), .s_wvalid(br_wvalid), .s_wready(br_wready),
 .s_bresp(br_bresp), .s_bvalid(br_bvalid), .s_bready(br_bready),
 .s_araddr(br_araddr), .s_arlen(br_arlen), .s_arsize(br_arsize), .s_arvalid(br_arvalid), .s_arready(br_arready),
 .s_rdata(br_rdata), .s_rresp(br_rresp), .s_rlast(br_rlast), .s_rvalid(br_rvalid), .s_rready(br_rready)
);

axi_read_mux u_read_mux(
 .clk(user_clk),.reset(soc_reset),
 .a_addr(br_araddr),.a_len(br_arlen),.a_size(br_arsize),.a_valid(br_arvalid),.a_ready(br_arready),
 .a_data(br_rdata),.a_resp(br_rresp),.a_last(br_rlast),.a_rvalid(br_rvalid),.a_rready(br_rready),
 .b_addr(video_araddr),.b_len(video_arlen),.b_size(video_arsize),.b_valid(video_arvalid),.b_ready(video_arready),
 .b_data(video_rdata),.b_resp(video_rresp),.b_last(video_rlast),.b_rvalid(video_rvalid),.b_rready(video_rready),
 .c_addr(fq_araddr),.c_len(fq_arlen),.c_size(fq_arsize),.c_valid(fq_arvalid),.c_ready(fq_arready),
 .c_data(fq_rdata),.c_resp(fq_rresp),.c_last(fq_rlast),.c_rvalid(fq_rvalid),.c_rready(fq_rready),
 .m_addr(shared_araddr),.m_len(shared_arlen),.m_size(shared_arsize),.m_valid(shared_arvalid),.m_ready(shared_arready),
 .m_data(shared_rdata),.m_resp(shared_rresp),.m_last(shared_rlast),.m_rvalid(shared_rvalid),.m_rready(shared_rready),
 .depth_limit_i(4'd0),.cnt_o()  // main-tree top: legacy DEPTH=4 pool, no probe wiring
);
wire [23:0] video_rgb;
wire video_hs,video_vs,video_de;
// Seven source rows of lookahead absorb the measured ~160 us DDR stalls
// during rRootage stage setup while the CPU and renderer share DDR.
// Native 640x480@60: 1x scanout, VGA polarity. 25.2 MHz pixel clock
// (PLL 25 MHz x126/125) gives exactly 60.000 Hz at 800x525. Change these
// with firmware/display.h and the HDMI PLL together.
video_scanout #(
 .LINE_BANKS(8),
 .SRC_W(640), .SRC_H(480), .SCALE(1),
 .H_FP(16), .H_SYNC(96), .H_TOTAL(800),
 .V_FP(10), .V_SYNC(2), .V_TOTAL(525), .NEG_SYNC(1),
 .FB0_BASE(32'h00100000), .FB1_BASE(32'h00400000), .FB2_BASE(32'h00540000),
 .NUM_BUFFERS(2), .BEATS_PER_BURST(160), .BURSTS_PER_ROW(1)
) u_video(
 .clk(user_clk),.reset(soc_reset),.ddr_ready(cal_done),
 .pixel_clk(hdmi_tx_slow_clk),.video_locked(hdmi_tx_locked),
 .paddr(apb_paddr[7:0]),.psel(apb_psel && video_select),.penable(apb_penable),.pwrite(apb_pwrite),
 .pwdata(apb_pwdata),.prdata(video_prdata),.pslverror(video_error),
 .araddr(video_araddr),.arlen(video_arlen),.arsize(video_arsize),.arvalid(video_arvalid),.arready(video_arready),
 .rdata(video_rdata),.rresp(video_rresp),.rlast(video_rlast),.rvalid(video_rvalid),.rready(video_rready),
 .rgb(video_rgb),.hs(video_hs),.vs(video_vs),.de(video_de)
);
wire [9:0] blue_tmds,green_tmds,red_tmds,clock_tmds;
reg [2:0] hdmi_reset_sync;
always @(posedge hdmi_tx_slow_clk or negedge hdmi_tx_locked)
 if(!hdmi_tx_locked) hdmi_reset_sync<=7;
 else hdmi_reset_sync<={hdmi_reset_sync[1:0],1'b0};
dvi_encoder u_dvi(
 .pixelclk(hdmi_tx_slow_clk),.rstin(hdmi_reset_sync[2]),
 .blue_din(video_rgb[7:0]),.green_din(video_rgb[15:8]),.red_din(video_rgb[23:16]),
 .hsync(video_hs),.vsync(video_vs),.de(video_de),
 .tmds_data0(blue_tmds),.tmds_data1(green_tmds),.tmds_data2(red_tmds),.tmds_clk(clock_tmds)
);
// Board HDMI differential pair polarity matches the supplied TX reference.
assign tmds_data0_o=~blue_tmds;
assign tmds_data1_o=~green_tmds;
assign tmds_data2_o=~red_tmds;
assign tmds_clk_o=~clock_tmds;
assign {tmds_data0_TX_OE,tmds_data1_TX_OE,tmds_data2_TX_OE,tmds_clk_TX_OE}=4'hf;
assign {tmds_data0_TX_RST,tmds_data1_TX_RST,tmds_data2_TX_RST,tmds_clk_TX_RST}=4'h0;
endmodule
