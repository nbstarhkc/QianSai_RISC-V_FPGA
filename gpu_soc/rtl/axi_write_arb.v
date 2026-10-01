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
    input  wire [3:0]   m_bid,
    output wire         m_bready,
    output wire [3:0]   m_awid,
    /* 卡死/丢拍探针（2026-10-01，只读观测）：dbg[6:0]={m_awvalid, m_awready,
       a_wants, b_starved, b_awvalid, owner_b, a_owns}；dbg[95:32]=m 侧事件计数
       （W beat / wlast / AW 握手），与 ge_frontend 0x7c/0x54/0x58/0x5c 对账 */
    output wire [95:0]  dbg
);
    reg owner_b;   /* 在途事务属于 B：AW 已被 M 接受、B 响应尚未回 */
    reg a_owns;    /* 在途事务属于 A（B 响应可能晚于 A 的 W 流结束才回来，
                    * 只看 a_wants 会放进第二笔在途事务，owner 一位不够路由
                    * 两个响应 —— B 必须等 A 的响应也交付完） */

    /* A 想要端口：有 AW 请求或 W 数据在流。W 先于 AW 出现只可能发生在
     * A 自己的 AW 已被接受之后（owner 已锁 A），这里一并覆盖。 */
    wire a_wants   = a_awvalid || a_wvalid;
    /* 防饿死（2026-09-30）：A=渲染几乎持续繁忙时，B=GPU 前端永远拿不到写端口
     * （实测：前端的描述符写不出去 → expand 的 done 永不置起 → 固件死等挂起）。
     * 规则仍是"只在 A 的事务边界切换"（!a_owns），但 B 等够 B_STARVE 拍后
     * 在下一个边界强制插一笔，插完 A 继续。B 每笔只有 5 拍，代价可忽略。 */
    reg [5:0] b_wait;
    wire b_starved = b_wait[5];                    /* 约 32 拍未获授权 */
    wire b_grant   = !owner_b && !a_owns && b_awvalid && (!a_wants || b_starved);
    wire b_sel     = b_grant || owner_b;                 /* 本拍 M 归 B */
    always @(posedge clk) begin
        if (reset) b_wait <= 6'd0;
        else if (b_awvalid && !b_grant) b_wait <= b_wait + 6'd1;
        else b_wait <= 6'd0;
    end

    /* W 通道所有权切换保护带（2026-10-01）：SoC 端口内部 AW 管道与 W 管道深度
     * 不同,仲裁器在事务边界切换 b_sel 的同一时刻,合并器可能把切换后第一拍 W
     * 配给切换前那笔 AW（板上实测:元素描述符整体后移一拍 + W 通道永久卡死）。
     * CPU 单主从未暴露此角;保护带只在事务边界插入 4 拍 W 空隙,AXI 合法。
     * 注意门住 ready,否则主控会误以为拍已被接收。 */
    reg b_sel_d;
    reg [2:0] w_guard;
    always @(posedge clk) begin
        if (reset) begin b_sel_d <= 1'b0; w_guard <= 3'd0; end
        else begin
            b_sel_d <= b_sel;
            if (b_sel != b_sel_d) w_guard <= 3'd4;
            else if (w_guard != 3'd0) w_guard <= w_guard - 3'd1;
        end
    end
    wire w_block = (b_sel != b_sel_d) || (w_guard != 3'd0);

    assign m_awaddr = b_sel ? b_awaddr : a_awaddr;
    assign m_awlen  = b_sel ? b_awlen  : a_awlen;
    assign m_awsize = b_sel ? b_awsize : a_awsize;
    assign m_awvalid= b_sel ? b_awvalid: a_awvalid;
    assign m_wdata  = b_sel ? b_wdata  : a_wdata;
    assign m_wstrb  = b_sel ? b_wstrb  : a_wstrb;
    assign m_wlast  = b_sel ? b_wlast  : a_wlast;
    assign m_wvalid = w_block ? 1'b0 : (b_sel ? b_wvalid : a_wvalid);

    assign a_awready = !b_sel && m_awready;
    assign b_awready =  b_grant && m_awready;   /* owner_b 期 b_awvalid 已落 */
    assign a_wready  = !b_sel && m_wready && !w_block;
    assign b_wready  =  b_sel  && m_wready && !w_block;

    /* B 响应完成度核账（2026-10-01）：板上实测 SoC 合并器会在 B 的拍还没发完时
     * 提前回写响应（fe 响应计数 ≥ 已完成突发数），旧逻辑拿到就清 owner_b,把
     * writer 的剩余拍拦腰截断 → 描述符残缺 + W 通道锁死。现按"已收拍数 == AW
     * 承诺拍数"交付 B 的响应；早到响应一律吸收(owner_b 不变,writer 继续发完,
     * 合并器的真实完成响应随后会来)。 */
    wire aw_hand = m_awvalid && m_awready;
    /* ID 路由实测不可用:DDR 控制器对 B 通道回 id=0(忽略 AW id),按 id 认领会
     * 全部失配。回退 owner 制;交叉迟到的响应用两侧超时兜底。 */
    assign m_awid    = 4'd0;
    wire   a_resp    = !owner_b && m_bvalid;
    wire   b_resp    =  owner_b && m_bvalid;
    reg [8:0] b_exp, b_got;
    wire b_complete = (b_got == b_exp);
    always @(posedge clk) begin
        if (reset) begin b_exp <= 9'd0; b_got <= 9'd0; end
        else begin
            if (aw_hand && b_sel) b_exp <= b_exp + {1'b0, m_awlen} + 9'd1;
            else if (m_wvalid && m_wready && b_sel) b_got <= b_got + 9'd1;
        end
    end
    /* 早到响应锁存（2026-10-01 第二版）：板上实测合并器会在 B 的拍发完前回响应
     * （fe 响应计数 > 已完成突发数）。直接吸收会让该事务永远等不到响应（writer
     * 卡死在 W_B）；直接交付又会提前清 owner_b 截断剩余拍。正确做法：锁存早到
     * 响应，等 b_complete（拍全部发出）后再交付，owner_b 保持到 writer 消费。 */
    reg b_pend;
    reg [1:0] b_resp_r;
    always @(posedge clk) begin
        if (reset) begin b_pend <= 1'b0; b_resp_r <= 2'b00; end
        else begin
            if (b_resp && !b_complete && !b_pend) begin
                b_pend <= 1'b1; b_resp_r <= m_bresp;
            end else if (b_pend && b_complete) b_pend <= 1'b0;
        end
    end
    wire   b_deliver_i = (b_resp && b_complete) || (b_pend && b_complete);
    /* 完成后响应超时自释放:拍被从端接收即写入已提交,响应只是回执;
     * 合并器偶发丢响应时,不能让 writer 永远卡在 W_B。 */
    reg [8:0] b_waitresp;
    always @(posedge clk) begin
        if (reset) b_waitresp <= 9'd0;
        else if (owner_b && b_complete && !b_deliver_i) b_waitresp <= b_waitresp + 9'd1;
        else b_waitresp <= 9'd0;
    end
    /* A 侧同样可能被合并器吞响应(核心 busy 挂死、总线全空闲的现场)。
     * 拍全部接收即写入已提交,255 拍无响应则补发一个 OK 响应让引擎继续。
     * A 严格单笔在途(render_target w_busy 串行化),补发不会与真响应重复。 */
    reg [8:0] a_exp, a_got, a_waitresp;
    wire a_complete = (a_got == a_exp);
    always @(posedge clk) begin
        if (reset) begin a_exp <= 9'd0; a_got <= 9'd0; a_waitresp <= 9'd0; end
        else begin
            if (aw_hand && !b_sel) a_exp <= a_exp + {1'b0, m_awlen} + 9'd1;
            else if (m_wvalid && m_wready && !b_sel) a_got <= a_got + 9'd1;
            if (a_owns && a_complete && !a_resp) a_waitresp <= a_waitresp + 9'd1;
            else a_waitresp <= 9'd0;
        end
    end
    /* ── 响应按 AW ID 路由（2026-10-01 第三版）──
     * 板上实锤:A 的写响应会在 owner_b=1 窗口迟到,被 B 的锁存吞掉 → a_owns 卡死;
     * 单 owner 位无法正确路由迟到的交叉响应。A 用 id=1、B 用 id=2,响应各回各家,
     * 与到达时机无关。丢失响应仍由两侧超时补发兜底。 */
    wire a_forced = a_owns && a_complete && (a_waitresp == 9'd255);
    assign a_bvalid  = a_resp || a_forced;
    assign a_bresp   = a_forced ? 2'b00 : m_bresp;
    wire   b_deliver = owner_b && ((b_resp && b_complete) || (b_pend && b_complete) || (b_waitresp == 9'd255));
    assign b_bvalid  =  b_deliver;
    assign b_bresp   = b_pend ? b_resp_r : m_bresp;
    assign m_bready  = (m_bid == 4'd1) ? a_bready : 1'b1;  /* A 期尊重引擎背压;其余恒收 */
    reg [31:0] m_cnt_wbeat, m_cnt_wlast, m_cnt_awh;
    /* 只计 B 侧（owner_b||b_grant）的事务,与前端自身计数同口径对账 */
    wire b_owns = b_sel;
    always @(posedge clk) begin
        if (reset) begin m_cnt_wbeat<=0; m_cnt_wlast<=0; m_cnt_awh<=0; end
        else begin
            if (m_wvalid && m_wready && b_owns) m_cnt_wbeat <= m_cnt_wbeat + 1'b1;
            if (m_wvalid && m_wready && m_wlast && b_owns) m_cnt_wlast <= m_cnt_wlast + 1'b1;
            if (aw_hand && b_owns) m_cnt_awh <= m_cnt_awh + 1'b1;
        end
    end
    assign dbg = {m_cnt_awh, m_cnt_wlast, m_cnt_wbeat,
                  m_awvalid, m_awready, a_wants, b_starved, b_awvalid, owner_b, a_owns};
    always @(posedge clk) begin
        if (reset) begin
            owner_b <= 1'b0; a_owns <= 1'b0;
        end else begin
            /* 各自的响应到达即各自在途标志清零,与到达时机无关 */
            if (a_resp && a_bready) a_owns  <= 1'b0;
            if (b_deliver)          owner_b <= 1'b0;
            if (aw_hand) begin                   /* 同拍新 AW 优先 */
                owner_b <= b_sel;
                a_owns  <= !b_sel;
            end
        end
    end
endmodule
