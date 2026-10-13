`timescale 1ns/1ps
/* QSC1 — 弹幕执行器（第二期，最小可验证版）
 *
 * 目标（HANDOFF (三十五)）：把弹幕脚本的**顺序执行**从 CPU 搬到 FPGA。
 * CPU 只负责：写指令流、每步给一个 turn、从 FIFO 读"建弹描述"并建弹。
 *
 * APB 页 0x06：
 *   0x00 r  "QSC1" 签名 = 0x31435351（探测用）
 *   0x04 w  命令：bit0=STEP（执行到本步应停），bit1=RESET（pc=0/actturn=0）
 *   0x08 w  流写地址（word 索引）
 *   0x0c w  流写数据（写入后地址自动 +1）
 *   0x10 rw ctx_pc
 *   0x14 rw ctx_actturn（有符号）
 *   0x18 w  cur_turn（本步的逻辑时刻，CPU 提供）
 *   0x1c r  状态：bit0 busy, bit1 fifo_empty, bit2 halted
 *   0x20 r  FIFO 弹出：{entry[15:0], dir[15:0]}（弹出后计数 -1）
 *   0x24 r  FIFO 顶：{spd[15:0], 16'b0}（不弹出；与 0x20 配对读）
 *   0x28 r  FIFO 计数
 *
 * 指令字（32-bit 定长，一条一 word）——最小版只支持常量参数：
 *   0x00 END        上下文结束 → halted=1
 *   0x01 WAIT  n     [31:16] = n（步数）：actturn += n；若 actturn > cur_turn 停本步
 *   0x02 FIRE  [7:0]=op, [15:8]=fire_node 低 8 位, [31:16]=fire_node 高 16 位
 *              → 推 FIFO {fire_node, 0}：**通知 CPU 发射**，由 CPU 调
 *              bml_run_fire 求值 dir/spd（瞄准/相对/序列型需运行期状态）
 *              并建弹 —— 这就是"硬件执行指令流、CPU 只做求值+建弹"的分工。
 *              注意：op 必须在最低字节 —— 首版把参数 OR 进低 8 位覆盖了 op
 *              → 指令变未知 → default 分支只前进 pc（pc 前进但无 fire）。
 *   0x03 HALT       同上 END
 *
 * 说明：WAIT 的 actturn 语义与 CPU 版 QSCR v3.0 一致（累积时间轴 + 本步停止），
 * 保证两臂执行序列可比对。
 */
module qscript (
    input  wire        clk,
    input  wire        reset,
    /* APB（配置：流 RAM 写入 / 状态查询） */
    input  wire [7:0]  paddr,
    input  wire        psel,
    input  wire        penable,
    input  wire        pwrite,
    input  wire [31:0] pwdata,
    output reg  [31:0] prdata,
    output reg         pready,
    output reg         pslverr,
    /* CFU（执行：每弹每步一次调用，~6 周期；APB 每步要 4×82 周期，会抵消收益） */
    input  wire        cmd_valid,
    output wire        cmd_ready,
    input  wire [9:0]  function_id,
    input  wire [31:0] inputs_0,
    input  wire [31:0] inputs_1,
    output reg         rsp_valid,
    input  wire        rsp_ready,
    output reg  [31:0] outputs_0
);
    /* CFU 操作（funct3 段 8..11，与 SPC1(0-3)/QMC1(4-7) 错开）：
     *   8 STEP  inputs_0 = {actturn[31:16], pc[15:0]}  → 执行一步
     *           outputs_0 = {op[15:0], node[15:0]}（事件；op=0 表示本步无事件）
     *   9 WRS   inputs_0 = 流写地址, inputs_1 = 数据（配置流 RAM）
     *   10 SIG  outputs_0 = "QSC1" 签名
     *   11 STS  outputs_0 = 状态（busy/fifo/halted） */
    /* funct3 段已满（SPC1 0-3 / QMC1 4-7）→ QSC1 用 funct3=4 + funct7 8..11 */
    wire [6:0] cf_f7 = function_id[9:3];
    wire       cf_to_me = (function_id[2:0] >= 3'd4) && (cf_f7 >= 7'd8);
    reg        cfu_pend;
    reg [31:0] cfu_result;
    assign cmd_ready = !cfu_pend && !rsp_valid;
    localparam [31:0] SIGNATURE = 32'h31435351;   /* "QSC1" */
    localparam [7:0]  W_END = 8'h00, W_WAIT = 8'h01, W_FIRE = 8'h02, W_HALT = 8'h03;
    localparam [7:0]  W_REPEAT = 8'h04, W_LOOPEND = 8'h05;
    /* v3：changeDir/changeSpeed/accel —— 与 FIRE 同构：只输出**节点索引**事件，
     * 由 CPU 调 bml_run_change_* 求值（需要运行期状态）。ramp 的每步插值
     * 仍由 CPU 的 bml_changes 做 —— 硬件负责"翻译菜谱"（遍历+分派+计时）。 */
    localparam [7:0]  W_CHANGEDIR = 8'h06, W_CHANGESPD = 8'h07, W_ACCEL = 8'h08;
    /* v3.1：非常量 WAIT —— 硬件推 {op,fidx} 事件后停本步；CPU 求值 n 后
     * **直接读改写 0x14(actturn)**，再 STEP 继续。硬件无需新状态。 */
    localparam [7:0]  W_WAITEVAL = 8'h09;
    /* v3.2：非常量 repeat 次数 —— 推 {op,fidx} 事件后停；CPU 求值 n 后写
     * 0x30(cnt)/0x34(pc)/0x38(压栈) 直接预置循环栈，再 STEP 继续。 */
    localparam [7:0]  W_REPEATEVAL = 8'h0A;
    localparam [1:0]  LOOP_MAX = 2'd2;   /* 循环栈深度（静态分析最大嵌套 2） */

    wire wr = psel && penable && pwrite;

    /* ---- 指令流 RAM：64 word（分布式 RAM，不占 BRAM）。
     * 注意：必须用 ramstyle 属性且读写分离到不同 always 块 —— 同块读写会被
     * Efinity 推断成 2048 个触发器（首版 256×32 = 8192 FF，map 直接 FAIL）。 */
    /* 流 RAM 64 word（分布式 RAM / 触发器）。
     * **不能扩容到 1024**：异步读（组合读）无法推断成 BRAM → 综合成 3.2 万
     * 触发器 → pnr 报 "Not enough physical locations: usage=142117 > 60800"。
     * 若将来要扩容，必须改**同步读**（取指晚一拍，状态机加 FETCH 级）+ 用
     * Efinity RAM IP。当前用"按需重载"（同程序连续弹只重载一次）。 */
    reg [31:0] stream [0:31];   /* 32 word：资源紧张（超 1.7%），压缩到刚好容纳 */
    reg [4:0]  wr_addr;
    reg [4:0]  stream_base;      /* 0x40：基址（当前固定 0） */
    reg [31:0] rd_word;

    /* ---- 上下文 ---- */
    reg [15:0] ctx_pc;
    reg signed [31:0] ctx_actturn;
    reg signed [31:0] cur_turn;

    /* ---- 输出 FIFO：8 深 × 64-bit，**显式寄存器**（不是数组）----
     * 数组 + 双索引（写 fifo_wr / 读 fifo_rd）+ 组合读会被 Efinity 推断成
     * RAM，写入不生效 —— 实测 FIRE 指令执行了（pc 前进）但 FIFO 计数恒 0。
     * 显式寄存器 + 组合 mux 是唯一稳妥写法。 */
    reg [31:0] fq0, fq1, fq2, fq3;   /* 4 深 × 32 位（事件只带 op+node，不需 64 位） */
    reg [2:0]  fifo_wr, fifo_rd;
    wire [2:0] fifo_cnt = fifo_wr - fifo_rd;
    wire       fifo_empty = (fifo_wr == fifo_rd);
    reg  [31:0] fifo_top;
    always @* begin
        case (fifo_rd[1:0])
            2'd0: fifo_top = fq0;
            2'd1: fifo_top = fq1;
            2'd2: fifo_top = fq2;
            default: fifo_top = fq3;
        endcase
    end

    reg        busy, halted;
    reg [31:0] rd_latch_hi;   /* 0x24 读的配对数据 */
    reg        rd_prev;
    reg [15:0] fire_cnt;   /* FIRE 执行次数（诊断，0x2c） */
    /* 循环栈（2 层，**显式寄存器**）：数组会被推断成 RAM（组合读不生效，
     * 见 FIFO 的同类教训）。 */
    reg [15:0] loop_cnt0, loop_cnt1;
    reg [15:0] loop_pc0,  loop_pc1;
    reg [1:0]  loop_top;
    reg [15:0] loop_cpu_cnt, loop_cpu_pc;   /* CPU 预置循环栈用 */

    wire [4:0] rd_index = stream_base + ctx_pc[4:0];
    always @* rd_word = stream[rd_index];       /* 分布式 RAM 异步读 */
    wire [31:0] cur_word = rd_word;
    wire [7:0]  cur_op   = cur_word[7:0];

    always @(posedge clk) begin
        if (reset) begin
            wr_addr <= 5'd0; stream_base <= 5'd0; ctx_pc <= 16'd0; ctx_actturn <= 32'sd0; cur_turn <= 32'sd0;
            rd_prev <= 1'b0; fire_cnt <= 16'd0; loop_top <= 2'd0;
            fifo_wr <= 3'd0; fifo_rd <= 3'd0; busy <= 1'b0; halted <= 1'b0;
            pready <= 1'b1; pslverr <= 1'b0;
            cfu_pend <= 1'b0; cfu_result <= 32'b0; rsp_valid <= 1'b0; outputs_0 <= 32'b0;
            /* 注意：prdata 只由下方组合块驱动 —— 时序块再驱动一次会报
             * VDB-1000 "constantly driven from multiple places"（首版 map FAIL 的原因）。 */
        end else begin
            pready <= 1'b1;
            pslverr <= 1'b0;

            /* ---- APB 写 ---- */
            if (wr) begin
                case (paddr)
                    8'h04: begin
                        if (pwdata[1]) begin          /* RESET */
                            ctx_pc <= 16'd0; ctx_actturn <= 32'sd0; halted <= 1'b0;
                            fifo_wr <= 3'd0; fifo_rd <= 3'd0; busy <= 1'b0;
                        end else if (pwdata[0]) begin  /* STEP */
                            busy <= 1'b1;
                        end
                    end
                    8'h08: wr_addr <= pwdata[4:0];
                    8'h0c: begin
                        stream[wr_addr] <= pwdata;
                        wr_addr <= wr_addr + 5'd1;
                    end
                    8'h40: stream_base <= pwdata[4:0];
                    8'h10: ctx_pc <= pwdata[15:0];
                    8'h14: ctx_actturn <= pwdata;
                    8'h18: cur_turn <= pwdata;
                    8'h30: loop_cpu_cnt <= pwdata[15:0];
                    8'h34: loop_cpu_pc  <= pwdata[15:0];
                    8'h38: begin          /* 压栈（CPU 预置循环次数后调用） */
                        if (loop_top == 2'd0) begin
                            loop_cnt0 <= loop_cpu_cnt; loop_pc0 <= loop_cpu_pc;
                        end else begin
                            loop_cnt1 <= loop_cpu_cnt; loop_pc1 <= loop_cpu_pc;
                        end
                        if (loop_top < LOOP_MAX) loop_top <= loop_top + 2'd1;
                    end
                    default: ;
                endcase
            end

            /* ---- CFU：配置 + 单步执行 ---- */
            if (cmd_valid && cmd_ready && cf_to_me) begin
                case (cf_f7 - 7'd8)
                    3'd0: begin     /* f7=8 STEP：inputs_0 = {actturn[31:16], pc[15:0]} */
                        ctx_pc      <= inputs_0[15:0];
                        ctx_actturn <= $signed({{16{inputs_0[31]}}, inputs_0[31:16]});
                        cur_turn    <= $signed({{16{inputs_0[31]}}, inputs_0[31:16]});
                        busy        <= 1'b1;
                        cfu_result  <= 32'b0;
                        cfu_pend    <= 1'b1;
                    end
                    3'd1: begin     /* f7=9 WRS：写流 RAM */
                        stream[inputs_0[4:0]] <= inputs_1;
                        cfu_result <= 32'b0;
                        cfu_pend   <= 1'b1;
                    end
                    3'd2: begin     /* f7=10 SIG */
                        cfu_result <= SIGNATURE;
                        cfu_pend   <= 1'b1;
                    end
                    default: begin  /* STS */
                        cfu_result <= {29'b0, halted, fifo_empty, busy};
                        cfu_pend   <= 1'b1;
                    end
                endcase
            end
            /* CFU 响应：数据先于 valid 一拍（SPC1 协议） */
            if (cfu_pend) begin
                outputs_0 <= (cf_f7 == 7'd8) ? {8'b0, cur_op, cur_word[31:16]}
                                             : cfu_result;
                rsp_valid <= 1'b1;
                cfu_pend  <= 1'b0;
            end
            if (rsp_valid && rsp_ready) rsp_valid <= 1'b0;

            /* ---- FIFO 弹出：APB 读 0x20 后 rd 前进（与 reset 同块驱动 fifo_rd，
             * 分成两个 always 块会报 VDB-1000 多驱动） ---- */
            rd_prev <= (psel && penable && !pwrite && (paddr == 8'h20));
            if (rd_prev && !fifo_empty) fifo_rd <= fifo_rd + 3'd1;

            /* ---- 执行状态机（busy 时每周期推进一条指令） ---- */
            if (busy) begin
                if (ctx_actturn > cur_turn) begin
                    /* 逻辑时间轴未到 → 停本步（保留 pc），等价 CPU 版 QSCR v3.0
                     * 循环顶部的 actTurn > g_bml_turn 检查。缺此检查会导致
                     * WAIT 之后的指令被提前执行（实测 fire 发生在 step=1 而非 3）。 */
                    busy <= 1'b0;
                end else begin
                case (cur_op)
                    W_END, W_HALT: begin
                        halted <= 1'b1;
                        busy   <= 1'b0;
                    end
                    W_WAIT: begin
                        /* n 在 [15:8]（与 FIRE 的 entry 位域同位置，编码统一） */
                        ctx_actturn <= ctx_actturn + $signed({24'b0, cur_word[15:8]});
                        ctx_pc      <= ctx_pc + 16'd1;
                        if (ctx_actturn + $signed({24'b0, cur_word[15:8]}) > cur_turn)
                            busy <= 1'b0;
                    end
                    W_FIRE: begin
                        /* 无条件写：容量判断（fifo_cnt<8）曾被综合异常导致
                         * 完全不写（实测 pc 前进但 FIFO 恒空）。溢出由 CPU
                         * 及时读 FIFO 保证；写计数寄存器 0x2c 供诊断。 */
                        fire_cnt <= fire_cnt + 16'd1;
                        begin
                            case (fifo_wr[1:0])
                                2'd0: fq0 <= {8'b0, W_FIRE, cur_word[31:16]};
                                2'd1: fq1 <= {8'b0, W_FIRE, cur_word[31:16]};
                                2'd2: fq2 <= {8'b0, W_FIRE, cur_word[31:16]};
                                default: fq3 <= {8'b0, W_FIRE, cur_word[31:16]};
                            endcase
                            fifo_wr <= fifo_wr + 3'd1;
                        end
                        ctx_pc <= ctx_pc + 16'd1;
                    end
                    W_REPEAT: begin
                        /* 编码：{times[23:8], body_len[39:24], op[7:0]}
                         * 简化：times 在 [15:8]、body_len 在 [31:16]（都 ≤ 255/65535） */
                        if (cur_word[15:8] == 8'd0 || loop_top >= LOOP_MAX) begin
                            ctx_pc <= ctx_pc + 16'd1 + cur_word[31:16];  /* 0 次/栈满：跳过体 */
                        end else begin
                            if (loop_top == 2'd0) begin
                                loop_cnt0 <= {8'b0, cur_word[15:8]};
                                loop_pc0  <= ctx_pc + 16'd1;
                            end else begin
                                loop_cnt1 <= {8'b0, cur_word[15:8]};
                                loop_pc1  <= ctx_pc + 16'd1;
                            end
                            loop_top <= loop_top + 2'd1;
                            ctx_pc   <= ctx_pc + 16'd1;
                        end
                    end
                    W_WAITEVAL: begin
                        /* 推 {op=W_WAITEVAL, fidx} 后停：CPU 求值 n 并更新 actturn */
                        begin
                            case (fifo_wr[1:0])
                                2'd0: fq0 <= {8'b0, W_WAITEVAL, cur_word[31:16]};
                                2'd1: fq1 <= {8'b0, W_WAITEVAL, cur_word[31:16]};
                                2'd2: fq2 <= {8'b0, W_WAITEVAL, cur_word[31:16]};
                                default: fq3 <= {8'b0, W_WAITEVAL, cur_word[31:16]};
                            endcase
                            fifo_wr <= fifo_wr + 3'd1;
                        end
                        ctx_pc <= ctx_pc + 16'd1;
                        busy   <= 1'b0;      /* 停本步，等 CPU 求值 */
                    end
                    W_REPEATEVAL: begin
                        /* 推 {op, fidx} 后停：CPU 求值 n 并预置循环栈 */
                        begin
                            case (fifo_wr[1:0])
                                2'd0: fq0 <= {8'b0, W_REPEATEVAL, cur_word[31:16]};
                                2'd1: fq1 <= {8'b0, W_REPEATEVAL, cur_word[31:16]};
                                2'd2: fq2 <= {8'b0, W_REPEATEVAL, cur_word[31:16]};
                                default: fq3 <= {8'b0, W_REPEATEVAL, cur_word[31:16]};
                            endcase
                            fifo_wr <= fifo_wr + 3'd1;
                        end
                        ctx_pc <= ctx_pc + 16'd1;   /* 体起点 */
                        busy   <= 1'b0;             /* 停：等 CPU 预置循环栈 */
                    end
                    W_CHANGEDIR, W_CHANGESPD, W_ACCEL: begin
                        /* 推事件：高 8 位标记类型，低 24 位是节点索引 */
                        fire_cnt <= fire_cnt + 16'd1;
                        begin
                            case (fifo_wr[1:0])
                                2'd0: fq0 <= {8'b0, cur_op, cur_word[31:16]};
                                2'd1: fq1 <= {8'b0, cur_op, cur_word[31:16]};
                                2'd2: fq2 <= {8'b0, cur_op, cur_word[31:16]};
                                default: fq3 <= {8'b0, cur_op, cur_word[31:16]};
                            endcase
                            fifo_wr <= fifo_wr + 3'd1;
                        end
                        ctx_pc <= ctx_pc + 16'd1;
                    end
                    W_LOOPEND: begin
                        if (loop_top == 2'd0) begin
                            ctx_pc <= ctx_pc + 16'd1;   /* 防御：无循环可退 */
                        end else if (loop_top == 2'd1) begin
                            if (loop_cnt0 > 16'd1) begin
                                loop_cnt0 <= loop_cnt0 - 16'd1;
                                ctx_pc <= loop_pc0;             /* 回跳 */
                            end else begin
                                loop_top <= 2'd0;
                                ctx_pc   <= ctx_pc + 16'd1;
                            end
                        end else begin
                            if (loop_cnt1 > 16'd1) begin
                                loop_cnt1 <= loop_cnt1 - 16'd1;
                                ctx_pc <= loop_pc1;
                            end else begin
                                loop_top <= 2'd1;
                                ctx_pc   <= ctx_pc + 16'd1;
                            end
                        end
                    end
                    default: begin
                        ctx_pc <= ctx_pc + 16'd1;   /* 未知指令：跳过（防御） */
                    end
                endcase
                end
            end
        end
    end

    /* ---- APB 读 ---- */
    always @* begin
        prdata = 32'b0;
        case (paddr)
            8'h00: prdata = SIGNATURE;
            8'h10: prdata = {16'b0, ctx_pc};
            8'h14: prdata = ctx_actturn;
            8'h1c: prdata = {29'b0, halted, fifo_empty, busy};
            8'h20: prdata = fifo_empty ? 32'b0 : fifo_top;
            8'h24: prdata = 32'b0;   /* 事件只 32 位 */
            8'h28: prdata = {29'b0, fifo_cnt};
            8'h2c: prdata = {16'b0, fire_cnt};
            8'h40: prdata = {27'b0, stream_base};
            8'h44: prdata = stream[wr_addr];   /* 流 RAM 回读（校验加载） */
            default: prdata = 32'b0;
        endcase
    end

endmodule
