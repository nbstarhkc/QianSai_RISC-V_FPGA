`timescale 1ns/1ps
/* FEP2 -- foe mover, AXI-fed record planes (kills the APB upload tax).
 *
 * FEP1 的教训：搬移核心 1 记录 2-3 拍，但 APB 单字门每步 ~14000 次往返 ——
 * 核心比门快 1000×。FEP2 的数据面 = DDR 平面表（SoA）经 AXI 读客户端装载。
 *
 * AXI 读口径（与 blit_queue 命令取指同款，2026-09-28 实测确认）：
 *   arsize=3'd4（16 字节/拍），arlen=0 → 一拍返回 16 字节 = 4 条记录的同一平面。
 *   **绝不用 4 字节窄读**：128 位数据总线上窄读的数据落在 addr[3:2] 对应 lane，
 *   低 32 位取数会在 3/4 的记录上拿到垃圾（首版 bug：全池被误判 oob 清空）。
 *
 * **装载必须在 R 拍采样（2026-09-29，真正的历史根因）**：axi_read_mux 是
 *   分离事务仲裁器 —— d_ready 只是 AR 握手，数据在若干拍后才经 d_rvalid
 *   回来。旧版在 d_take（AR 握手拍）采样 d_data，采到的是共享 R 总线上
 *   任意在途的拍（别的平面/扫描 Out 的数据）——五十六"回读字段/库/游标
 *   三重映射不稳定"（s2 忽而是 x 忽而是 y）的真凶就是它，而非映射层。
 *   现按到达序门控消费 R 拍；AR 握手只推进下一笔请求。
 *
 * **读突发必须 arlen=4（5 拍，与 blit_queue 取指同款）**：单拍读（arlen=0）
 *   的 R 拍只有首字有效、高 3 字回零（2026-09-29 板上实测：自检记录 0 全对、
 *   记录 1-3 读回 0 且写回把 CPU 预写的 1010/1020/1030 覆盖成 0 —— 读侧截断
 *   实锤）。awlen=0 的单拍**写**没有问题（写回 16B 全落）。故每平面读 80B
 *   只用第 0 拍，后 4 拍丢弃（无害预取，读带宽仍可忽略）。
 *
 * 结果写回（2026-09-29，取代 APB 回读窗口）：每组 4 条记录处理完即发 3 笔
 *   16B 单拍 AXI 写 —— x 平面 {x3..x0}、y 平面 {y3..y0}、flg 平面 {f3..f0}。
 *   CPU 直接读自己的平面表，字段/库/游标三重映射整类消失（HANDOFF 五十六）。
 *   写端口经 axi_write_arb 与渲染写主共享 io_ddrMasters_0；busy 落下前所有
 *   写的 B 响应都已收到（逐笔等 B），CPU 在 busy=0 后 sync_cache 即可直读。
 *   SoC 端口不认窄传输，写必须 16B 对齐全拍 + wstrb=16'hffff —— 平面表基址
 *   须 16B 对齐（固件 rr_arena_alloc(…,64) 保证）。
 *
 * 平面表布局（字节偏移，均相对 tbl_base）：
 *   +0x0000 x[256]（hw 写回本步新 x）   +0x1000 y[256]（hw 写回本步新 y）
 *   +0x2000 mx[256]（CPU 喂，本步不变） +0x3000 my[256]（CPU 喂）
 *   +0x4000 flg[256]（hw 写回：bit0=valid bit1=xrev bit2=hw_hit）
 *   px/py 不进平面：= 旧 x/y，固件在覆盖 fe->x/y 前从 Foe 结构体取
 *   （fe->px=fe->x; fe->py=fe->y —— 与软件臂 foe_move_all 的 move 段逐位同语义）。
 *   每页 256 条记录；池 1024 → CPU 分 4 页，逐页设 tbl_base 后 start。
 *
 * 步进语义（与 FEP1/软件逐位一致）：
 *   x,y += mx,my（xReverse 已由 CPU 施加在 mx 上）；
 *   valid 按**旧位置**越界清除（同软件 fe->px/fe->py 口径）；
 *   hw_hit 置位（|new-ship| < hit_w 双轴）——硬件从不在命中时移除，
 *   软件仍跑 player_foe_hit（IKA 吸收/GW 反射/swept+摧毁）。
 *
 * APB 页（顶层 0x07）：
 *   0x00 "FEP2"  0x04 ctrl.start  0x08 ship_x  0x0c ship_y  0x10 hit_w
 *   0x14 bound_x 0x18 bound_y     0x1c nrec(1..256)
 *   0x20 tbl_base（页内 x 平面字节地址）
 *   0x24 status {busy, 5'b0, hit_cnt8, 9'b0, ~busy}
 *   （0x24/0x2c/0x30/0x34 的固定窗口回读与旧游标寄存器已随 AXI 写回删除）
 */
module foe_pipe_axi (
    input  wire        clk,
    input  wire        reset,
    input  wire [7:0]  paddr,
    input  wire        psel,
    input  wire        penable,
    input  wire        pwrite,
    input  wire [31:0] pwdata,
    output reg  [31:0] prdata,
    output reg         pready,
    output reg         pslverr,
    /* AXI 读客户端：平面装载（axi_read_mux 客户端 'd'） */
    output reg  [31:0] d_addr,
    output reg  [7:0]  d_len,
    output reg  [2:0]  d_size,
    output reg         d_valid,
    input  wire        d_ready,
    input  wire [127:0] d_data,
    input  wire [1:0]  d_resp,
    input  wire        d_rvalid,
    input  wire        d_last,
    output wire        d_rready,
    /* AXI 写客户端：结果写回（axi_write_arb 客户端 B） */
    output wire [31:0]  w_awaddr,
    output wire         w_awvalid,
    input  wire         w_awready,
    output wire [127:0] w_wdata,
    output wire         w_wvalid,
    input  wire         w_wready,
    input  wire [1:0]   w_bresp,
    input  wire         w_bvalid,
    output wire         w_bready
);
    localparam [31:0] SIGNATURE = 32'h46455032; /* FEP2 */
    localparam GRP = 4;             /* 每组 4 条记录（16 字节一拍） */
    localparam [2:0] SZ16 = 3'd4;   /* 16 字节/拍 */

    wire wr = psel && penable && pwrite;

    reg [31:0] ship_x, ship_y, hit_w, bound_x, bound_y;
    reg [31:0] tbl_base;
    reg [9:0]  nrec;
    reg        busy;
    reg [7:0]  hit_count8;

    /* 装载缓冲：5 平面 × 4 记录 */
    reg [31:0] lb_x[0:GRP-1], lb_y[0:GRP-1], lb_mx[0:GRP-1], lb_my[0:GRP-1], lb_flg[0:GRP-1];
    /* 结果缓冲：一组 4 条的写回数据（取代原 3 库 BRAM —— 写回后 CPU 读平面） */
    reg [31:0] wx[0:GRP-1], wy[0:GRP-1], wf[0:GRP-1];

    reg [2:0]  lp;        /* 装载平面 0..4 */
    reg [1:0]  ri;        /* 处理中的组内记录 */
    reg [5:0]  gidx;      /* 组号 */
    reg [9:0]  f_done;
    localparam F_IDLE=3'd0, F_RCV=3'd1, F_PROC=3'd2, F_WR=3'd3;
    reg [2:0]  f_st;

    /* 写子状态：WI=发 AW+W  WW=等两通道收讫  WB=等 B 响应 */
    localparam WI=2'd0, WW=2'd1, WB=2'd2;
    reg [1:0]  w_st;
    reg [1:0]  wsel;      /* 0=x 1=y 2=flg */
    reg        w_aw_p, w_w_p;

    /* 装载：AR 侧发请求（d_take=AR 握手），R 侧按到达序消费数据拍。
     * 每笔突发 5 拍（arlen=4，见头部注释）：只用第 0 拍的 16B，其余丢弃。
     * 2026-09-29：单笔在途（blit 同款）——上一突发收完才发下一笔 AR。 */
    reg [2:0]  rpl;       /* 正在接收的平面 0..4（跟随响应流） */
    reg [2:0]  rbeat;     /* 突发内拍号 */
    wire d_take = d_valid && d_ready;             /* AR 握手 */
    wire r_take = d_rvalid && d_rready;           /* R 数据拍（d_rready 恒 1） */

    /* ---- 本步计算（对 lb_* 与配置寄存器纯组合，F_PROC 逐记录存入结果缓冲） */
    wire signed [31:0] nx = $signed(lb_x[ri]) + $signed(lb_mx[ri]);
    wire signed [31:0] ny = $signed(lb_y[ri]) + $signed(lb_my[ri]);
    wire valid = lb_flg[ri][0];
    wire oob = ($signed(lb_x[ri]) < -$signed(bound_x)) || ($signed(lb_x[ri]) >= $signed(bound_x)) ||
               ($signed(lb_y[ri]) < -$signed(bound_y)) || ($signed(lb_y[ri]) >= $signed(bound_y));
    wire signed [31:0] adx = nx - $signed(ship_x);
    wire signed [31:0] ady = ny - $signed(ship_y);
    wire hit = ((adx[31] ? -adx : adx) < $signed(hit_w)) &&
               ((ady[31] ? -ady : ady) < $signed(hit_w));
    wire [31:0] wb_flg = (!valid) ? {lb_flg[ri][31:3], 1'b0, lb_flg[ri][1:0]} :
                         (oob)    ? {lb_flg[ri][31:3], 1'b0, lb_flg[ri][1], 1'b0} :
                         (hit)    ? {lb_flg[ri][31:3], 1'b1, lb_flg[ri][1:0]} :
                                    {lb_flg[ri][31:3], 1'b0, lb_flg[ri][1:0]};

    /* ---- 写回地址/数据（组合）：平面偏移 x=0x0000 y=0x1000 flg=0x4000。
     * 单拍写：awlen=0、wlast=1、wstrb 全 1；低 4 位地址必须为 0（16B 对齐）。 */
    wire [31:0] w_off = (wsel == 2'd0) ? 32'h0000_0000 :
                        (wsel == 2'd1) ? 32'h0000_1000 : 32'h0000_4000;
    assign w_awaddr = tbl_base + w_off + {22'b0, gidx, 4'b0000};
    assign w_wdata  = (wsel == 2'd0) ? {wx[3], wx[2], wx[1], wx[0]} :
                      (wsel == 2'd1) ? {wy[3], wy[2], wy[1], wy[0]} :
                                       {wf[3], wf[2], wf[1], wf[0]};
    assign w_awvalid = w_aw_p;
    assign w_wvalid  = w_w_p;
    assign w_bready  = 1'b1;

    task req_group(input [2:0] pl, input [5:0] g);
        begin
            d_addr  <= tbl_base + ({29'b0, pl} << 12) + {24'b0, g, 4'b0000};
            d_len   <= 8'd0;   /* 单拍整 16B（4 条记录） */
            d_size  <= SZ16;
            d_valid <= 1'b1;
        end
    endtask

    wire aw_acc  = w_aw_p && w_awready;
    wire w_acc   = w_w_p  && w_wready;
    wire aw_done = !w_aw_p || aw_acc;
    wire w_done  = !w_w_p || w_acc;

    always @(posedge clk) begin
        if (reset) begin
            f_st <= F_IDLE; busy <= 0; f_done <= 0; gidx <= 0; lp <= 0; ri <= 0;
            d_valid <= 0; d_addr <= 0; d_len <= 0; d_size <= SZ16;
            hit_count8 <= 0;
            w_st <= WI; wsel <= 0; w_aw_p <= 0; w_w_p <= 0;
            rpl <= 0; rbeat <= 0;
            ship_x <= 0; ship_y <= 0; hit_w <= 32'd8000;
            bound_x <= 32'd40960; bound_y <= 32'd61440;
            nrec <= 10'd256; tbl_base <= 0;
            pready <= 1; pslverr <= 0;
        end else begin
            pready <= 1'b1;
            pslverr <= 1'b0;

            /* R 数据拍：突发按 AR 受理序回流，拍内 0..4；只用每突发第 0 拍。
             * 只在 F_RCV 计数 —— 其余状态不应有本客户端的响应在途。 */
            if (r_take && f_st == F_RCV) begin
                if (rbeat == 3'd0) begin
                    /* 单拍整 16B：lane 0..3 = 记录 0..3 */
                    case (rpl)
                        3'd0: begin lb_x[0]<=d_data[31:0];  lb_x[1]<=d_data[63:32];
                                    lb_x[2]<=d_data[95:64]; lb_x[3]<=d_data[127:96]; end
                        3'd1: begin lb_y[0]<=d_data[31:0];  lb_y[1]<=d_data[63:32];
                                    lb_y[2]<=d_data[95:64]; lb_y[3]<=d_data[127:96]; end
                        3'd2: begin lb_mx[0]<=d_data[31:0]; lb_mx[1]<=d_data[63:32];
                                    lb_mx[2]<=d_data[95:64]; lb_mx[3]<=d_data[127:96]; end
                        3'd3: begin lb_my[0]<=d_data[31:0]; lb_my[1]<=d_data[63:32];
                                    lb_my[2]<=d_data[95:64]; lb_my[3]<=d_data[127:96]; end
                        default: begin lb_flg[0]<=d_data[31:0];  lb_flg[1]<=d_data[63:32];
                                    lb_flg[2]<=d_data[95:64]; lb_flg[3]<=d_data[127:96]; end
                    endcase
                end
                if (rbeat == 3'd0) begin
                    if (rpl == 3'd4) begin
                        ri <= 2'd0;             /* F_PROC 从记录 0 开始 */
                        f_st <= F_PROC;         /* 5 平面齐，进入处理 */
                    end else begin
                        rpl <= rpl + 3'd1;
                        req_group(rpl + 3'd1, gidx);   /* 单笔在途：收完再发 */
                    end
                    rbeat <= 3'd0;
                end else rbeat <= rbeat + 3'd1;
            end

            /* 写通道握手与主 FSM 并行推进（AW/W 各自等到收讫，再一起等 B） */
            case (w_st)
                WW: if (aw_done && w_done) w_st <= WB;
                WB: if (w_bvalid) w_st <= WI;
                default: ;
            endcase

            case (f_st)
                F_IDLE: if (busy) begin
                    if (f_done >= nrec) busy <= 1'b0;
                    else begin
                        gidx <= 0; lp <= 0; rpl <= 0; rbeat <= 0;
                        req_group(3'd0, 6'd0);
                        f_st <= F_RCV;
                    end
                end
                F_RCV: if (d_take) d_valid <= 1'b0;   /* AR 受理，等本笔突发收完 */
                F_PROC: begin
                    wx[ri] <= nx; wy[ri] <= ny; wf[ri] <= wb_flg;
                    if (hit && valid) hit_count8 <= hit_count8 + 1'b1;
                    if (ri == GRP-1) begin
                        wsel <= 2'd0;
                        f_st <= F_WR;      /* w_st 已是 WI，下一拍发第一笔 */
                    end else ri <= ri + 1'b1;
                end
                F_WR: if (w_st == WB && w_bvalid) begin
                    if (wsel == 2'd2) begin
                        f_done <= f_done + GRP;
                        if ((f_done + GRP) >= nrec) begin
                            busy <= 1'b0;
                            f_st <= F_IDLE;
                        end else begin
                            gidx <= gidx + 1'b1;
                            lp <= 0; rpl <= 0; rbeat <= 0;
                            req_group(3'd0, gidx + 1'b1);
                            f_st <= F_RCV;
                        end
                    end else begin
                        wsel <= wsel + 2'd1;   /* w_st 已回 WI，下一拍发下一笔 */
                    end
                end
                default: f_st <= F_IDLE;
            endcase

            /* 发写（F_WR 且写子状态空闲）：AW+W 同拍举起，握手后各自落下 */
            if (f_st == F_WR && w_st == WI) begin
                w_aw_p <= 1'b1;
                w_w_p  <= 1'b1;
                w_st   <= WW;
            end else begin
                if (aw_acc) w_aw_p <= 1'b0;
                if (w_acc)  w_w_p  <= 1'b0;
            end

            if (wr) begin
                case (paddr)
                    8'h00: ;
                    8'h04: if (!busy && pwdata[0]) begin
                        busy <= 1'b1; f_done <= 0; gidx <= 0; lp <= 0;
                        f_st <= F_IDLE; hit_count8 <= 0;
                    end
                    8'h08: ship_x  <= pwdata;
                    8'h0c: ship_y  <= pwdata;
                    8'h10: hit_w   <= pwdata;
                    8'h14: bound_x <= pwdata;
                    8'h18: bound_y <= pwdata;
                    8'h1c: nrec    <= pwdata[9:0];
                    8'h20: tbl_base <= pwdata;
                    default: ;
                endcase
            end
        end
    end

    assign d_rready = 1'b1;

    always @* begin
        prdata = 32'b0;
        case (paddr)
            8'h00: prdata = SIGNATURE;
            8'h04: prdata = {31'b0, busy};
            8'h20: prdata = {busy, 5'b0, hit_count8, 9'b0, ~busy};
            default: prdata = 32'b0;
        endcase
    end
endmodule
