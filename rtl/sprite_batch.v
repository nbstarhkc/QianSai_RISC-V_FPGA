// sprite_batch.v — 批精灵：紧凑 sprite → 20 字仿射描述符
// 微码结构：全局唯一乘法器 pr <= mo1*mo2，各相位只设置操作数/消费结果——
// 16 个并行乘法器会让 Ti60 布线不收敛（DSP 48/128、LUT +5.8k）。
// 像素语义与 emit_cell_ang + rr_submit_affine_xy + blit_affine_scalars 逐位一致
// （tb_sbq 对拍；乘积 64 位、消费端按 C 的 int32 截断/算术移位取值）。
`include "efx_bram_sdp.v"
`timescale 1ns/1ps
module sprite_batch #(
  parameter NSPR = 32,
  parameter NCELL = 32,
  parameter RAW_CLIP_H = 360
)(
  input  wire clk,
  input  wire reset,
  input  wire [7:0] paddr,
  input  wire psel, penable, pwrite,
  input  wire [31:0] pwdata,
  output reg  [31:0] prdata,
  output wire pready, pslverr,
  output reg        sb_stb_we,
  output reg [5:0]  sb_stb_idx,
  output reg [31:0] sb_stb_data,
  input  wire       sb_go,
  // op9 环内喂弹（队列直喂）：4 字/颗，slot3 携带 {alpha,cell,ang} 并提交
  input  wire       fe_we,
  input  wire [1:0] fe_slot,
  input  wire [31:0] fe_data,
  input  wire       fe_kick,
  output wire       busy,
  // CFU 宽推入口：一拍写入完整 sprite 并 commit
  input  wire        sp_push,
  input  wire signed [31:0] sp_sx, sp_sy, sp_sc, sp_inv,
  input  wire [9:0]  sp_ang,
  input  wire [5:0]  sp_cell,
  input  wire [7:0]  sp_alpha,
  output wire        sp_ready
);
  // 槽位小数组一律寄存器实现：综合成 BRAM 会因写旁路+共享读口生成
  // 80+ 级组合链（s_sx RDATA → bbox 数学 → rd_i 增量 → s_cell RADDR），
  // 100MHz 不收敛（实测 core slack −2.8ns）。syn_ram_style 强制逻辑映射。
  (* syn_ram_style = "logic" *) reg [31:0] c_addr [0:NCELL-1];
  (* syn_ram_style = "logic" *) reg [31:0] c_wh   [0:NCELL-1];
  (* syn_ram_style = "logic" *) reg [31:0] c_axay [0:NCELL-1];
  (* syn_ram_style = "logic" *) reg signed [31:0] s_sx [0:NSPR-1];
  (* syn_ram_style = "logic" *) reg signed [31:0] s_sy [0:NSPR-1];
  (* syn_ram_style = "logic" *) reg [9:0]  s_ang [0:NSPR-1];
  (* syn_ram_style = "logic" *) reg signed [31:0] s_sc [0:NSPR-1];
  (* syn_ram_style = "logic" *) reg signed [31:0] s_inv [0:NSPR-1];
  (* syn_ram_style = "logic" *) reg [5:0]  s_cell [0:NSPR-1];
  (* syn_ram_style = "logic" *) reg [7:0]  s_alpha [0:NSPR-1];
  (* syn_ram_style = "logic" *) reg        s_flip [0:NSPR-1];   /* 1=镜像（取反 u 行） */
  (* syn_ram_style = "logic" *) reg        s_raw  [0:NSPR-1];   /* 1=kit 描述符约定（w1=tint、w2=add、sc/inv=1，
                                     du=ia 无 rr_div3，盒不走 3/4 网格重映射） */

  reg [5:0] n_spr, wr_i, rd_i;
  reg [5:0] n_run;       // kick 时刻的批大小快照；n_spr/wr_i 立即归零收下一批
  reg [5:0] phase;
  reg [4:0] wcnt;
  reg busy_r, done_r;
  reg [5:0] cell_r;
  reg flip_r, raw_r;
  // 打包 APB push 的暂存（0x20/0x24/0x28/0x2c → 0x30 提交一颗）
  reg signed [31:0] t_sx, t_sy, t_sc, t_inv;
  reg [9:0]  t_ang;
  reg [5:0]  t_cell;
  reg [7:0]  t_alpha;
  reg        t_flip, t_raw;

  reg signed [31:0] sc_fix, inv_fix, a, b, cc, d, ia, ib, ic, id;
  reg signed [31:0] x0f, y0f, x1f, y1f, x0, y0, bw, bh, px, py;
  reg signed [31:0] u0f, v0f, du_r, ru_r, dv_r, rv_r;
  reg signed [31:0] mx0, my0, mx1, my1;
  reg signed [31:0] sx_r, sy_r;
  reg signed [31:0] dx_r, dy_r, tu_r, tv_r;
  reg signed [31:0] cw_r, ch_r, cax_r, cay_r;
  // |cw-cax| ≤ 64（cell ≤64px）⇒ 8 位足够
  reg signed [7:0] ocx0, ocy0, ocx1, ocy1;
  reg [31:0] src_r, twth_r, tint_r, add_r, fb_base, flags_r, cap_r;
  reg [11:0] cli0_r, cli1_r;
  wire signed [31:0] cs_r, sn_r;

  // 共享乘法器：整个模块唯一的 `*`，工具推断为 1 个乘法器（2-4 DSP）
  reg signed [31:0] mo1, mo2;
  reg signed [63:0] pr;
  // 角点积槽（a·ox / b·oy / a·oy / b·ox，四角复用）
  reg signed [31:0] cp_aox, cp_boy, cp_aoy, cp_box;
  // u0/v0、tu/tv 乘积槽
  reg signed [31:0] up_a, up_b, up_c;
  // div3 共享：唯一魔数乘法（走共享乘法器），消费相直接取组合结果——
  // case 分支里各写一个 /3 会被综合成 6 个除法器（~4k LUT）
  wire signed [31:0] div3q = (pr >>> 32) + (pr[63] ? 32'sd1 : 32'sd0);   // = div3(n)，n<0 加 1（截断向零）

  // 窄切片：|a..id| ≤ 2^19（21 位）、|x0-sx| ≤ 1854、|dx| ≤ 1920（12 位）
  wire signed [31:0] pr32 = pr[31:0];   // 部分选择会丢 signed，统一走这条线
  wire signed [20:0] a21 = a[20:0], b21 = b[20:0];
  wire signed [20:0] ia21 = ia[20:0], ib21 = ib[20:0];
  wire signed [20:0] id21 = id[20:0];   /* v 公式用 id（flip 时 id≠ia） */
  wire signed [11:0] udx = x0[11:0] - sx_r[11:0];
  wire signed [11:0] udy = y0[11:0] - sy_r[11:0];
  wire signed [11:0] dxs = dx_r[11:0];
  wire signed [11:0] dys = dy_r[11:0];

  // busy 含 fe_kick 同拍：队列 Q_SPDRAIN 首拍若见 idle 会 1 拍退出（kick 与
  // 末颗 fe_we 同拍时 busy_r 要到本拍末尾才置 1），后续批次直接覆盖在制槽位。
  assign busy = busy_r | fe_kick;
  assign sp_ready = 1'b1;

  wire access = psel && penable;
  assign pready = 1'b1;
  assign pslverr = access && (paddr[1:0] != 0);

  /* 槽位数组一律寄存器实现（见文件头注释）。同步读会被推断成 EFX_RAM10 +
   * 写旁路，产生 s_sx→s_ang 86 级组合链（实测 core slack −3.5ns@100MHz）；
   * 显式异步读线（c_wh/c_axay 同款）让综合走逻辑映射。 */
  wire [31:0] q_sc   = s_sc[rd_i];
  wire [31:0] q_inv  = s_inv[rd_i];
  wire [31:0] q_sx   = s_sx[rd_i];
  wire [31:0] q_sy   = s_sy[rd_i];
  wire [9:0]  q_ang  = s_ang[rd_i];
  wire [5:0]  q_cell = s_cell[rd_i];
  wire [7:0]  q_alpha= s_alpha[rd_i];
  wire        q_flip = s_flip[rd_i];
  wire        q_raw  = s_raw[rd_i];
  /* u_trig 必须在这几条 q_* 声明【之后】：Verilog 里先用后声明会隐式建 1 位网，
     Verific 给 ROM 的 idx 接的就是那条无驱动的隐式网（map 日志 VERI-2561）→ 片上
     idx 恒 0 → cs=1,sn=0 → 弹幕永远不转（仿真把两条网并成一条，所以只在板上错）。*/
  d2_trig_rom u_trig(.clk(clk), .idx(q_ang), .cs(cs_r), .sn(sn_r));

  /* raw=1 的 crop 盒参数 {ch_c,cw_c,sy0,sx0}（与 kit EnemyHot.crop 同布局）。
   * 32×32 存 BRAM：寄存器阵列 +1024 FF 会把 XLR 顶出容量（实测 61041/60800）。
   * 地址 q_cell 在 phase0 发出、数据 phase1 就绪（地址在 T → 数据 T+1），
   * 与 c_wh/c_axay 的 phase0 异步读入+phase1 消费对齐。 */
  wire [31:0] cbox_q;
  wire cbox_we = access && pwrite && (paddr == 8'h34);
  efx_bram_sdp #(.WIDTH(32),.AW(5),.COLW(20),.WRITE_MODE("READ_FIRST")) u_cbox(
   .clk(clk), .rclk(clk), .we(cbox_we), .we_byte(4'hf),
   .waddr(cell_r[4:0]), .wdata(pwdata),
   .re(1'b1), .raddr(q_cell[4:0]), .rdata(cbox_q));
  wire signed [31:0] cb_sx2 = {23'd0, cbox_q[7:0],  1'b0};   /* 2·sx0（crop 原点） */
  wire signed [31:0] cb_sy2 = {23'd0, cbox_q[15:8], 1'b0};   /* 2·sy0 */

  always @(posedge clk) begin
    if (reset) begin
      busy_r <= 0; done_r <= 0; sb_stb_we <= 0;
      n_spr <= 0; wr_i <= 0; rd_i <= 0; n_run <= 0; phase <= 0; wcnt <= 0;
      t_sx <= 0; t_sy <= 0; t_sc <= 0; t_inv <= 0; t_ang <= 0; t_cell <= 0; t_alpha <= 0;
      t_flip <= 0; t_raw <= 0;
      fb_base <= 0; flags_r <= 32'd14336; cap_r <= 32'd128;
      cli0_r <= 12'd0; cli1_r <= 12'd640;
      add_r <= 32'h86000000;
      mo1 <= 0; mo2 <= 0; pr <= 0;
    end else begin
      sb_stb_we <= 0;

      if (sp_push) begin
        s_sx[wr_i] <= sp_sx;
        s_sy[wr_i] <= sp_sy;
        s_sc[wr_i] <= sp_sc;
        s_inv[wr_i] <= sp_inv;
        s_ang[wr_i] <= sp_ang;
        s_cell[wr_i] <= sp_cell;
        s_alpha[wr_i] <= sp_alpha;
        s_flip[wr_i] <= 1'b0;
        s_raw[wr_i]  <= 1'b0;
        wr_i <= wr_i + 1'b1;
        n_spr <= wr_i + 1'b1;
      end else if (access && pwrite) begin
        case (paddr)
          8'h04: begin
            if (pwdata[0]) begin
              busy_r <= 1; done_r <= 0; rd_i <= 0; phase <= 6'd0; wcnt <= 0;
              sb_stb_we <= 0;
              n_run <= n_spr;      /* 本批大小快照，处理期间新 push 进下一批 */
              n_spr <= 0; wr_i <= 0;
            end
            if (pwdata[1]) begin wr_i <= 0; n_spr <= 0; end
          end
          8'h10: cell_r <= pwdata[5:0];
          8'h14: c_addr[cell_r] <= pwdata;
          8'h18: c_wh[cell_r] <= pwdata;
          8'h1c: c_axay[cell_r] <= pwdata;
          /* 8'h34 crop 盒参数写 u_cbox BRAM（cbox_we 组合选通，同拍入 RAM） */
          8'h20: begin
            t_sx <= {{16{pwdata[15]}}, pwdata[15:0]};
            t_sy <= {{16{pwdata[31]}}, pwdata[31:16]};
          end
          8'h24: t_sc <= pwdata;
          8'h28: t_inv <= pwdata;
          8'h2c: begin
            t_ang <= pwdata[9:0];
            t_cell <= {pwdata[23], pwdata[14:10]};
            t_alpha <= pwdata[22:15];
            t_flip <= pwdata[24];
            t_raw  <= pwdata[25];
          end
          8'h30: begin          /* 写即提交一颗（任何数据都行） */
            s_sx[wr_i] <= t_sx;
            s_sy[wr_i] <= t_sy;
            s_sc[wr_i] <= t_sc;
            s_inv[wr_i] <= t_inv;
            s_ang[wr_i] <= t_ang;
            s_cell[wr_i] <= t_cell;
            s_alpha[wr_i] <= t_alpha;
            s_flip[wr_i] <= t_flip;
            s_raw[wr_i]  <= t_raw;
            wr_i <= wr_i + 1'b1;
            n_spr <= wr_i + 1'b1;
          end
          8'h40: fb_base <= pwdata;
          8'h44: flags_r <= pwdata;
          8'h48: cap_r <= pwdata;
          8'h4c: begin cli0_r <= pwdata[11:0]; cli1_r <= pwdata[27:16]; end
          default: ;
        endcase
      end

      if (fe_we) begin
        case (fe_slot)
        2'd0: begin t_sx <= {{16{fe_data[15]}}, fe_data[15:0]}; t_sy <= {{16{fe_data[31]}}, fe_data[31:16]}; end
        2'd1: t_sc <= fe_data;
        2'd2: t_inv <= fe_data;
        2'd3: begin
          s_sx[wr_i] <= t_sx;
          s_sy[wr_i] <= t_sy;
          s_sc[wr_i] <= t_sc;
          s_inv[wr_i] <= t_inv;
          s_ang[wr_i] <= fe_data[9:0];
          s_cell[wr_i] <= {fe_data[23], fe_data[14:10]};
          s_alpha[wr_i] <= fe_data[22:15];
          s_flip[wr_i] <= fe_data[24];
          s_raw[wr_i]  <= fe_data[25];
          wr_i <= wr_i + 1'b1;
          n_spr <= wr_i + 1'b1;
        end
        endcase
      end
      if (fe_kick && !busy_r) begin
        busy_r <= 1; done_r <= 0; rd_i <= 0; phase <= 6'd0; wcnt <= 0; sb_stb_we <= 0;
        /* fe_kick 与末颗的 fe_we(slot3) 同拍（队列 Q_SPFEED 的注册时序）：
         * 本拍提交的这一颗也属本批，否则每批稳定丢最后一颗（25% 弹幕丢失）。 */
        n_run <= (fe_we && fe_slot==2'd3) ? (wr_i + 6'd1) : n_spr;
        n_spr <= 0; wr_i <= 0;
      end

      if (busy_r) begin
        case (phase)
        // P0: 读 sprite 参数（三角 ROM 以 s_ang[rd_i] 查表，P3 前就绪）
        6'd0: begin
          if (rd_i >= n_run) begin busy_r <= 0; done_r <= 1; end
          else begin
            sc_fix <= q_sc;
            inv_fix <= q_inv;
            sx_r <= q_sx;
            sy_r <= q_sy;
            flip_r <= q_flip;
            raw_r  <= q_raw;
            src_r <= c_addr[q_cell];
            twth_r <= c_wh[q_cell];
            tint_r <= {q_alpha, 24'hffffff};
            add_r  <= 32'h86000000;
            cw_r  <= {{16{c_wh[q_cell][15]}},   c_wh[q_cell][15:0]};
            ch_r  <= {{16{c_wh[q_cell][31]}},   c_wh[q_cell][31:16]};
            cax_r <= {{16{c_axay[q_cell][15]}}, c_axay[q_cell][15:0]};
            cay_r <= {{16{c_axay[q_cell][31]}}, c_axay[q_cell][31:16]};
            phase <= 6'd1;
          end
        end
        6'd1: begin
          /* raw=1（kit 约定）：w1/w2 不是 sc/inv（恒 1.0）而是完整 tint/add 字
           * 直通（kit 的 add[31]=0 走 floor blend、低 24 位是加亮）。这里用
           * phase0 已读入的 sc_fix/inv_fix 重解释——槽位数组每拍只许一次读：
           * 复制读口会把数组推成 BRAM+写旁路，s_sx→s_ang 91 级组合链炸时序
           * （实测 core slack −3.7ns）。raw=0（rRootage）：tint={alpha,白}、
           * add=0x86000000（afop=max）不变。 */
          if (raw_r) begin
            tint_r <= sc_fix;
            add_r  <= inv_fix;
            sc_fix <= 32'sd65536;
            inv_fix <= 32'sd65536;
          end
          /* raw=1：盒=crop 矩形（透明包围盒）。cbox_q={ch_c,cw_c,sy0,sx0} 本拍
           * 就绪（phase0 发址、BRAM T+1 出数）；ocx0=(2·sx0-w)>>>1、ocx1=ocx0+cw_c
           * （与 (ox-cw_c)>>>1 同值，ox=2·sx0+cw_c-w，enemy_identity 的
           * bx=x±ox/2、半宽 cw_c/2 同式；±1 圆整被盒 padding 吸收）。
           * u0f 仍按全纹理坐标（w,h）不动。非 raw（rRootage）仍按锚点 (ax,ay)。 */
          if (raw_r) begin
            ocx0 <= ((cb_sx2 - cw_r) >>> 1);
            ocy0 <= ((cb_sy2 - ch_r) >>> 1);
            ocx1 <= ((cb_sx2 - cw_r) >>> 1) + cbox_q[23:16];
            ocy1 <= ((cb_sy2 - ch_r) >>> 1) + cbox_q[31:24];
          end else begin
            ocx0 <= -cax_r[7:0];
            ocy0 <= -cay_r[7:0];
            ocx1 <= cw_r[7:0] - cax_r[7:0];
            ocy1 <= ch_r[7:0] - cay_r[7:0];
          end
          phase <= 6'd2;
        end
        // 矩阵：a=d=cs·sc，b=-sn·sc，cc=sn·sc；ia=id=cs·inv，ib=sn·inv，ic=-ib
        // 相位 N 设置操作数 → pr 在 N+1 拍有效 → N+1 消费并同时设下一对操作数
        6'd2: begin mo1 = cs_r; mo2 = sc_fix; phase <= 6'd3; end
        6'd3: begin a <= flip_r ? -(pr >>> 16) : (pr >>> 16); d <= pr >>> 16; mo1 = sn_r; mo2 = sc_fix; phase <= 6'd4; end
        6'd4: begin b <= flip_r ? (pr >>> 16) : -(pr >>> 16); cc <= pr >>> 16; mo1 = cs_r; mo2 = inv_fix; phase <= 6'd5; end
        6'd5: begin ia <= flip_r ? -(pr >>> 16) : (pr >>> 16); id <= pr >>> 16; mo1 = sn_r; mo2 = inv_fix; phase <= 6'd6; end
        6'd6: begin ib <= flip_r ? -(pr >>> 16) : (pr >>> 16); ic <= -(pr >>> 16); mo1 = a21; mo2 = ocx0; phase <= 6'd7; end
        // 角1 (ocx0,ocy0)
        6'd7: begin cp_aox <= pr[31:0]; mo1 = b21; mo2 = ocy0; phase <= 6'd8; end
        6'd8: begin cp_boy <= pr[31:0]; mo1 = a21; mo2 = ocy0; phase <= 6'd9; end
        6'd9: begin cp_aoy <= pr[31:0]; mo1 = b21; mo2 = ocx0; phase <= 6'd10; end
        6'd10: begin
          px = sx_r + ((cp_aox + cp_boy) >>> 16);
          py = sy_r + ((flip_r ? (pr32 - cp_aoy) : (cp_aoy - pr32)) >>> 16);
          // py = cc·ox + d·oy；a·oy−b·ox 仅在 a=d、cc=−b（旋转）时等价，
          // flip 时 a=−d、cc=b，须整体取反——否则 y 盒随 u 一起镜像（奇数 h 差 1 像素）。
          // b·ox 本拍在 pr（pr32），a·oy 在 cp_aoy。
          x0f = px; x1f = px; y0f = py; y1f = py;
          mo1 = a21; mo2 = ocx1;
          phase <= 6'd11;
        end
        // 角2 (ocx1,ocy0)
        6'd11: begin cp_aox <= pr[31:0]; mo1 = b21; mo2 = ocy0; phase <= 6'd12; end
        6'd12: begin cp_boy <= pr[31:0]; mo1 = a21; mo2 = ocy0; phase <= 6'd13; end
        6'd13: begin cp_aoy <= pr[31:0]; mo1 = b21; mo2 = ocx1; phase <= 6'd14; end
        6'd14: begin
          px = sx_r + ((cp_aox + cp_boy) >>> 16);
          py = sy_r + ((flip_r ? (pr32 - cp_aoy) : (cp_aoy - pr32)) >>> 16);
          // py = cc·ox + d·oy；a·oy−b·ox 仅在 a=d、cc=−b（旋转）时等价，
          // flip 时 a=−d、cc=b，须整体取反——否则 y 盒随 u 一起镜像（奇数 h 差 1 像素）。
          // b·ox 本拍在 pr（pr32），a·oy 在 cp_aoy。
          if (px<x0f) x0f=px; if (px>x1f) x1f=px;
          if (py<y0f) y0f=py; if (py>y1f) y1f=py;
          mo1 = a21; mo2 = ocx1;
          phase <= 6'd15;
        end
        // 角3 (ocx1,ocy1)
        6'd15: begin cp_aox <= pr[31:0]; mo1 = b21; mo2 = ocy1; phase <= 6'd16; end
        6'd16: begin cp_boy <= pr[31:0]; mo1 = a21; mo2 = ocy1; phase <= 6'd17; end
        6'd17: begin cp_aoy <= pr[31:0]; mo1 = b21; mo2 = ocx1; phase <= 6'd18; end
        6'd18: begin
          px = sx_r + ((cp_aox + cp_boy) >>> 16);
          py = sy_r + ((flip_r ? (pr32 - cp_aoy) : (cp_aoy - pr32)) >>> 16);
          // py = cc·ox + d·oy；a·oy−b·ox 仅在 a=d、cc=−b（旋转）时等价，
          // flip 时 a=−d、cc=b，须整体取反——否则 y 盒随 u 一起镜像（奇数 h 差 1 像素）。
          // b·ox 本拍在 pr（pr32），a·oy 在 cp_aoy。
          if (px<x0f) x0f=px; if (px>x1f) x1f=px;
          if (py<y0f) y0f=py; if (py>y1f) y1f=py;
          mo1 = a21; mo2 = ocx0;
          phase <= 6'd19;
        end
        // 角4 (ocx0,ocy1)
        6'd19: begin cp_aox <= pr[31:0]; mo1 = b21; mo2 = ocy1; phase <= 6'd20; end
        6'd20: begin cp_boy <= pr[31:0]; mo1 = a21; mo2 = ocy1; phase <= 6'd21; end
        6'd21: begin cp_aoy <= pr[31:0]; mo1 = b21; mo2 = ocx0; phase <= 6'd22; end
        6'd22: begin
          px = sx_r + ((cp_aox + cp_boy) >>> 16);
          py = sy_r + ((flip_r ? (pr32 - cp_aoy) : (cp_aoy - pr32)) >>> 16);
          // py = cc·ox + d·oy；a·oy−b·ox 仅在 a=d、cc=−b（旋转）时等价，
          // flip 时 a=−d、cc=b，须整体取反——否则 y 盒随 u 一起镜像（奇数 h 差 1 像素）。
          // b·ox 本拍在 pr（pr32），a·oy 在 cp_aoy。
          if (px<x0f) x0f=px; if (px>x1f) x1f=px;
          if (py<y0f) y0f=py; if (py>y1f) y1f=py;
          // bbox 本拍；裁剪/丢弃拆到 phase 43——单拍 9 级 32 位加法器链
          // （角点+minmax+bbox+裁剪+rd_i 增量→数组地址）实测 12.4ns，100MHz 必炸。
          x0 = x0f - 1; y0 = y0f - 1;
          bw = x1f + 2 - x0; bh = y1f + 2 - y0;
          phase <= 6'd43;
        end
        6'd43: begin
          if (x0 < 0) begin bw = bw + x0; x0 = 0; end
          if (y0 < 0) begin bh = bh + y0; y0 = 0; end
          if (x0 + bw > 640) bw = 640 - x0;
          /* raw=1 (Kit) and rr both draw into the effective framebuffer now;
             RAW_CLIP_H follows firmware/display.h (480 in the competition demo). */
          if (y0 + bh > (raw_r ? RAW_CLIP_H : 32'sd480)) bh = (raw_r ? RAW_CLIP_H : 32'sd480) - y0;
          if (cli0_r != 0 || cli1_r != 640) begin
            if (x0 < cli0_r) begin
              bw = bw - (cli0_r - x0);
              x0 = cli0_r;
            end
            if (x0 + bw > cli1_r) bw = cli1_r - x0;
          end
          if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) begin
            rd_i <= rd_i + 1'b1; phase <= 6'd0;
          end else phase <= 6'd23;
        end
        6'd23: begin
          /* rr 约定：盒再映射到 3/4 网格（scale_edge + 80 柱移）；kit(raw=1) 的
           * x/y 已是最终 640×360 像素，必须原样出盒——重映射会把身体画到
           * 80+3x/4 处。tu/tv 校正（phase 35-37）raw 时照旧跳过（dx_r 无关）。 */
          if (raw_r) begin
            mx0 <= x0; my0 <= y0; mx1 <= x0 + bw; my1 <= y0 + bh;
          end else begin
            mx0 <= 80 + (((x0*3)+3) >>> 2);
            my0 <= ((y0*3)+3) >>> 2;
            mx1 <= 80 + ((((x0+bw)*3)+3) >>> 2);
            my1 <= (((y0+bh)*3)+3) >>> 2;
          end
          phase <= 6'd24;
        end
        // u0/v0：u=ia·udx+ib·udy，v=-(ib·udx)+ia·udy（ic=-ib、id=ia）
        6'd24: begin mo1 = ia21; mo2 = udx; phase <= 6'd25; end
        6'd25: begin up_a <= pr[31:0]; mo1 = ib21; mo2 = udy; phase <= 6'd26; end
        /* v = ic·dx+id·dy（id=−ib 之外的另一系数）：flip 时 id=+cs·inv ≠ ia，
         * 用 ia 会把 v 一起镜像（v0/tv 同错），必须走 id21。 */
        6'd26: begin up_b <= pr[31:0]; mo1 = id21; mo2 = udy; phase <= 6'd27; end
        6'd27: begin up_c <= pr[31:0]; mo1 = ib21; mo2 = udx; phase <= 6'd28; end
        6'd28: begin
          /* u=ia·udx+ib·udy+锚点；v=id·udy−ib·udx+锚点。
             raw=1（kit）锚点=半纹素+w/2（flip 常数 −32768，镜像半像素随 u 翻），
             与 enemy_identity 的 u=±dx*256+w*32768 逐像素一致；
             raw=0（rr）锚点=c_axay 的整数 ax/ay + 半像素，勿动。 */
          u0f = up_a + up_b + (raw_r ? ((cw_r <<< 15) + (flip_r ? -32'sd32768 : 32'sd32768))
                                     : ((cax_r <<< 16) + 32'sd32768));
          v0f = up_c - pr32 + (raw_r ? ((ch_r <<< 15) + 32'sd32768)
                                     : ((cay_r <<< 16) + 32'sd32768));   // 第4乘积(ib·udx)本拍在 pr
          phase <= 6'd29;
        end
        6'd29: begin
          begin : mapu1
            reg signed [31:0] mw, mh;
            mw = mx1-mx0; mh = my1-my0;
            if (mw<=0 || mh<=0) begin
              rd_i <= rd_i + 1'b1; phase <= 6'd0;
            end else begin
              dx_r <= (mx0-80)*4 - x0*3;
              dy_r <= my0*4 - y0*3;
              bw = mw; bh = mh;
              x0f = mx0; y0f = my0;
              phase <= 6'd30;
            end
          end
        end
        // tu=ia·dx+ib·dy，tv=-(ib·dx)+ia·dy
        6'd30: begin mo1 = ia21; mo2 = dxs; phase <= 6'd31; end
        6'd31: begin up_a <= pr[31:0]; mo1 = ib21; mo2 = dys; phase <= 6'd32; end
        6'd32: begin up_b <= pr[31:0]; mo1 = ib21; mo2 = dxs; phase <= 6'd33; end
        6'd33: begin up_c <= pr[31:0]; mo1 = id21; mo2 = dys; phase <= 6'd34; end
        6'd34: begin
          tu_r <= up_a + up_b;
          tv_r <= pr32 - up_c;   // tv = id·dy − ib·dx（第4乘积 id·dy 本拍在 pr）
          phase <= 6'd35;
        end
        // 6 次 /3 串行复用共享乘法器：dres = (n*0x55555556)>>32 + 符号修正，
        // 与 C 的 n/3（截断向零）逐位一致（同 rr_port_soa 的魔数式）
        6'd35: begin mo1 = tu_r; mo2 = 32'sh55555556; phase <= 6'd36; end
        6'd36: begin u0f = u0f + (raw_r ? 32'sd0 : div3q); mo1 = tv_r; mo2 = 32'sh55555556; phase <= 6'd37; end
        6'd37: begin v0f = v0f + (raw_r ? 32'sd0 : div3q); mo1 = (ia <<< 2); mo2 = 32'sh55555556; phase <= 6'd38; end
        6'd38: begin du_r = raw_r ? ia : div3q; mo1 = (ib <<< 2); mo2 = 32'sh55555556; phase <= 6'd39; end
        6'd39: begin ru_r = raw_r ? ib : div3q; mo1 = (ic <<< 2); mo2 = 32'sh55555556; phase <= 6'd40; end
        6'd40: begin dv_r = raw_r ? ic : div3q; mo1 = (id <<< 2); mo2 = 32'sh55555556; phase <= 6'd41; end
        6'd41: begin rv_r = raw_r ? id : div3q; phase <= 6'd42; end
        6'd42: begin
          // 背压：只在写下一条描述符的 word0 前等 sb_go
          if (wcnt == 6'd0 && !sb_go) begin
            // hold
          end else begin
          sb_stb_we <= 1;
          sb_stb_idx <= wcnt;
          case (wcnt)
          6'd0: begin sb_stb_data <= 32'd4;     end
          6'd1: begin sb_stb_data <= src_r;  end
          6'd2: sb_stb_data <= fb_base + y0f * 32'd2560 + x0f * 32'd4;
          6'd3: sb_stb_data <= bw;
          6'd4: sb_stb_data <= bh;
          6'd5: sb_stb_data <= 32'd0;
          6'd6: sb_stb_data <= 32'd2560;
          6'd7: sb_stb_data <= 32'd0;
          6'd8: sb_stb_data <= 32'd0;
          6'd9: sb_stb_data <= flags_r;
          6'd10: sb_stb_data <= cap_r;
          6'd11: begin sb_stb_data <= twth_r;  end
          6'd12: begin sb_stb_data <= u0f;  end
          6'd13: begin sb_stb_data <= v0f;  end
          6'd14: begin sb_stb_data <= du_r;  end
          6'd15: begin sb_stb_data <= dv_r;  end
          6'd16: begin sb_stb_data <= ru_r;  end
          6'd17: begin sb_stb_data <= rv_r;  end
          6'd18: sb_stb_data <= tint_r;
          6'd19: sb_stb_data <= add_r;
          default: sb_stb_data <= 0;
          endcase
          if (wcnt == 6'd19) begin
            wcnt <= 0;
            rd_i <= rd_i + 1'b1;
            phase <= 6'd0;
          end else wcnt <= wcnt + 1'b1;
          end
        end
        default: phase <= 6'd0;
        endcase
      end
      // 共享乘法器/除法器放在块尾：本拍 case 里阻塞设置的操作数立即参与本拍
      // 计算，pr/dres 在下一拍有效（若放块首会采样到上一拍旧操作数，流水错位）
      pr <= mo1 * mo2;
    end
  end

  always @* begin
    case (paddr)
      8'h00: prdata = 32'h53504232;
      8'h08: prdata = {done_r, busy_r, 24'b0, n_spr};   // done=bit31 busy=bit30
      8'h3c: prdata = {26'b0, rd_i};
      default: prdata = 0;
    endcase
  end
endmodule
