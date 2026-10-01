// soc_top.v -- gpu_soc P1 skeleton top level
// CPU (VexRiscv, single-precision FPU, 16KB 4-way D-cache) + DDR3 + UART/GPIO/JTAG
// + scanout/DVI. No render engine, no coprocessors (added in P2/P3).
// Infrastructure segments extracted from the verified ddr3_example_top.v.
`define Efinity_Debug
`include "ddr3_controller/ddr3_parameter.vh"

module soc_top #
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


// ---- DDR3 slave port, tied straight to the SoC io_ddrMasters_0 ----
wire [7:0] ddr_awid;
wire [31:0] ddr_awaddr;
wire [7:0] ddr_awlen;
wire [2:0] ddr_awsize;
wire [1:0] ddr_awburst;
wire ddr_awlock;
wire [3:0] ddr_awcache;
wire [2:0] ddr_awprot;
wire ddr_awvalid;
wire ddr_awready;
wire [127:0] ddr_wdata;
wire [15:0] ddr_wstrb;
wire ddr_wlast;
wire ddr_wvalid;
wire ddr_wready;
wire [7:0] ddr_bid;
wire [1:0] ddr_bresp;
wire ddr_bvalid;
wire ddr_bready;
wire [7:0] ddr_arid;
wire [31:0] ddr_araddr;
wire [7:0] ddr_arlen;
wire [2:0] ddr_arsize;
wire [1:0] ddr_arburst;
wire ddr_arlock;
wire [3:0] ddr_arcache;
wire [2:0] ddr_arprot;
wire ddr_arvalid;
wire ddr_arready;
wire [7:0] ddr_rid;
wire [127:0] ddr_rdata;
wire [1:0] ddr_rresp;
wire ddr_rlast;
wire ddr_rvalid;
wire ddr_rready;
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
       .s_axi_awid                     (ddr_awid        ),
       .s_axi_awaddr                   (ddr_awaddr      ),
       .s_axi_awlen                    (ddr_awlen       ),
       .s_axi_awsize                   (ddr_awsize      ),
       .s_axi_awburst                  (ddr_awburst     ),
       .s_axi_awlock                   (ddr_awlock      ),
       .s_axi_awcache                  (ddr_awcache     ),
       .s_axi_awprot                   (ddr_awprot      ),
       .s_axi_awqos                    (4'h0              ),
       .s_axi_awvalid                  (ddr_awvalid     ),
       .s_axi_awready                  (ddr_awready     ),
// Slave Interface Write Data Ports
       .s_axi_wdata                    (ddr_wdata       ),
       .s_axi_wstrb                    (ddr_wstrb       ),
       .s_axi_wlast                    (ddr_wlast       ),
       .s_axi_wvalid                   (ddr_wvalid      ),
       .s_axi_wready                   (ddr_wready      ),
// Slave Interface Write Response Ports
       .s_axi_bid                      (ddr_bid         ),
       .s_axi_bresp                    (ddr_bresp       ),
       .s_axi_bvalid                   (ddr_bvalid      ),
       .s_axi_bready                   (ddr_bready      ),
// Slave Interface Read Address Ports
       .s_axi_arid                     (ddr_arid        ),
       .s_axi_araddr                   (ddr_araddr      ),
       .s_axi_arlen                    (ddr_arlen       ),
       .s_axi_arsize                   (ddr_arsize      ),
       .s_axi_arburst                  (ddr_arburst     ),
       .s_axi_arlock                   (ddr_arlock      ),
       .s_axi_arcache                  (ddr_arcache     ),
       .s_axi_arprot                   (ddr_arprot      ),
       .s_axi_arqos                    (4'h0              ),
       .s_axi_arvalid                  (ddr_arvalid     ),
       .s_axi_arready                  (ddr_arready     ),
// Slave Interface Read Data Ports
       .s_axi_rid                      (ddr_rid         ),
       .s_axi_rdata                    (ddr_rdata       ),
       .s_axi_rresp                    (ddr_rresp       ),
       .s_axi_rlast                    (ddr_rlast       ),
       .s_axi_rvalid                   (ddr_rvalid      ),
       .s_axi_rready                   (ddr_rready      ),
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
// Topology (verified against the generated SoC's port directions):
//   io_ddrA_*         = the SoC's DDR MASTER  -> DDR3 controller s_axi_*
//   io_ddrMasters_0_* = the SoC's DDR SLAVE   <- external masters (scanout)
//***************************************************************************
wire soc_reset;
wire [3:0] gpio_inputs = {1'b1, key_i};   /* KEY1..KEY3 -> SoC GPIO0, bit3 tied high */
wire [15:0] apb_paddr;
wire [31:0] apb_pwdata, apb_prdata;
wire apb_psel, apb_penable, apb_pready, apb_pwrite, apb_pslverror;
wire dma_irq;


// Scanout read master (feeds the SoC's io_ddrMasters_0 slave port)
wire [31:0]  video_araddr;
wire [7:0]   video_arlen;
wire [2:0]   video_arsize;
wire         video_arvalid, video_arready;
wire [127:0] video_rdata;
wire [1:0]   video_rresp;
wire         video_rlast, video_rvalid, video_rready;
wire [31:0]  video_prdata;
wire         video_error;
wire video_select = apb_paddr[15:8]==8'h01;

// ---- P2 rasterizer: blit_queue ring + render-target bridge (APB slot 0x02) ----
/* Must precede first use: an implicit undriven net here silently deselects the
   front end (VDB lesson). Slot 0x08 = registers, slot 0x09 = 256-entry palette. */
wire fe_select = (apb_paddr[15:8]==8'h08) ||
                 ((apb_paddr[11:8]>=4'h9) && (apb_paddr[11:8]<=4'hC));
wire raster_select = apb_paddr[15:8]==8'h00;   /* legacy blit slot: the
ported game firmware's B(o) macro addresses the engine here */
wire [31:0] raster_prdata;
wire raster_pready, raster_error, raster_irq;
wire dma_fill;
wire [31:0] dma_fill_color;
wire [31:0] dma_awaddr;
wire [7:0]  dma_awlen;
wire dma_awvalid, dma_awready;
wire [31:0] dma_wdata;
wire [3:0]  dma_wstrb;
wire dma_wlast, dma_wvalid, dma_wready;
wire [1:0]  dma_bresp;
wire dma_bvalid, dma_bready;
wire [31:0] dma_araddr;
wire [7:0]  dma_arlen;
wire dma_arvalid, dma_arready;
wire [31:0] dma_rdata;
wire [1:0]  dma_rresp;
wire dma_rlast, dma_rvalid, dma_rready;
// command-ring fetch: native 128-bit read master
wire [31:0] fq_araddr;
wire [7:0]  fq_arlen;
wire [2:0]  fq_arsize;
wire fq_arvalid, fq_arready;
wire [127:0] fq_rdata;
wire [1:0]  fq_rresp;
wire fq_rlast, fq_rvalid, fq_rready;
// render-target bridge SoC side (128-bit)
wire [31:0] rt_awaddr;
wire [7:0]  rt_awlen;
wire [2:0]  rt_awsize;
wire rt_awvalid, rt_awready;
wire [127:0] rt_wdata;
wire [15:0] rt_wstrb;
wire rt_wlast, rt_wvalid, rt_wready;
wire [1:0]  rt_bresp;
wire rt_bvalid, rt_bready;
wire [31:0] br_araddr;
wire [7:0]  br_arlen;
wire [2:0]  br_arsize;
wire br_arvalid, br_arready;
wire [127:0] br_rdata;
wire [1:0]  br_rresp;
wire br_rlast, br_rvalid, br_rready;
// shared read channel -> ddrMasters_0 AR/R
wire [31:0] shared_araddr;
wire [7:0]  shared_arlen;
wire [2:0]  shared_arsize;
wire shared_arvalid, shared_arready;
wire [127:0] shared_rdata;
wire [1:0]  shared_rresp;
wire shared_rlast, shared_rvalid, shared_rready;
wire [95:0] mux_dbg;   /* 读 mux 对账 -> 前端 0xa0/0xa4/0xa8 */

soc u_sapphire_soc(
    .userInterruptA(dma_irq),
    .axiA_awready(1'b0), .axiA_wready(1'b0), .axiA_bvalid(1'b0), .axiA_bid(8'b0), .axiA_bresp(2'b0),
    .axiA_arready(1'b0), .axiA_rvalid(1'b0), .axiA_rdata(32'b0), .axiA_rid(8'b0), .axiA_rresp(2'b0), .axiA_rlast(1'b0), .axiAInterrupt(1'b0),
    .io_ddrMasters_0_clk(user_clk),
    // ---- external master port: write = raster bridge, read = shared mux ----
    .io_ddrMasters_0_aw_payload_prot(3'b0), .io_ddrMasters_0_aw_payload_qos(4'b0),
    .io_ddrMasters_0_aw_payload_cache(4'b0), .io_ddrMasters_0_aw_payload_lock(1'b0),
    .io_ddrMasters_0_aw_payload_burst(2'b01), .io_ddrMasters_0_aw_payload_size(arb_awsize),
    .io_ddrMasters_0_aw_payload_region(4'b0), .io_ddrMasters_0_aw_payload_id(arb_awid),
    .io_ddrMasters_0_aw_payload_addr(arb_awaddr), .io_ddrMasters_0_aw_payload_len(arb_awlen),
    .io_ddrMasters_0_aw_valid(arb_awvalid), .io_ddrMasters_0_aw_ready(arb_awready),
    .io_ddrMasters_0_w_payload_data(arb_wdata), .io_ddrMasters_0_w_payload_strb(arb_wstrb),
    .io_ddrMasters_0_w_payload_last(arb_wlast), .io_ddrMasters_0_w_valid(arb_wvalid), .io_ddrMasters_0_w_ready(arb_wready),
    .io_ddrMasters_0_b_payload_resp(arb_bresp), .io_ddrMasters_0_b_payload_id(arb_bid), .io_ddrMasters_0_b_valid(arb_bvalid), .io_ddrMasters_0_b_ready(arb_bready),
    .io_ddrMasters_0_ar_payload_prot(3'b0), .io_ddrMasters_0_ar_payload_qos(4'b0),
    .io_ddrMasters_0_ar_payload_cache(4'b0), .io_ddrMasters_0_ar_payload_lock(1'b0),
    .io_ddrMasters_0_ar_payload_burst(2'b01), .io_ddrMasters_0_ar_payload_region(4'b0),
    .io_ddrMasters_0_ar_payload_id(4'b0),
    .io_ddrMasters_0_ar_payload_size(shared_arsize), .io_ddrMasters_0_ar_payload_len(shared_arlen),
    .io_ddrMasters_0_ar_payload_addr(shared_araddr),
    .io_ddrMasters_0_ar_valid(shared_arvalid), .io_ddrMasters_0_ar_ready(shared_arready),
    .io_ddrMasters_0_r_payload_data(shared_rdata), .io_ddrMasters_0_r_payload_resp(shared_rresp),
    .io_ddrMasters_0_r_payload_last(shared_rlast), .io_ddrMasters_0_r_payload_id(),
    .io_ddrMasters_0_r_valid(shared_rvalid), .io_ddrMasters_0_r_ready(shared_rready),
    // ---- SoC's own DDR master -> DDR3 controller ----
    .io_ddrA_aw_payload_prot(ddr_awprot), .io_ddrA_aw_payload_qos(),
    .io_ddrA_aw_payload_cache(ddr_awcache), .io_ddrA_aw_payload_lock(ddr_awlock),
    .io_ddrA_aw_payload_burst(ddr_awburst), .io_ddrA_aw_payload_size(ddr_awsize),
    .io_ddrA_aw_payload_region(), .io_ddrA_aw_payload_id(ddr_awid),
    .io_ddrA_aw_payload_addr(ddr_awaddr), .io_ddrA_aw_payload_len(ddr_awlen),
    .io_ddrA_aw_valid(ddr_awvalid), .io_ddrA_aw_ready(ddr_awready),
    .io_ddrA_w_payload_data(ddr_wdata), .io_ddrA_w_payload_strb(ddr_wstrb),
    .io_ddrA_w_payload_last(ddr_wlast), .io_ddrA_w_valid(ddr_wvalid), .io_ddrA_w_ready(ddr_wready),
    .io_ddrA_b_payload_resp(ddr_bresp), .io_ddrA_b_payload_id(ddr_bid),
    .io_ddrA_b_valid(ddr_bvalid), .io_ddrA_b_ready(ddr_bready),
    .io_ddrA_ar_payload_prot(ddr_arprot), .io_ddrA_ar_payload_qos(),
    .io_ddrA_ar_payload_cache(ddr_arcache), .io_ddrA_ar_payload_lock(ddr_arlock),
    .io_ddrA_ar_payload_burst(ddr_arburst), .io_ddrA_ar_payload_size(ddr_arsize),
    .io_ddrA_ar_payload_region(), .io_ddrA_ar_payload_id(ddr_arid),
    .io_ddrA_ar_payload_addr(ddr_araddr), .io_ddrA_ar_payload_len(ddr_arlen),
    .io_ddrA_ar_valid(ddr_arvalid), .io_ddrA_ar_ready(ddr_arready),
    .io_ddrA_r_payload_data(ddr_rdata), .io_ddrA_r_payload_resp(ddr_rresp),
    .io_ddrA_r_payload_last(ddr_rlast), .io_ddrA_r_payload_id(ddr_rid),
    .io_ddrA_r_valid(ddr_rvalid), .io_ddrA_r_ready(ddr_rready),

    .io_asyncReset(!sys_rst),
    .io_systemClk(user_clk),
    .system_uart_0_io_txd(system_uart_0_io_txd),
    .system_uart_0_io_rxd(system_uart_0_io_rxd),
    .io_memoryClk(user_clk),
    .io_memoryReset(),
    .io_systemReset(soc_reset),
    .system_spi_0_io_sclk_write(system_spi_0_io_sclk_write),
    .system_spi_0_io_data_0_writeEnable(system_spi_0_io_data_0_OE),
    .system_spi_0_io_data_0_read(system_spi_0_io_data_0_IN),
    .system_spi_0_io_data_0_write(system_spi_0_io_data_0_OUT),
    .system_spi_0_io_data_1_writeEnable(system_spi_0_io_data_1_OE),
    .system_spi_0_io_data_1_read(system_spi_0_io_data_1_IN),
    .system_spi_0_io_data_1_write(system_spi_0_io_data_1_OUT),
    .system_spi_0_io_data_2_writeEnable(), .system_spi_0_io_data_2_read(1'b0), .system_spi_0_io_data_2_write(),
    .system_spi_0_io_data_3_writeEnable(), .system_spi_0_io_data_3_read(1'b0), .system_spi_0_io_data_3_write(),
    .system_spi_0_io_ss(system_spi_0_io_ss),
    .io_apbSlave_0_PADDR(apb_paddr), .io_apbSlave_0_PSEL(apb_psel), .io_apbSlave_0_PENABLE(apb_penable),
    .io_apbSlave_0_PREADY(apb_pready), .io_apbSlave_0_PWRITE(apb_pwrite), .io_apbSlave_0_PWDATA(apb_pwdata),
    .io_apbSlave_0_PRDATA(apb_prdata), .io_apbSlave_0_PSLVERROR(apb_pslverror),
    .system_gpio_0_io_write(soc_gpio_OUT), .system_gpio_0_io_read(gpio_inputs),
    .system_gpio_0_io_writeEnable(soc_gpio_OE),
    .jtagCtrl_tck(jtag_inst1_TCK), .jtagCtrl_tdi(jtag_inst1_TDI), .jtagCtrl_tdo(jtag_inst1_TDO),
    .jtagCtrl_enable(jtag_inst1_SEL), .jtagCtrl_capture(jtag_inst1_CAPTURE),
    .jtagCtrl_shift(jtag_inst1_SHIFT), .jtagCtrl_update(jtag_inst1_UPDATE),
    .jtagCtrl_reset(jtag_inst1_RESET)
);
// ---- USB gamepad host (APB slot 0x04, same layout as the old top) ----
wire usb_select = apb_paddr[15:8]==8'h04;
wire [31:0] usb_prdata;
wire usb_ready, usb_error, usb_oe;
usb_gamepad_host usb_host(
 .pclk(user_clk),.uclk(usb_clk48),.reset(soc_reset),.locked(usb_locked),
 .paddr(apb_paddr[7:0]),.psel(apb_psel && usb_select),.penable(apb_penable),
 .pwrite(apb_pwrite),.pwdata(apb_pwdata),.prdata(usb_prdata),
 .pready(usb_ready),.pslverror(usb_error),.dp_in(usb_dp_in),.dm_in(usb_dm_in),
 .dp_out(usb_dp_out),.dm_out(usb_dm_out),.oe(usb_oe));
assign usb_dp_oe = usb_oe;
assign usb_dm_oe = usb_oe;

assign apb_pready    = fe_select ? fe_pready :
                       usb_select ? usb_ready :
                       raster_select ? raster_pready : 1'b1;
assign apb_prdata    = fe_select ? fe_prdata :
                       usb_select ? usb_prdata :
                       raster_select ? raster_prdata : (video_select ? video_prdata : 32'b0);
assign apb_pslverror = (raster_select && raster_error) || (fe_select && fe_pslverr) ||
                       (usb_select && usb_error);
assign dma_irq       = raster_irq;

/* Write arbitration (proven soc_unified): A = raster bridge passthrough
 * priority, B = GPU frontend descriptor stream (transaction-level borrow). */
axi_write_arb u_write_arb(
 .clk(user_clk),.reset(soc_reset),
 .a_awaddr(rt_awaddr),.a_awlen(rt_awlen),.a_awsize(rt_awsize),
 .a_awvalid(rt_awvalid),.a_awready(rt_awready),
 .a_wdata(rt_wdata),.a_wstrb(rt_wstrb),.a_wlast(rt_wlast),
 .a_wvalid(rt_wvalid),.a_wready(rt_wready),
 .a_bresp(rt_bresp),.a_bvalid(rt_bvalid),.a_bready(rt_bready),
 .b_awaddr(fe_awaddr),.b_awlen(fe_awlen),.b_awsize(fe_awsize),
 .b_awvalid(fe_awvalid),.b_awready(fe_awready),
 .b_wdata(fe_wdata),.b_wstrb(fe_wstrb),.b_wlast(fe_wlast),
 .b_wvalid(fe_wvalid),.b_wready(fe_wready),
 .b_bresp(fe_bresp),.b_bvalid(fe_bvalid),.b_bready(fe_bready),
 .m_awaddr(arb_awaddr),.m_awlen(arb_awlen),.m_awsize(arb_awsize),
 .m_awvalid(arb_awvalid),.m_awready(arb_awready),
 .m_wdata(arb_wdata),.m_wstrb(arb_wstrb),.m_wlast(arb_wlast),
 .m_wvalid(arb_wvalid),.m_wready(arb_wready),
 .m_bresp(arb_bresp),.m_bvalid(arb_bvalid),.m_bready(arb_bready),
 .dbg(arb_dbg)
);

// ---- P3 GPU front end ----
wire fe_vld, fe_sof, fe_eof, fe_rdy;   /* 前端描述符 BRAM 队列 -> blit_queue 推人口 */
wire [31:0] fe_fdata;
ge_frontend u_frontend(
 .clk(user_clk),.reset(soc_reset),
 .paddr(apb_paddr[15:0]),.psel(apb_psel && fe_select),.penable(apb_penable),.pwrite(apb_pwrite),
 .pwdata(apb_pwdata),.prdata(fe_prdata),.pready(fe_pready),.pslverror(fe_pslverr),
 .dbg_arb(arb_dbg),
 .dbg_mux(mux_dbg),
 .fe_vld(fe_vld),.fe_data(fe_fdata),.fe_sof(fe_sof),.fe_eof(fe_eof),.fe_rdy(fe_rdy),
 .m_awaddr(fe_awaddr),.m_awlen(fe_awlen),.m_awsize(fe_awsize),
 .m_awvalid(fe_awvalid),.m_awready(fe_awready),
 .m_wdata(fe_wdata),.m_wstrb(fe_wstrb),.m_wlast(fe_wlast),.m_wvalid(fe_wvalid),.m_wready(fe_wready),
 .m_bresp(fe_bresp),.m_bvalid(fe_bvalid),.m_bready(fe_bready)
);

// ---- P3 GPU front end: element table -> descriptors (APB slot 0x03) ----
wire [31:0] fe_prdata;
wire fe_pready, fe_pslverr;
// frontend write master (arb client B)
wire [31:0] fe_awaddr; wire [7:0] fe_awlen; wire [2:0] fe_awsize;
wire fe_awvalid, fe_awready;
wire [127:0] fe_wdata; wire [15:0] fe_wstrb;
wire fe_wlast, fe_wvalid, fe_wready;
wire [1:0] fe_bresp; wire fe_bvalid, fe_bready;
// write arbitration: A = raster bridge (passthrough priority), B = frontend
wire [31:0] arb_awaddr; wire [7:0] arb_awlen; wire [2:0] arb_awsize;
wire arb_awvalid, arb_awready;
wire [127:0] arb_wdata; wire [15:0] arb_wstrb;
wire arb_wlast, arb_wvalid, arb_wready;
wire [1:0] arb_bresp; wire arb_bvalid, arb_bready;
wire [95:0] arb_dbg;  /* 写仲裁探针/计数 -> 前端 0x54/58/5c/7c */

// ---- P2 rasterizer instances (proven soc_unified engine stack) ----
blit_queue #(.FAST_FILL(1),.TILE_BUFFER(0)) u_raster(
 .m_fill(dma_fill),.m_fill_color(dma_fill_color),
 .perf_events(),
 .clk(user_clk),.reset(soc_reset),.ddr_ready(cal_done),.irq(raster_irq),
 .paddr(apb_paddr[15:0]), .psel(apb_psel && raster_select), .penable(apb_penable), .pwrite(apb_pwrite),
 .pwdata(apb_pwdata), .prdata(raster_prdata), .pready(raster_pready), .pslverror(raster_error),
 .m_awaddr(dma_awaddr),.m_awlen(dma_awlen),.m_awvalid(dma_awvalid),.m_awready(dma_awready),
 .m_wdata(dma_wdata),.m_wstrb(dma_wstrb),.m_wlast(dma_wlast),.m_wvalid(dma_wvalid),.m_wready(dma_wready),
 .m_bresp(dma_bresp),.m_bvalid(dma_bvalid),.m_bready(dma_bready),
 .m_araddr(dma_araddr),.m_arlen(dma_arlen),.m_arvalid(dma_arvalid),.m_arready(dma_arready),
 .m_rdata(dma_rdata),.m_rresp(dma_rresp),.m_rlast(dma_rlast),.m_rvalid(dma_rvalid),.m_rready(dma_rready),
 .f_araddr(fq_araddr),.f_arlen(fq_arlen),.f_arsize(fq_arsize),
 .f_arvalid(fq_arvalid),.f_arready(fq_arready),
 .f_rdata(fq_rdata),.f_rresp(fq_rresp),.f_rlast(fq_rlast),
 .f_rvalid(fq_rvalid),.f_rready(fq_rready),
 .fe_vld(fe_vld),.fe_data(fe_fdata),.fe_sof(fe_sof),.fe_eof(fe_eof),.fe_rdy(fe_rdy)
);

axi_render_target #(.FAST_FILL(1),.TILE_BUFFER(0)) u_raster_bridge(
 .e_fill(dma_fill),.e_fill_color(dma_fill_color),
 .clk(user_clk),.reset(soc_reset),
 .e_awaddr(dma_awaddr),.e_awlen(dma_awlen),.e_awvalid(dma_awvalid),.e_awready(dma_awready),
 .e_wdata(dma_wdata),.e_wstrb(dma_wstrb),.e_wlast(dma_wlast),.e_wvalid(dma_wvalid),.e_wready(dma_wready),
 .e_bresp(dma_bresp),.e_bvalid(dma_bvalid),.e_bready(dma_bready),
 .e_araddr(dma_araddr),.e_arlen(dma_arlen),.e_arvalid(dma_arvalid),.e_arready(dma_arready),
 .e_rdata(dma_rdata),.e_rresp(dma_rresp),.e_rlast(dma_rlast),.e_rvalid(dma_rvalid),.e_rready(dma_rready),
 .s_awaddr(rt_awaddr),.s_awlen(rt_awlen),.s_awsize(rt_awsize),.s_awvalid(rt_awvalid),.s_awready(rt_awready),
 .s_wdata(rt_wdata),.s_wstrb(rt_wstrb),.s_wlast(rt_wlast),.s_wvalid(rt_wvalid),.s_wready(rt_wready),
 .s_bresp(rt_bresp),.s_bvalid(rt_bvalid),.s_bready(rt_bready),
 .s_araddr(br_araddr),.s_arlen(br_arlen),.s_arsize(br_arsize),.s_arvalid(br_arvalid),.s_arready(br_arready),
 .s_rdata(br_rdata),.s_rresp(br_rresp),.s_rlast(br_rlast),.s_rvalid(br_rvalid),.s_rready(br_rready)
);

/* Read mux: priority scanout(b) > ring fetch(c) > raster bridge(a); d unused.
   The DDR returns same-ID bursts in acceptance order, so the owner FIFO holds. */
axi_read_mux u_read_mux(
 .clk(user_clk),.reset(soc_reset),
 .a_addr(br_araddr),.a_len(br_arlen),.a_size(br_arsize),.a_valid(br_arvalid),.a_ready(br_arready),
 .a_data(br_rdata),.a_resp(br_rresp),.a_last(br_rlast),.a_rvalid(br_rvalid),.a_rready(br_rready),
 .b_addr(video_araddr),.b_len(video_arlen),.b_size(video_arsize),.b_valid(video_arvalid),.b_ready(video_arready),
 .b_data(video_rdata),.b_resp(video_rresp),.b_last(video_rlast),.b_rvalid(video_rvalid),.b_rready(video_rready),
 .c_addr(fq_araddr),.c_len(fq_arlen),.c_size(fq_arsize),.c_valid(fq_arvalid),.c_ready(fq_arready),
 .c_data(fq_rdata),.c_resp(fq_rresp),.c_last(fq_rlast),.c_rvalid(fq_rvalid),.c_rready(fq_rready),
 .d_addr(32'b0),.d_len(8'd0),.d_size(3'd4),.d_valid(1'b0),.d_ready(),
 .d_data(),.d_resp(),.d_last(),.d_rvalid(),.d_rready(1'b1),
 .m_addr(shared_araddr),.m_len(shared_arlen),.m_size(shared_arsize),.m_valid(shared_arvalid),.m_ready(shared_arready),
 .m_data(shared_rdata),.m_resp(shared_rresp),.m_last(shared_rlast),.m_rvalid(shared_rvalid),.m_rready(shared_rready),
 .dbg(mux_dbg)
);

wire [23:0] video_rgb;
wire video_hs,video_vs,video_de;
// Seven source rows of lookahead absorb the measured ~160 us DDR stalls
// during rRootage stage setup while the CPU and renderer share DDR.
video_scanout #(.LINE_BANKS(8)) u_video(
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
