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
   input                              usb_clk48,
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
   input  [3:0]                       key_i,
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
   output                             system_spi_0_io_data_1_OE,

   // 应用中心/多镜像：器件配置控制器（Remote Update）接口。
   // cfg_CBSEL = 要加载的 Flash 镜像号（0..3），cfg_CONFIG 拉高即触发器件
   // 自我重配置，cfg_ENA 恒 1，cfg_ERROR 是配置控制器的状态（低有效）。
   // 这四个名字必须与 riscv_hdmi.peri.xml 里 CONFIG_CTRL0 的绑定一致。
   output wire [1:0]                  cfg_CBSEL,
   output wire                        cfg_CONFIG,
   output wire                        cfg_ENA,
   input  wire                        cfg_ERROR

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
wire [31:0] dma_awaddr;
wire [7:0] dma_awlen;
wire dma_awvalid;
wire dma_awready;
wire [31:0] dma_wdata;
wire [3:0] dma_wstrb;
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
wire [31:0] dma_rdata;
wire [1:0] dma_rresp;
wire dma_rlast;
wire dma_rvalid;
wire dma_rready;
wire [3:0] gpio_inputs = key_i;
wire [31:0] shared_araddr, shared_rdata, video_araddr, video_rdata;
wire [7:0] shared_arlen, video_arlen;
wire shared_arvalid, shared_arready, shared_rvalid, shared_rready, shared_rlast;
wire video_arvalid, video_arready, video_rvalid, video_rready, video_rlast;
wire [1:0] shared_rresp, video_rresp;
wire [31:0] blit_prdata, video_prdata;
wire blit_error, video_error;
wire video_select=apb_paddr[15:8]==8'h01;
wire usb_select=apb_paddr[15:8]==8'h02;
wire [31:0] usb_prdata;
wire usb_pready, usb_error, usb_oe;
assign apb_prdata=usb_select ? usb_prdata : video_select ? video_prdata : blit_prdata;
assign apb_pslverror=usb_select ? usb_error : video_select ? video_error : blit_error;
assign apb_pready=usb_select ? usb_pready : 1'b1;
assign usb_dp_oe=usb_oe;
assign usb_dm_oe=usb_oe;
usb_gamepad_host usb_host (
 .pclk(core_clk),.uclk(usb_clk48),.reset(soc_reset),.locked(usb_locked),
 .paddr(apb_paddr[7:0]),.psel(apb_psel && usb_select),.penable(apb_penable),
 .pwrite(apb_pwrite),.pwdata(apb_pwdata),.prdata(usb_prdata),
 .pready(usb_pready),.pslverror(usb_error),.dp_in(usb_dp_in),.dm_in(usb_dm_in),
 .dp_out(usb_dp_out),.dm_out(usb_dm_out),.oe(usb_oe)
);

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
    .io_ddrMasters_0_aw_payload_size(3'd2),
    .io_ddrMasters_0_aw_payload_region(4'b0),
    .io_ddrMasters_0_aw_payload_id(4'b0),
    .io_ddrMasters_0_ar_payload_prot(3'b0),
    .io_ddrMasters_0_ar_payload_qos(4'b0),
    .io_ddrMasters_0_ar_payload_cache(4'b0),
    .io_ddrMasters_0_ar_payload_lock(1'b0),
    .io_ddrMasters_0_ar_payload_burst(2'b01),
    .io_ddrMasters_0_ar_payload_size(3'd2),
    .io_ddrMasters_0_ar_payload_region(4'b0),
    .io_ddrMasters_0_ar_payload_id(4'b0),
    .io_ddrMasters_0_aw_payload_addr(dma_awaddr),
    .io_ddrMasters_0_aw_payload_len(dma_awlen),
    .io_ddrMasters_0_aw_valid(dma_awvalid),
    .io_ddrMasters_0_aw_ready(dma_awready),
    .io_ddrMasters_0_w_payload_data(dma_wdata),
    .io_ddrMasters_0_w_payload_strb(dma_wstrb),
    .io_ddrMasters_0_w_payload_last(dma_wlast),
    .io_ddrMasters_0_w_valid(dma_wvalid),
    .io_ddrMasters_0_w_ready(dma_wready),
    .io_ddrMasters_0_b_payload_resp(dma_bresp),
    .io_ddrMasters_0_b_valid(dma_bvalid),
    .io_ddrMasters_0_b_ready(dma_bready),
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


blit_dma_v2 u_blit_dma(
    .clk(user_clk), .reset(soc_reset), .ddr_ready(cal_done), .irq(dma_irq),
    .paddr(apb_paddr), .psel(apb_psel && !video_select && !usb_select), .penable(apb_penable), .pwrite(apb_pwrite),
    .pwdata(apb_pwdata), .prdata(blit_prdata), .pready(), .pslverror(blit_error),
    // 应用中心：镜像选择/重配置触发（寄存器 0xb4）接到配置控制器
    .o_boot_cbsel(cfg_CBSEL), .o_boot_config(cfg_CONFIG), .i_cfg_error_n(cfg_ERROR),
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
    .m_rready(dma_rready)
);    

//***************************************************************************


//***************************************************************************

axi_read_mux u_read_mux(
 .clk(user_clk),.reset(soc_reset),
 .a_addr(dma_araddr),.a_len(dma_arlen),.a_valid(dma_arvalid),.a_ready(dma_arready),
 .a_data(dma_rdata),.a_resp(dma_rresp),.a_last(dma_rlast),.a_rvalid(dma_rvalid),.a_rready(dma_rready),
 .b_addr(video_araddr),.b_len(video_arlen),.b_valid(video_arvalid),.b_ready(video_arready),
 .b_data(video_rdata),.b_resp(video_rresp),.b_last(video_rlast),.b_rvalid(video_rvalid),.b_rready(video_rready),
 .m_addr(shared_araddr),.m_len(shared_arlen),.m_valid(shared_arvalid),.m_ready(shared_arready),
 .m_data(shared_rdata),.m_resp(shared_rresp),.m_last(shared_rlast),.m_rvalid(shared_rvalid),.m_rready(shared_rready)
);
wire [23:0] video_rgb;
wire video_hs,video_vs,video_de;
video_scanout u_video(
 .clk(user_clk),.reset(soc_reset),.ddr_ready(cal_done),
 .render_aw_fire(dma_awvalid && dma_awready),.render_awaddr(dma_awaddr),.render_awlen(dma_awlen),
 .pixel_clk(hdmi_tx_slow_clk),.video_locked(hdmi_tx_locked),
 .paddr(apb_paddr[7:0]),.psel(apb_psel && video_select),.penable(apb_penable),.pwrite(apb_pwrite),
 .pwdata(apb_pwdata),.prdata(video_prdata),.pslverror(video_error),
 .araddr(video_araddr),.arlen(video_arlen),.arvalid(video_arvalid),.arready(video_arready),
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
