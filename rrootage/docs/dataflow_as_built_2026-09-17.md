# 现在这套系统的数据流（as-built）

2026-09-17 整理。**这是"实际实现"的数据流**，不是早期那份规划（`DATAFLOW_ARCHITECTURE.md`
是 v1 时期的路线稿，讲的是"打算怎么做"；两处不一致时以本文为准）。
板子：Ti60F225 + Sapphire RV32IM+FPU @100 MHz；显示 640×480@~59.5 Hz。

---

## 1. 总图

```mermaid
flowchart TB
  subgraph CFG["配置域（FPGA 上电）"]
    FLASH["W25Q64 8 MiB SPI Flash<br/>0x0 合并镜像 / 0x380000 菜单 app / 0x390000 游戏 app"]
    CTL["CONFIG_CTRL0（Remote Update）<br/>CBSEL[1:0] / CONFIG / ENA / ERROR"]
    FLASH -->|上电从 0x0 配置| CTL
  end
  CTL -->|运行 image0| OCR

  subgraph OCR["片上 RAM 0xF9000000（4 KiB = 8 lane × 512B）"]
    LDR["loader ~2.6 KB<br/>Flash 启动 + UART 更新"]
    MB["0x0C00 scratch / 0x0DC0 栈 / 0x0E00 调试邮箱"]
  end

  LDR -->|spiFlash_f2m 按 QBAP 头搬 app| DDR

  subgraph CPU["CPU 域（SoC @100 MHz，I$32K / D$16K）"]
    APP["应用：菜单 app（DDR 0xC0000）或游戏 app（DDR 0x1000）"]
    APB["APB 0xF8100000 引擎寄存器<br/>0xF8100000+0x100 scanout 寄存器"]
  end
  OCR --> APP

  subgraph DDR["DDR3（128-bit AXI，1.5 GB/s 级）"]
    DESC["描述符环 0x360000：<br/>2×2048×80B（双环 + 128B scratch）"]
    TEX["图集 0x700000 / 烘焙 0x7C0000 / 竞技场 0x800000"]
    FB["FB0 0x100000 / FB1 0x230000 / FB2 0x480000<br/>各 0x12C000（640×480×4，stride 2560）"]
  end

  APP -->|建命令：写描述符| DESC
  APP -->|门铃 0x08 bit2| ENG

  subgraph ENG["blit_dma_v2（APB 从 + AXI 主）"]
    Q["描述符取指（AXI AR）"]
    RECT["rect 路径 op1..6<br/>ping-pong 32 像素块缓冲"]
    AFF["affine 路径 op7（affine_sparse.v）<br/>2×128 像素源 bank"]
    BG3["BG3 路径 op8（bg3_engine.v）<br/>三套相位累加器，直接生成像素"]
    PO["pixel_operator_v2<br/>0 solid / 1 copy / 2 key / 3 blend / 4 add / 5 mod / 6 max"]
    TC["纹理缓存：8×4 KiB 小槽 + 16 KiB staging 兼大槽"]
  end
  DESC --> Q
  Q --> RECT & AFF & BG3
  TEX -->|源读 AXI AR| TC --> RECT & AFF
  RECT & AFF & BG3 --> PO
  PO -->|AXI AW/W 写回| FB

  APP -->|present：写 base + control| SC
  FB -->|scanout 读口 AXI AR| SC
  subgraph SC["video_scanout"]
    LB["line_ram[0:2047]（双时钟 8 KiB）"]
    SW["VBlank 换帧：front/pending 一致快照<br/>+ 写归属监测 + RGB FNV 签名"]
  end
  SC --> HDMI["TMDS 编码 → HDMI"]

  MUX{{"axi_read_mux：引擎读 / scanout 读 2:1"}}
  RECT -.-> MUX
  AFF -.-> MUX
  SC -.-> MUX
  MUX --> DDR
```

要点：**CPU 不写像素**（只写描述符 + 寄存器）；**像素只有引擎在写**；**scanout 只读**；
CPU/引擎/scanout 三方的 DDR 请求最终在 SoC 的 DDR 交叉开关里仲裁。

---

## 2. 存储地图

### 2.1 SPI Flash（W25Q64，8 MiB）

| 偏移 | 内容 | 写入方式 |
|---|---|---|
| `0x000000` | **合并镜像**（官方 `selectable_flash_image` + internal）：image0 在本处，image1 在 `0x0D2000` | `flash_tool.py write 0x0 merged.hex <行数>` |
| `0x380000` | 菜单 app（`QBAP` 头 + 载入地址 `0xC0000`）| `flash_tool.py write 0x380000 menu_flash.bin` |
| `0x390000` | 游戏 app（`QBAP` 头 + 载入地址 `0x1000`）| `flash_tool.py write 0x390000 game_flash.bin` |
| `0x400000` | （另一分支的）图集区，本项目未用 | — |
| `0x7FE000` | （另一分支的）存档区，未动 | — |

镜像区按 4 KiB 对齐紧密排列，**不补齐**（实测 image0 长 `0xEC6…`、image1 紧随 4 KiB 边界）。

### 2.2 DDR3（图缓冲与素材，地址见 `firmware/rr_board.h`）

| 地址 | 用途 |
|---|---|
| `0x00001000`..`0x000B0000` | **应用区**：代码/只读段/数据/bss；栈在 `0xB0000` 向下 |
| `0x000C0000`..`0x000FFFFF` | **菜单 app**（应用中心；这样它能装游戏 app 回 `0x1000` 而不覆盖自己）|
| `0x00100000` | **FB0**（scanout 的复位默认 front）|
| `0x00230000` | **FB1** |
| `0x00480000` | **FB2**（三缓冲）|
| `0x00360000` | **描述符环**：ring0 在 `0x360000`、ring1 在 `0x360000+160 KB`，各 2048×80 B |
| `0x00700000` | 图集 cell 落点（atlas blob 解析后）|
| `0x007C0000` | 运行时烘焙 cell（线/三角/碎片）bump 起点 |
| `0x00800000` | 大对象竞技场（foes / runner / cmd 等）|
| `0x00100000`..`0x00FFFFFF` | **引擎允许访问的 DMA 窗口**（RTL 里 `dest_ok`/`source_ok` 卡这个范围）|

### 2.3 片上 RAM（OCR，`0xF9000000`，4 KiB）

RTL 是 `reg [7:0] ram_symbol0..7 [0..511]`（**8 lane × 512 字节**，`$readmemb` 8 个文件）。
`0x0000..0x0A64` loader；`0x0C00..` QBAP 头 scratch；`0x0DC0` 栈顶；`0x0E00..0x0FFF` 调试邮箱。

> ⚠️ loader 的 RAM 初始化文件必须按这个几何写（`build_boot.ps1` / `tools/ram_init_new_geom.py`）。
> 按 4 lane × 1024 写会整段错位，板上表现为"串口一行都不出"。

### 2.4 BRAM / 缓存 / DSP（最终构建 230/256 BRAM、71/160 DSP）

| 模块 | 片上存储 | 作用 |
|---|---|---|
| `blit_dma_v2` | 描述符取指缓冲 + 2 组 ping-pong 块缓冲 | rect 路径的"读一块/写一块"重叠 |
| `blit_dma_v2` 纹理缓存 | 8×4 KiB 小槽 + 16 KiB staging 兼大槽 | 仿射源复用；`flags[3]` 承诺整批源不变才复用 |
| `affine_sparse.v` | `samples[0:255]` + `destinations[0:127]` | 两套 128 像素源 bank + 目的块 |
| `bg3_engine.v` | 三套 Q16.16 相位累加器 | 三层背景并行判定，**不上传纹理、不读目的** |
| `video_scanout.v` | `line_ram[0:2047]`（双时钟 8 KiB）| 行缓冲；`pixel_good=0` 时输出品红坏行标记 |
| CPU | I$ 32 KiB / D$ 16 KiB | DDR 取指/取数；写 DDR 的描述符要先 `0x500F`（cache 写回+失效）|

---

## 3. 启动链（配置域 → 软件域）

```
上电 → CONFIG_CTRL0 从 Flash 0x0 配置 image0（golden）
     → SoC 复位释放 → OCR 里的 loader 起来
     → loader 等 1.5 s（UART 有字节就进"更新模式"等 APP1/ASET 包）
     → 否则读 Flash 0x380000 的 QBAP 头：{len, dest=0xC0000} → SPI 搬到 DDR 0xC0000
     → fence + 跳 0xC0000 → 菜单 app（GAME CENTER）
菜单里选游戏：
  · 同一镜像内换应用 → 菜单读 Flash 槽 0x390000（dest=0x1000）搬到 DDR 0x1000 → 跳转
  · 换镜像（幸存者/队友主线）→ 菜单写引擎寄存器 0xb4 = magic|CBSEL|CONFIG
      → 器件从 Flash 重新配置到 imageN → 该镜像的 loader 装它自己的 app
返回菜单：按板上复位（重新从 Flash 0x0 配置）或菜单里选 "RECONFIG TO IMAGE 0"
```

`0xb4` 寄存器（引擎 APB 里，magic `0xB007` 保护）：写 `bit[1:0]=CBSEL`、`bit8=1` 拉高 CONFIG；
读回 `bit[1:0]/bit8/bit9(=cfg_ERROR)`。

---

## 4. 一帧的数据流（时间顺序）

1. **输入**：CPU 读 GPIO 四键 `0xF8015000`（低有效）与 UART 键；每渲染帧采一次。
2. **逻辑更新**：按墙钟追赶跑 N 个逻辑步（原版 `rr.c` 的 16 ms 追赶，N≤5）——**不碰像素**。
3. **建命令**：`draw2_sim` 把本帧所有绘制写成 20 字（80 B）描述符，落到**当前环**（ring0/1 交替）。
4. **交接**：`blit2_hal_barrier()`（`0x500F` cache 写回/失效）→ 写 `desc_count` → 门铃（`0x08 bit2`）。
5. **引擎取指**：按 `desc_base + idx*80` 用 AXI AR 读描述符（4 KiB 边界自动拆）。
6. **分派执行**：
   - op1..6 → ping-pong 块缓冲（读源 → 算子 → 写回）；
   - op7 仿射 → `affine_sparse` 采样到 128 像素 bank（透明段跳过、相邻活跃段合并成长突发）；
   - op8 BG3 → 三套累加器直接生成像素，**不读目的背景**。
7. **混合**：`pixel_operator_v2` 按 op 做 solid/copy/key/blend/add/mod/max。
8. **写回**：AXI AW/W 写目标 FB（引擎是唯一的像素写主；scanout 通过监听 AW 统计"写到受保护缓冲"）。
9. **present**：等上一帧 present 落地 → 写 `scanout base` + `control`。
10. **换帧**：scanout 在 VBlank 用一致快照切 front；`pending` 未落地前拒绝新的 base 写入。
11. **扫描**：scanout 用 AXI AR 逐行取 FB → `line_ram` → RGB FNV 签名 → TMDS → HDMI。
12. **并行**：CPU 建第 N+1 帧命令时，引擎正在画第 N 帧（双环 + 门铃队列），scanout 独立持续扫。

---

## 5. 谁写谁读（真值表）

| 存储 | CPU | 引擎 | scanout |
|---|---|---|---|
| Flash | 读（loader/菜单装 app）；引擎寄存器不涉 | — | — |
| OCR | 读写（loader；跑 app 后空着，只留邮箱）| — | — |
| DDR 应用区/素材/竞技场 | 读写 | **只读**（当源）| — |
| DDR 描述符环 | 写 | **只读** | — |
| DDR 帧缓冲 | 不写 | **写**（唯一像素写主）| **只读** |
| DDR 引擎寄存器 | 读写（APB）| — | — |
| BRAM 块缓冲/bank/纹理缓存/行缓冲 | — | 读写 | 读写（仅行缓冲）|

---

## 6. 时钟域

| 域 | 时钟 | 内容 |
|---|---|---|
| 系统 | `user_clk` 100 MHz（`core_clk`/`axi_clk` 之一）| CPU、APB、引擎、scanout 的寄存器与 AXI |
| 像素 | `hdmi_tx_slow_clk`（像素时钟）| TMDS 侧；行缓冲是**双时钟 RAM**，跨域计数（frames/underflow）走 Gray 码 + 两级同步 |
| DDR PHY | 400 MHz（`sdram_clk` / `rx_cal_clk` / `tx_cal_clk`）| DDR3 控制器与 PHY 校准 |
| 配置 | 内部振荡 / `cfg_*` | CONFIG_CTRL0（Remote Update）|

---

## 7. 实测带宽与瓶颈（板上量过）

- 引擎纯写 **≈1.86 cycle/px**（100 MHz，即 ~54 Mpx/s 有效写）；扫描口持续读 640×480@59.5 ≈ 18.3 Mpx/s。
- 一帧的 CPU 侧：`build`（建命令）**4~9 ms**、`sub`（等引擎画完，含访存等待）**4~10 ms**；`udp` 2~3 ms。
- 正常游戏：`fps 59`、`tps 61~63`（与原版 62.5 一致）；重帧（boss 爆炸/密集弹幕）靠 BG3+稀疏采样+缓存压下来。
- 已知瓶颈顺序：引擎写带宽 → scanout 常读抢占 → CPU 建命令的访存等待。

---

## 8. 应用中心带来的两条额外数据流

1. **app 换装**：菜单 app（DDR `0xC0000`）用 SPI 读 Flash `0x390000` → 写 DDR `0x1000` → 跳转。
   因为菜单自己不在 `0x1000`..`0xB0000`，不会自我覆盖，**不需要重配置器件、也不需要任何跨重配置状态位**。
2. **镜像切换**：菜单写 `0xb4` → 配置控制器从 Flash 重新配置 → 新镜像的 loader 装它自己的 app。
   （注意：这条在 JTAG 配置进来的镜像里实测不触发；需要镜像是"从 Flash 配置进来"的。）

---

## 9. 给"引擎接口合并"的对照（v2 vs v1/队友 AFF1）

| 项目 | 本工程 blit_dma_v2 | v1（幸存者）/ AFF1（队友主线）|
|---|---|---|
| rect op | 1=solid 2=copy 3=key 4=blend 5=add 6=mod（**7=affine，8=BG3**）| 1..4 + **批量 op5/6/7**（号段冲突）|
| 命令下发 | 20 字/80 B 描述符环 + 门铃（忙时可排队）| 批量描述符表 / 有序命令队列 |
| 仿射 | op7（s16.16 矩阵，≤64×64 源，可 wrap）| AFF1（自带 sprite_cache / sprite_tint）|
| 纹理缓存 | 8×4 KiB + 16 KiB 大槽 | 48 KiB 缓存 / 无 |
| 背景 | op8 BG3 三层并行（不读目的）| 逐层 blit 或底图恢复 |
| 地址窗口 | `0x100000..0xFFFFFF`（16 MiB）| `0x100000..0x400000` 或放宽到 16 MiB |
| 兼容点 | **op 号段与批量命令语义必须统一**；`0xb4` 与 `cfg_*` 是应用中心接口 | 同上 |
