`timescale 1ns/1ps
/* axi_write_arb -- 两个 128 位写主共享 SoC 唯一的 io_ddrMasters_0 写端口。
 *
 * 背景（2026-09-29）：io_ddrMasters_0 只有一个（ip/soc/soc.v 仅 _0），写通路
 * 原 被 blit 的 axi_bridge_128 独占。FEP2 要把 x/y/flg 结果直接写回 DDR 平面
 * （APB 逐字回读已放弃，见 HANDOFF 五十六），因此需要事务级写仲裁。
 *
 * 规则：
 *  - A（渲染，axi_bridge_128 的 s_*）无条件优先：B 静默时逐线直通、零额外
 *    延迟，渲染时序与本仲裁器不存在前完全一致；A 有一笔事务在途（AW 已收、
 *    B 响应未回）期间绝不切换 —— 一旦切换会把 A 的 W 流掐在半截。
 *  - B（FEP2）只在 A 完全空闲（无在途、无 AW/W 请求）时拿端口，拿到即做完
 *    一整笔事务（AW+W+B）再归还。FEP2 每步 ~1.3k 笔单拍写，渲染的突发之间
 *    有大量空隙，实测带宽占比可忽略；不做防饿死计数器，少占 LE。
 *  - 两个客户端各自同时至多一笔在途（axi_bridge_128 的 FSM 与 FEP2 写 FSM
 *    都保证），所以一个 owner 位即可把 B 响应路由回正确的一方。
 *  - 数据宽度恒 128 位（awsize=4）：SoC 端口不认窄传输（地址固定 16B/拍
 *    递进），字节精度全靠 wstrb —— 与 axi_bridge_128 头部注释同一结论。
 */
module axi_write_arb (
    input  wire         clk,
    input  wire         reset,
    // A = 渲染写主（axi_bridge_128 s_*）
    input  wire [31:0]  a_awaddr,
    input  wire [7:0]   a_awlen,
    input  wire [2:0]   a_awsize,
    input  wire         a_awvalid,
    output wire         a_awready,
    input  wire [127:0] a_wdata,
    input  wire [15:0]  a_wstrb,
    input  wire         a_wlast,
    input  wire         a_wvalid,
    output wire         a_wready,
    output wire [1:0]   a_bresp,
    output wire         a_bvalid,
    input  wire         a_bready,
    // B = FEP2 结果写回
    input  wire [31:0]  b_awaddr,
    input  wire [7:0]   b_awlen,
    input  wire [2:0]   b_awsize,
    input  wire         b_awvalid,
    output wire         b_awready,
    input  wire [127:0] b_wdata,
    input  wire [15:0]  b_wstrb,
    input  wire         b_wlast,
    input  wire         b_wvalid,
    output wire         b_wready,
    output wire [1:0]   b_bresp,
    output wire         b_bvalid,
    input  wire         b_bready,
    // M = SoC ddrMasters_0
    output wire [31:0]  m_awaddr,
    output wire [7:0]   m_awlen,
    output wire [2:0]   m_awsize,
    output wire         m_awvalid,
    input  wire         m_awready,
    output wire [127:0] m_wdata,
    output wire [15:0]  m_wstrb,
    output wire         m_wlast,
    output wire         m_wvalid,
    input  wire         m_wready,
    input  wire [1:0]   m_bresp,
    input  wire         m_bvalid,
    output wire         m_bready
);
    reg owner_b;   /* 在途事务属于 B：AW 已被 M 接受、B 响应尚未回 */
    reg a_owns;    /* 在途事务属于 A（B 响应可能晚于 A 的 W 流结束才回来，
                    * 只看 a_wants 会放进第二笔在途事务，owner 一位不够路由
                    * 两个响应 —— B 必须等 A 的响应也交付完） */

    /* A 想要端口：有 AW 请求或 W 数据在流。W 先于 AW 出现只可能发生在
     * A 自己的 AW 已被接受之后（owner 已锁 A），这里一并覆盖。 */
    wire a_wants   = a_awvalid || a_wvalid;
    wire b_grant   = !owner_b && !a_owns && b_awvalid && !a_wants;  /* 组合授予，仅整事务 */
    wire b_sel     = b_grant || owner_b;                 /* 本拍 M 归 B */

    assign m_awaddr = b_sel ? b_awaddr : a_awaddr;
    assign m_awlen  = b_sel ? b_awlen  : a_awlen;
    assign m_awsize = b_sel ? b_awsize : a_awsize;
    assign m_awvalid= b_sel ? b_awvalid: a_awvalid;
    assign m_wdata  = b_sel ? b_wdata  : a_wdata;
    assign m_wstrb  = b_sel ? b_wstrb  : a_wstrb;
    assign m_wlast  = b_sel ? b_wlast  : a_wlast;
    assign m_wvalid = b_sel ? b_wvalid : a_wvalid;

    assign a_awready = !b_sel && m_awready;
    assign b_awready =  b_grant && m_awready;   /* owner_b 期 b_awvalid 已落 */
    assign a_wready  = !b_sel && m_wready;
    assign b_wready  =  b_sel  && m_wready;

    assign a_bresp   = m_bresp;
    assign b_bresp   = m_bresp;
    assign a_bvalid  = !owner_b && m_bvalid;
    assign b_bvalid  =  owner_b && m_bvalid;
    assign m_bready  =  owner_b ? b_bready : a_bready;

    wire aw_hand = m_awvalid && m_awready;
    wire b_hand  = m_bvalid  && m_bready;
    always @(posedge clk) begin
        if (reset) begin
            owner_b <= 1'b0; a_owns <= 1'b0;
        end else if (aw_hand) begin
            owner_b <= b_sel;                    /* 同拍先记新事务归属 */
            a_owns  <= !b_sel;
        end else if (b_hand) begin
            owner_b <= 1'b0;                     /* 响应交付完才释放 */
            a_owns  <= 1'b0;
        end
    end
endmodule
