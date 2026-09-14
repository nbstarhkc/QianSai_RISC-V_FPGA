> 历史快照：包含已失效的地址、构建步骤和玩法描述。当前操作以工程根目录 AGENTS.md、README.md 为准。

# 项目记忆：riscv_hdmi

本文件是 ZCode 在本工程的项目级指令/记忆。开工前先读它，再读 `README.md` 与相关源码。

> **维护约定（重要）**：本文件需随工程实时更新。每当发生下列变化，必须在同一次工作里同步修订本文件，不要等到用户提醒：
> 架构或数据流调整、新增/删除模块或文件、寄存器/地址/时钟变化、构建或烧录流程变化、验证结论变化（仿真/时序/板上/实拍）、完成度评估变化、约定或注意事项变化、版本控制与远端变化。
> 记录状态要标明日期，并区分"已验证"与"待确认"。


## 当前优先架构：64 KiB OCR + Flash/DDR 分离应用（2026-09-14）

本节覆盖历史的“128 KiB RAM 内运行整份应用”和“只烧一个 hex”说明。
用户已通过官方 IP Generate 将 OCR 缩到 **65536**，生成 netlist 地址宽度 16 位、4×16384 字节道已核实，勿手改生成的 CPU。

- **Flash**：配置+小型 bootloader 位于 `0x000000`；独立应用包位于 **`0x200000`**（32 B 头+应用，长度/地址/头CRC/数据CRC校验），8 MiB Flash 两区不重叠。
- **DDR 应用**：`0x00800000` 起保留 5 MiB，避开 `0x100000..0x3fffff` 的帧缓冲/图集。`.init/.text/.rodata` 的加载镜像留在 DDR，CPU 可从 DDR 执行；现有 4 KiB I-cache 自动处理取指未命中。
- **OCR**：`0xf9000000..0xf9000bff` bootloader（实编 1584 B），`0x0c00..0x0fff` 启动栈；`0x1000..0x1fff` JTAG reload 跳板；`0x2000..0xcfff` 热点函数与工作数据；`0xd000..0xfdff` 应用栈；`0xfe00..0xffff` 调试邮箱。
- **邮箱已迁至 `0xf900fe00`，应用栈顶 `0xf900fdc0`**。旧的 `0xf901fe00/f901fdc0` 超出新 RAM，禁止继续使用。
- `firmware/start.S` 从 DDR 的 LMA 将 `.hot`、`.data` 复制到 OCR，然后清 BSS、执行缓存同步、进入 main；这不是软件缺页/MMU。当前 hw/game/render 的函数固定放 OCR，冷代码和素材放 DDR。
- 快速回路：`scripts/dev.py` 编 C 后直接 **JTAG→DDR**，下载前执行 D-cache 清理，下载后完整读回比对，再通过跳板清 D/I cache 启动。**仅改 C 不综合、不布线、不写 Flash**。
- `scripts/build_firmware.py` 编出 `blit.bin/blit.elf`（应用）、`boot.bin/boot.elf`（启动器）、`reload.bin`（跳板）、`app.flash.bin`（带 CRC 应用包）；`--init` 只将 bootloader 写到 3 处 **64 KiB** RAM 初值。
- FPGA 构建：`scripts/build_fpga.cmd`（或 PowerShell 包装器）；只有 RTL/IP/引脚/时钟变化才使用。改应用不影响已生成 bitstream。
- `scripts/flash_image.py` 默认只写应用区；`--configuration` 同时更新 FPGA 区。两区写前备份受影响扇区，写后独立读回，最后用 JTAG 恢复游戏 bitstream。冷启动最终仍须人按 CRESET/断电（物理接线决定）。
- **已验证**：直接 DDR 下载 59544 B，完整读回一致；OCR 热点复制后开机自检全绿，10 个硬件统计阶段 59 fps / fdrop=0 / underflow=0 / axi_errors=0。整个下载+读回约 1.9 s。
- **已验证**：CPU SPI 读到 Flash JEDEC `EF6017`；无应用头时返回 `BOOT WAIT=5`，不跳转随机代码。启动超时用 CLINT，**本配置不支持 CSR mcycle（0xb00，会 illegal instruction）**。
- **已验证**：64 KiB + 命令队列全流程 map/interface/pnr/pgm PASS；RAM **182/256**，时序报告无负 slack（最小 +0.021 ns）。Flash 两区已写入并独立读回一致，OCR 从 Flash 加载 DDR 应用进入游戏已板测通过（logs/flash_boot_uart.log）；物理断电/CRESET 冷启动待验证。

### 有序绘图命令队列

新增 `rtl/blit_queue.v`（顶层包住原 `blit_dma`，AXI datapath/宽度桥/显示仲裁保持原接口），16 项配置快照，含 op/src/dst/尺寸/stride/颜色/key/flags/cap。默认 legacy 模式保证开机自检兼容；固件检测能力后开启，在绘制世界时批量提交，CPU 可与 DMA 并发；各层结束/CPU 读写帧缓存/呈现前须 fence。
新增寄存器 `0x50=QBL1`、`54=enable`、`58={fault bit9,active bit8,count bits4:0}`、`5c=submit`、`60=累计引擎cycles`、`64=完成指令数`、`68=首个错误码`。出错停队列，禁止忽略故障继续 present。JTAG 热重载先 drain 并关队列。
`tests/tb_queue.sv` 已通过旧黄金用例及 96 笔异步填充→依赖拷贝、反压、指针回绕、快照隔离、错误停止。板上 queue=1、自检全绿、约59 fps 且 underflow/axi_errors/fdrop=0；严格同场景队列开/关性能对比待测。

原用户目标仍包括 **Survivors Roguelike Kit 完整还原 + 性能优化**；当前先完成用户追加的存储/下载架构，不应将旧 4 武器演示描述成 Kit 的完整移植。

## 目标（赛题二）

2026 全国大学生嵌入式芯片与系统设计竞赛·易灵思 FPGA 创新设计赛道
**赛题二《基于 RISC-V 与 FPGA 异构架构的 2D 图形渲染加速引擎》**。

题目出处：桌面 `efinix.pdf`（选题指南，赛题二在第 7–9 页）。器件手册：桌面 `ti60-ds-v3.8.pdf`。
提示词里说的"各种 demo"在 `C:\Users\31212\Desktop\Ti60F225_DemoBoard_v4`（官方例程与原理图，非本工程源码）。

题目要点（用于对照完成度）：
- 基础：硬件 BitBlt 引擎解析"操作类型/源/目的/宽/高"指令；支持 Block Copy 与 Solid Fill；标准 VGA/HDMI 时序 ≥640×480@60Hz；突发传输 + 内部 FIFO；CPU 用 C 驱动配寄存器并做双缓冲防撕裂；Demo 需在屏上对比"纯软件 CPU 渲染 vs 硬件加速"的帧率。
- 高阶：硬件 Alpha 混合（前景×α + 背景×(1−α)）、颜色键控去背（跳过透明色）、高负载互动游戏 Demo 并挑战稳定 60 FPS 下的同屏精灵数量极限。

## 系统架构

单颗 Ti60F225 上：官方 Sapphire RISC-V 软核（RV32IM、100 MHz、片上 128 KiB RAM）跑裸机 C，通过 APB 下发指令；自定义加速器读/写 DDR3 帧缓存；扫描输出模块逐行取 DDR 并做 2× 放大后经 TMDS 编码送到板载 HDMI TX，输出真 **1280×720@60**。

```
CPU(Sapphire) --APB--> blit_dma(Fill/Copy/Blend) --AXI写--> DDR3
CPU --APB换帧--> video_scanout --AXI读(128bit)--> axi_read_mux <--AXI读(128bit)-- blit_dma
DDR3 --AXI--> SoC/DDRC；video_scanout --> 双行缓冲 + 2x整数放大 --> dvi_encoder/encode --> TMDS --> HDMI TX
```

顶层 `rtl/ddr3_example_top.v` 把 CPU、DDR、加速器、扫描输出、HDMI 连在一起。官方 Sapphire IP 由 Efinity 2026.1 生成在 `ip/soc/`，**不自实现 CPU 内核**。

### 显示链路：改为 720p60（2026-09-14，替代 2K）

**为什么从 1080p60 退回 720p60**：TMDS 码率 = 10 × 像素时钟。1080p60 需要 **1485 Mbps**，而 Ti60F225（I3）半速 LVDS 上限 **1500 Mbps**——只剩 1% 余量，上板后精灵边缘出现**随时间/负载出现的细竖条**，且 USB 链路会掉线。720p60 只需 **742.5 Mbps**（正好是官方 HDMI 例程的运行速率），余量翻倍，是这块板子可被信任的最高模式。

- 输出 **1280×720@60**，CEA-861：H 1280/110/40/220 = **1650**，V 720/5/5/20 = **750**，像素时钟 **74.25 MHz** → **严格 60.000 Hz**，TMDS 742.5 Mbps。
- **内部渲染 640×360**，扫描输出 2× 整数放大（32×32 精灵在屏上呈 64×64）。整数放大是像素画的正确做法：每个源像素成为清晰的 2×2 方块，而不是重采样糊边。
- 帧缓冲 **STRIDE 2560**、每行 10 个 16 拍突发（2560 B = 10×256 B，行首 256 B 对齐，突发不跨 4 KiB 页）。
- PLL：`pll_hdmi` 27 MHz 参考，`VCO=2970`，`slow=2970/40=74.25 MHz`、`fast=2970/8=371.25 MHz`。
- 地址图：FB0 `0x100000`、FB1 `0x200000`（各 0xE1000）、图集 `0x300000`、引擎 DMA 窗口 `0x100000..0x400000`。

### （历史）显示链路：2K（1920×1080@60）改造（2026-09-13）

**输出是真 1080p60**：像素时钟 148.5 MHz、TMDS 1485 Mbps（Ti60F225 I3 半速 LVDS 上限 1500）。
**内部渲染 960×540**，扫描输出对每个源像素做 **2× 整数放大**（水平/垂直各发两次，按输出栅格的 `x[0]/y[0]` 选择），32×32 精灵因此在屏上呈 64×64（约占屏高 6%）。

为什么不做原生 1080p：**fabric 到 DDR 必须过 SoC 的 `io_ddrMasters_0` 主口**（IP 参数 `AXIMasterWidth`）。原生 1080p ARGB8888 光"扫描读 497 + 全屏清屏 497"= ~994 MB/s 就吃掉 128 位 @100 MHz 端口（1600 MB/s）的 62%，再叠加精灵与 DDR 读写切换开销会撞天花板；960×540 只要 1/4 带宽（~27% 占用），高负载下仍能保 60 fps。这对应赛题"稳定 60 FPS 下同屏元素数极限"，比原生分辨率更重要。

配套改动（同一次）：
- **SoC IP 主口加宽**：`ip/soc/settings.json` 的 `AXIMasterWidth` 32→128（GUI 里是 `AXI Slave 0 Data Width`，Efinity 2025.2 起 Slave/Master 叫法对调但端口名不变）。`soc_config` 里是 `--ddrMaster name=io_ddrMasters_0,dataWidth=128`。**此项需在 Efinity GUI Generate IP**；Generate 会覆盖 RAM 初始化文件（见下）。
- `video_scanout.v`：960×540 源 + 1080p 输出时序，128 位读、每行 15 个 16 拍突发（行基址 256 B 对齐、突发不跨 4 KiB 页），行缓存 2 bank × 240 beat。
- `blit_dma.v`：**保持原样的 32 位 AXI（SIZE=2）**，不直接连 128 位端口。
- `rtl/axi_bridge_128.v`（新）：夹在引擎与 DDR 主口之间做 32→128 位转换——把 4 个连续 32 位拍打包成一个 16 字节全宽拍（写），把一个 16 字节拍拆成 4 个 32 位拍（读）。**为什么必须这样：SoC 的 128 位 `io_ddrMasters_0` 端口不认窄传输**（见下方"踩坑记录"）。打包是流式的（AW/AR 已知 burst 地址与长度，立即发全宽 burst，边收边拼），起止落在字中间的 burst 用部分 strobe 处理。
- `axi_read_mux.v`：128 位、仲裁 payload 增加 `size`（扫描输出 16 B 全宽、桥 16 B 全宽，逐笔跟随）。
- DMA 地址窗口 `0x00100000..0x007FFFFF`（7 MiB，`DMA_BASE/DMA_END`）：960×540 单帧 0x1FA400，FB1 在 0x00300000 已越过旧的 4 MiB 上限。
- **PLL 基准从 25 MHz 换到 27 MHz**（`pll_hdmi` → `clk_27m`，引脚 `GPIOL_P_10`）。Efinity PLL 公式（`pll_utility.py`，本地反馈）：`VCO = ref × M × (post × FB_div) / pre`，且 VCO 必须落在 **2200–5500 MHz**。LVDS 半速要求 `fast = 5 × slow`，于是 `VCO = 5 × 148.5 × d`；25 MHz 基准做不出（最小 VCO = 25×5×50 = 6250 超上限），27 MHz 可以：`M=1, pre=1, post=1, FB=110 → VCO=2970`，`slow=2970/20=148.5`、`fast=2970/4=742.5`。这正是板子手册"27M 用于常用视频参考时钟"的原因。

**踩坑记录（重要，勿重蹈）—— SoC 的 128 位主口不认窄传输**：把 `io_ddrMasters_0` 加宽到 128 位后，最初让引擎直接在它上面发 **SIZE=2 的 4 字节窄拍**（AXI 规范：数据按地址落在对应字节道、每拍地址 +4、车道轮转 0/1/2/3）。**上板后精灵像素全乱、但 HUD 与位置正常**——因为 HUD 由 CPU 直接写帧缓存，只有走引擎的精灵坏。开机自检（`main.c` 里的 ST 系列，拷贝 24 个已知字）给出决定性证据：**只有每第 4 个字被写对（索引 0,4,8,12,16,20），即 18/24 错**。把窄拍改成"右对齐"试验后结果**一模一样**，说明**该端口忽略 `awsize`，每拍固定前进 16 字节**，因此只接受**全宽 SIZE=4**。修法：引擎退回 32 位 SIZE=2 不动，新加 `rtl/axi_bridge_128.v` 做 32↔128 转换（4 个 32 位拍打包成一个 16 字节拍）。修后自检 **bad=0**，画面恢复正常。**教训：仿真 TB 里的 AXI 从机是按规范写的，发现不了真实 IP 的这类偏差；加宽总线后必须在板上用"已知数据自检"验证，而不是只看引擎跑完没报错。**

**带宽复盘（重要）**：960×540 全帧每帧需求 ≈ 扫描读 124 + 清屏写 124 + 精灵 ~88 = **337 MB/s**，**原本的 32 位 @100 MHz 端口（400 MB/s）就够**。128 位加宽并非该方案的必需项，但它把余量从 16% 提高到 4 倍，为后续提高同屏元素数留了空间；代价就是上面这套宽度转换。

**相机跟随 + 滚动背景地图（2026-09-14）**：玩家固定显示在屏幕中央，世界在其下滚动。
- 实体（敌人/子弹/掉落/粒子/环绕刃）全部存 **世界坐标**，`draw_world()` 绘制时减去相机 `cam_x/cam_y`；`player_x/player_y` 已由 `int16_t` 升为 `int32_t`。
- 世界为 **MAP_TW×MAP_TH = 40×40 个 64px 格**（1280×1280 px），相机夹取保证视野不出图。
- 背景为**程序化地形**（`draw_background()`）：每格颜色由世界格坐标哈希得到（草地/枯草/泥土/岩石/水域），随相机滚动保持稳定，无需瓦片美术；每格一次被裁剪的 `fill_rect`，是开销最低的覆盖方式。
- 敌人**围绕当前视野外缘**刷出（世界坐标），因此从各个方向走进画面。
- 注意：屏幕上会看到**方块状的地图格子边界**（深蓝水域格、棕色泥土格等），这是地图本身，不是渲染缺陷。

**精灵边缘"竖直脏条"根因与修复（2026-09-13，重要）**：现象是**精灵移动经过某些位置时**，其边缘（多见于右上角）出现一条竖条。排查过程与结论：
- **先排除的**：引擎正确性（开机自检 `ST copy24/copy20u/fill24 bad=0`，且 FILL/BLEND 在 4 个字节车道下右邻列零污染）；DDR 帧缓存内容（UART 回传帧逐像素扫描干净）；扫描输出（1080p 逐像素仿真 2072521 点 0 错）；显示链路的静态图案（四色车道条纹与孤立方块均正常）。
- **方法教训**：一度用"左右邻域都是背景"来检测竖条，而脏条**贴着精灵**，因此**漏检**；又曾用"1 像素黑白交替条纹"测显示链路，该图案周期为 2，**对整体位移完全不敏感**，是无效测试。检测"贴在物体边缘的杂散像素"必须按**素材与帧数据逐像素比对**，不能靠形态学筛选。
- **真因（铁证）**：`art/src/` 的源图**自身带低 alpha 碎点**（实测 slime 有 17 个 alpha∈1..95 的散点，分布在与主体分离的顶部区域），LA-NCZOS 缩放到 32×32 后这些小点被涂抹成**紧贴精灵的一小块孤岛**（实测 `spr_zombie_a` 第 7 行、第 28..31 列 alpha≈50，其余行该列全透明）。BLEND 路径下它混合出偏色像素，就是屏上那条竖条；因为小块随精灵移动，所以"经过某些地方才出现"。
- **修法**（`scripts/make_sprites.py`）：① 缩放**前**做**连通域清理**，只保留与主体相连的最大连通块，丢掉一切孤立碎点；② `ALPHA_FLOOR` 40→**96**（与颜色键控阈值一致），缩放**后**把残余的低 alpha 边缘直接清零。修后 `spr_zombie_a` 该行第 28..31 列由 `51 49 50 50` 变为全 `0`，全部 8 张图的 stray(0<a<96) 归零。
- **注意**：此类问题**只在 32×32 下才肉眼可见**（16×16 时被缩没了），所以升级精灵尺寸后要重新审视素材边缘。

**2K 改造验证结论（2026-09-13）**：
- `tests/tb_video1080.sv`（新）：1080p 栅格逐像素比对 **2072521 像素 0 错**、`underflow_lines=0`、`axi_errors=0`、hsync 44 拍 / vsync 5 行符合 CEA-861、2× 放大正确。
- `tests/tb_bridge.sv`（新）：**对着"忽略 size、地址每拍 +16"的真实 SoC 行为建模**，扫 4 种起始偏移 × 长度 1..17 共 20 组（含起止落在字中间的 burst）**全部通过**。这是这次修复的直接回归测试。
- `tb_blit.sv` 8 组黄金模型全绿（含**故意非对齐起点**）；`tb_blit2.sv` 60 组随机压力 0 错误，性能与改造前**完全一致**（fill 326405 / blend 25129 / copy 12713 周期）。
- Efinity 全流程 map/interface/pnr/pgm **全 PASS**；`outflow/riscv_hdmi.timing.rpt` **0 条负 slack（最小 +0.135 ns）**；官方报告确认 VCO=2970 MHz、`hdmi_tx_slow_clk`=148.5 MHz、`hdmi_tx_fast_clk`=742.4 MHz、clk_27m=27 MHz。资源：**Memory 221/256 (86.33%)**、DSP 16/160、XLR 20558/60800 (33.8%)。
- **板上已实测通过（2026-09-13，COM22）**：引擎宽度桥修复后，**开机自检三项 `ST copy24/copy20u/fill24 bad=0`**（对齐、非对齐拷贝与填充全部逐字正确）；**HW fps=59、underflow=0、axi_errors=0**，21 个相位样本无异常。
- **完整 960×540 帧已回传核对（2026-09-13）**：`game_shell.py` 帧回传改为**原分辨率分 6 带**（每带 90 行、独立校验和，单带丢字节只坏一带），实测 6 带全 OK、拼出完整帧；画面核对正确（HUD 文字、玩家、敌人、宝石、宝箱、红菱形掉落全部在位，背景为深蓝）。注：回传走 **RGB332** 采样，深蓝背景 `(14,18,24)` 会被量化成纯黑，属采样格式假象、非渲染问题。
- **JTAG 下载成功即证明 27 MHz PLL 链路成立**：固件启动严格等 `V(4)&4`（video `enabled`），该位只在 148.5 MHz 像素时钟域运行时才置起，超时 2 秒会报 `FAIL=2`；实测无 FAIL，故 **`clk_27m` 已锁定、像素时钟已在跑**。
- **实测出图**：接显示器实拍确认 —— 精灵乱码问题已修复，用户实拍照片确认画面正常（与回传帧一致）。

## 关键文件

| 文件 | 作用 |
| --- | --- |
| `firmware/start.S`、`firmware/main.c` | 裸机程序：启动、贴图上传与**开机自检（含 cache 一致性探针、按数据实测精灵墨迹包围盒）**、主循环与**精确丢帧统计**、`work_peak`（刷怪门控信号）。游戏本体拆到 game.c/render.c/hw.c |
| `firmware/link.ld` | RAM 起始 `0xF9000000`，**128 KiB**（2026-09-12 OCR 扩容后）；顶端 512 B（`0xF901FE00`）留给调试邮箱，栈向下生长 |
| `rtl/blit_dma.v` | **Fill/Copy/Blend 引擎 v2（2026-09-13 重构；AXI 保持 32 位 SIZE=2）**：APB3 + AXI4 INCR，**读/写双引擎 + 2×512 字 ping-pong 块缓冲**（读块 N+1 与写块 N 真并发），像素数学全在 `rtl/pixel_operator.v` 三级流水（乘法进 DSP 输入寄存器），solid 填充旁路流水线、写引擎块间快速链路；burst 上限寄存器 `0x48`（复位 32，固件开机设 **128**——**cap 的判决见"已验证/现状"一节，旧"只能 32"的结论已被 720p 实测推翻**）；寄存器 map/op 语义与 v1 完全兼容（op=3 Alpha+键控 RGB24 可叠加、floor 舍入）。宽度转换交给 `rtl/axi_bridge_128.v`（**别让引擎直接连 128 位端口**，见"踩坑记录"） |
| `rtl/video_scanout.v` | **720p60 输出（1280×720，CEA-861 H1650/V750，像素时钟 74.25 MHz）+ 640×360 源 2× 放大**、VBlank 换帧、DDR 行预取（128 位 / 16 拍突发）、双行缓存、显示状态计数；`V(0x14)` SCAN_FRAMES 供固件做**精确丢帧统计** |
| `rtl/axi_read_mux.v` | 显示读与搬运读仲裁（128 位，透传 `size`），锁定整个 burst 归属，优先扫描输出 |
| `rtl/axi_bridge_128.v` | **32↔128 位 AXI 宽度桥**：引擎侧 32 位 SIZE=2 ↔ SoC 主口 16 字节全宽 SIZE=4；流式打包/拆包 + 部分 strobe |
| `rtl/hdmi/dvi_encoder.v`、`encode.v` | TMDS 8b/10b 编码（复用官方例程） |
| `riscv_hdmi.xml` | Efinity 工程（顶层 `ddr3_example_top`，IP `soc`） |
| `riscv_hdmi.peri.xml` | 引脚 / PLL / LVDS 配置（`pll_hdmi` 用 27 MHz 基准出 148.5/742.5）；`riscv_hdmi.sdc` 时序约束 |
| `tests/tb_video1080.sv`、`tests/tb_video.sv` | **1080p 扫描输出逐像素比对 + CEA 时序 + 2× 放大**；旧 640×480 tb 保留作历史参考 |
| `tests/tb_bridge.sv` | **宽度桥回归**：从机建模真实 SoC（忽略 size、地址每拍 +16），扫 4 偏移 × 长度 1..17 |
| `tests/tb_blit.sv`、`tests/tb_blit2.sv` | **blit 黄金模型比对（含非对齐起点车道轮转）**、**随机压力 + 性能基准（60 组随机矩形含非 2 幂分块）** |
| `scripts/` | 所有可执行脚本（见下） |

## 目录结构

```
riscv_hdmi/
├─ riscv_hdmi.xml              Efinity 工程（顶层 ddr3_example_top，IP soc）
├─ riscv_hdmi.peri.xml         引脚 / PLL / LVDS 配置
├─ riscv_hdmi.sdc              时序约束（由 update_constraints.py 生成）
├─ EfxSapphireSoc..._symbol{0..3}.bin   4 个 RAM 初始化文件（**必须在工程根**，见下）
├─ rtl/                        22 个参与编译的 RTL（自研 + 加密 DDR 控制器；2026-09-13 起含 pixel_operator.v）
├─ firmware/                   自研裸机固件，模块化：game.h（共享类型/定义/原型，含 FRAME_CYCLES、
│                              精灵几何与 `tile_crop` 声明）、hw.c（UART/blit 驱动/缓存/帧回传）、
│                              render.c（字体/`bg_emit` 唯一背景实现/墨迹包围盒 `measure_tiles`+`draw_tile`/
│                              软件基线/相机与世界与 HUD/审计）、game.c（模拟/四武器/草稿/输入/闭环刷怪）、
│                              main.c（启动+开机自检+贴图生成+主循环+`work_peak` 门控信号+精确丢帧）、
│                              start.S / link.ld / trig.h / sprites.h
├─ bsp/                        易灵思官方 BSP 头文件（仅 soc.h 被固件使用）
├─ ip/soc/                     易灵思生成的 Sapphire IP（soc.v + RAM 初始化副本）
├─ embedded_sw/                官方 BSP/驱动/示例（coremark/dhrystone/memTest）
├─ tests/                      仿真 testbench 与日志
├─ scripts/                    构建、下载、约束、工程修补脚本
├─ reference/                  第三方开源游戏参考源码（git 忽略，见下节）
├─ logs/  outflow/  work_syn/  work_pnr/  work_dbg/  ooc/   构建与运行产物（git 忽略）
└─ README.md  AGENTS.md
```

**游戏参考源码（`reference/`，2026-09-12 克隆，`.gitignore` 忽略，仅学习/借鉴用）**：为赛题高阶项"高负载游戏 Demo"收集的开源参考，竞赛代码仍需自研。
- `crisp-game-lib-portable`（MIT，C）：ABA Games 街机小游戏库的纯 C 版，已移植 M5Stack/PyBadge 等设备；`src/games/gameSurvivor.c`、`gameThunder.c` 是现成的幸存者类/射击类纯 C 骨架，`game_Template.c` 为模板，移植层只需实现初始化、按键+帧循环、`md_drawCharacter`（见 `machineDependent.h`）。
- `rrootage`（BSD 风格，C++）：弹幕图案算法参考；`normal/psy/morph/…` 目录为 BulletML 弹幕数据（**公共领域，可直接用作素材**）。
- `c-blob-survival`（**无许可证**，仅 game.c/game.h）：纯 C 幸存者类，只可借鉴逻辑，不可拷代码。
- `sentaur-survivors`（Apache-2.0，Unity C#）：波次刷怪/武器升级玩法逻辑参考。
- `100KBBH`（MIT，C++）：100 KB 内的紧凑弹幕游戏，通读用。
- `taisei`（**MIT**，C，1.6k★）：**完整可玩的东方式弹幕游戏**（自由开源同人），是"弹幕射击"玩法最现成的参考。仓库全量约 900 MB（含全部素材），故用**稀疏克隆**只检出 `src/ scripts/ doc/ subprojects/ external/ test/`（13 MB，无 `resources/` 素材）；要编译试玩请从官方 Release 取素材包或补全量克隆。
- `th06-decomp`（**CC0-1.0**，C++）：《东方红魔乡》反编译源码，东方本体游戏逻辑（GensokyoClub/th06）。
- `PyTouhou`（**GPL-3.0**，Python/Rust）：东方 6 作 Windows 引擎的开源重实现。
- `toho-like-js`（**无许可证**，JS）：浏览器东方式弹幕射击完整小游戏，仅查阅。
- `survivors-starter-kit`（MIT，Godot 4）：幸存者类起步套件（DarkRewar/SurvivorsStarterKit）。
- 原版《吸血鬼幸存者》《东方 Project》均为闭源商业作品，无合法源码可下；以上为最接近的现成替代。
- `Danmakufu-ph3`、`ReC98`（许可未标注，仅查阅）：东方系弹幕引擎源码 / PC-98 东方复原工程。
- 移植硬约束提醒：RV32IM 无浮点需定点化。~~固件现限 3 KiB~~ **已解除**：2026-09-12 Sapphire IP 片上 RAM 扩到 128 KiB（`OCRSize=131072`，128 KiB 是 packing 上限，见构建节实测），代码空间瓶颈已消，DDR 加载路径不再需要。

**`run_on_board.py` 验收判据已于 2026-09-13 修正**：原脚本找 `PRESENT frame=` / `UNDERFLOW lines=` / `AXI errors=` 三种旧格式，但固件模块化后已改成 `underflow=` / `axi_errors=` / `HW fps=`，导致板子明明跑通却报 FAIL（假阴性）。现判据为：≥2 个 HW fps 样本、全非 0、underflow/axi_errors 全 0、无 `FAIL=`。**这类"验收脚本与固件输出脱节"的假阴性要靠看原始 UART 日志识破，不要据脚本 FAIL 就以为硬件坏了。**

**为什么 `EfxSapphireSoc..._symbolN.bin` 有三份拷贝（工程根、`ip/soc`、`ip/soc/source/hardware/netlist`）**：`soc.v`/netlist 里的 `$readmemb("EfxSapphireSoc..._symbolN.bin", ...)` 用**裸文件名**，解析位置不受我们控制。**2026-09-12 事故实证：Generate IP 会把 `ip/soc` 与 netlist 下的模板覆盖成 112 字节默认引导桩，且综合读到的是模板而非工程根的固件拷贝**——17:49 的编译产物上电后 CPU 跑的是空桩、无 UART 无 HDMI。因此铁律是：**Generate 之后必须先跑 `scripts/build_firmware.ps1`（三处同时刷新+写后校验）再编 FPGA**，只更新工程根一份是不够的。同理 `riscv_hdmi.xml`/`.peri.xml`/`.sdc` 是工程文件、`bsp/` 由 `-I bsp\include` 引用，不能移出根目录。

**`scripts/` 内容**：**`board_window.py`（键盘窗口：纯输入、不回传画面，双击 `Play.bat` 即可；见"操作方式"）**、`dev.py`（**快速回路：编译→JTAG 写片上 RAM→观察/抓帧**，改 C 只需 ~2 s，**不要为只改 C 重跑 FPGA**；含 `--boot` 抓开机自检、`--keys` 定时按键、`--send`、`--grab`）、`load_firmware.py`（只做 JTAG 写 RAM）、`analyze_uart.py`（把 `dev.py` 的串口捕获按 burst cap 分组汇总）`build_firmware.ps1`（编译固件并写 RAM 初始化，编译 hw/render/game/main 四个 .c）、`build_fpga.ps1`（整包编译）、`open_project.cmd`（打开 GUI 工程）、`run_on_board.py`（JTAG 下载比特流+串口采集+验收判据）、`game_shell.py`（**仅文件式验证**：`P` 整帧回传存 BMP + `--observe` 脚本化跑；**玩游戏请用 `board_window.py`，别同时跑**）、`make_sprites.py`（从 `art/src/` 生成 `firmware/sprites.h`）、`update_constraints.py`（从 `outflow/*.pt.sdc` 生成 `riscv_hdmi.sdc`）、`fix_project.py`（调整 xml 中 design_file 顺序）、`inspect_boot.cfg` + `cpu0.yaml`（OpenOCD 查启动邮箱/寄存器）。所有脚本都以自身位置推导工程根，从任意目录调用都行。**OpenOCD**：`E:\Efinity\debugger\openocd\bin\openocd.exe`，配置模板由 `dev.py` 生成到 `logs/dev_load.cfg`。**`Play.bat`（工程根）**：双击即玩，自动在 `C:\Python314\python.exe` / `python` / `py` / Efinity 自带 python 里挑一个同时装了 tkinter+pyserial 的解释器。

## 地址与寄存器（改动前务必确认）

DDR（引擎 DMA 窗口 `0x00100000..0x003FFFFF`，3 MiB，2026-09-14 随 720p/640×360 收缩）：
- `0x00100000..0x001E0FFF` 帧缓冲 0；`0x00200000..0x002E0FFF` 帧缓冲 1（各 640×360×4 = `0xE1000`，STRIDE=**2560**）
- `0x00300000..0x0030EFFF` 精灵图集（每张 tile 占 4 KiB 槽位）：`0x300000` ENEMY_A、`0x301000` ENEMY_K、`0x302000` EWARRIOR、`0x303000` EWARRIOR_K、`0x304000` EARCHER、`0x305000` EARCHER_K、`0x306000` EMAGE、`0x307000` EMAGE_K、`0x308000` BULLET、`0x309000` XP、`0x30A000` PLAYER、`0x30B000` HEART、`0x30C000` MAGNET、`0x30D000` CHEST、`0x30E000` BOSS(64×64, 16 KiB)；每张 32×32 行 stride = 32×4 = 128 B
- `0x00310000..0x00311FFF` 开机自检暂存（`ST_SRC`/`ST_DST`）

APB 基址 `0xF8100000`；`apb_paddr[15:8]==0x01` 选中视频寄存器（即 `0xF8100100`），否则选搬运寄存器。

- Blit：`00` ID=`0x424c5431`；`04` 状态{ddr_ready,error,done,busy}；`08` 控制(bit0 start, bit1 clear)；`0c` op(1=Fill,2=Copy,**3=Blend**)；`10` src；`14` dst；`18` width；`1c` height；`20` src stride；`24` dst stride；`28` color；`2c` cycles；`30` pixels；`34` error_code；`38` sequence_id；`3c` scratch；**`40` key（颜色键，比对 RGB 低 24 位）；`44` flags（bit0=启用颜色键控）**；`48` burst 上限。**寄存器 map 与 v1/v2 完全兼容，固件零改动**（AXI 宽度由 `axi_bridge_128.v` 处理）。
- Video：`00` ID=`0x56494431`；`04` 状态{locked,pending,enabled}；`08` NEXT_BASE（只允许 FB0/FB1）；`0c` PRESENT(写 1)；`10` FRONT_BASE；`14` SCAN_FRAMES（**固件用它做精确丢帧统计**）；`18` UNDERFLOW_LINES；`1c` AXI_ERRORS；`20` FETCHED_LINES。
- 调试邮箱 `0xF901FE00`（2026-09-12 随 128 KiB RAM 扩容从 `0xF9000E00` 搬到 RAM 顶端）：`0x12340001` 启动、`0x600dc0de` 运行中、`0xdead....`/`FAIL=` 失败；后续字放 frame/hw_fps/sw_fps/underflow/axi。`scripts/inspect_boot.cfg` 的 dump 地址同步。
- 串口：`SYSTEM_UART_0_IO_CTRL`，波特率分频 54 → 230400（Sapphire 公式 `100MHz/(8×div)`），**本机现有板为 COM22，`run_on_board.py` 需 `--port COM22`**。

## 时钟（2026-09-14 720p 改造后）

- 输入 **`clk_27m` 27 MHz**（`GPIOL_P_10`，视频参考晶振）与 `clk_25m` 25 MHz。
- `pll_hdmi`（27 MHz 基准，`M=1/pre=1/post=1`，`FB=110`）→ VCO 2970 MHz：`hdmi_tx_slow_clk` = **74.25 MHz 像素时钟**、`hdmi_tx_fast_clk` = **371.25 MHz 串行时钟**（LVDS 半速，`fast = 5 × slow`，`serial_width=10`）。
- 输出时序 CEA-861：**1280×720@60**，H 1650 / V 750，hsync 40、vsync 5 行，均正极性。像素时钟 74.25 MHz → **严格 60.000 Hz**，TMDS **742.5 Mbps**。
- **`riscv_hdmi.sdc` 实测**：`hdmi_tx_slow_clk` 周期 **13.468 ns**（=74.25 MHz）、`hdmi_tx_fast_clk` **2.694 ns**（=371.25 MHz）、`FB`/`clk_27m` 37.037 ns（27 MHz）、`core_clk` 10 ns（100 MHz）。
- `pll_inst1` → `core_clk` 100 MHz（DDR/core 域，Sapphire 系统时钟）；`DDR3_PLL` → `sdram_clk` / `clk_100m` 等不变。
- 官方固定布线有"HDMI 时钟与 DDR 时钟相邻"的耦合警告，不要靠改引脚掩盖。
- **注意**：改 PLL 后要重新 Generate Interface，并跑 `scripts/update_constraints.py`。

## 构建 / 下载（已改为环境变量）

脚本不再写死安装路径，**必须先设两个环境变量**：

| 变量 | 含义 | 本机示例 |
| --- | --- | --- |
| `EFINITY_HOME` | Efinity 安装根（含 `bin\efx_run.bat`、`pgm\`、`python311\`） | `E:\Efinity` |
| `EFINITY_RISCV_TOOLCHAIN` | 含 `riscv-none-elf-gcc.exe` 的目录 | `E:\RISCV\toolchain\bin` |

```powershell
setx EFINITY_HOME "E:\Efinity"
setx EFINITY_RISCV_TOOLCHAIN "E:\RISCV\toolchain\bin"   # 改完重开终端

.\scripts\build_fpga.ps1
cmd /d /c 'call "%EFINITY_HOME%\bin\setup.bat" && "%EFINITY_HOME%\python311\bin\python.exe" scripts\run_on_board.py'
```

### 快速回路（**改 C 代码只用这个，~2 秒；不要为改 C 重跑 FPGA**）

CPU 从片上 RAM `0xF9000000` 执行，**JTAG 能直接写该 RAM**，所以固件改动**完全不需要重跑 FPGA**（实测 gcc+objcopy ~1.0 s、JTAG 加载 ~0.5 s，对比整包 3–5 分钟）。`scripts/dev.py` 一条命令完成编译→加载→观察/抓帧：

```bash
cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\dev.py --observe 25"
```

**必须经 `setup.bat`**——直接调 `E:\Efinity\python311\bin\python.exe` 会因缺 `PYTHONHOME` 报 `No module named 'encodings'`。常用选项：`--observe N`（观察秒数）、`--grab --out PATH`（抓帧存 BMP）、`--run-seconds N`（抓帧前先跑 N 秒让人口爬升）、`--boot`（**先开串口再加载**以抓开机自检，否则必错过）、`--keys=40:C,70:C`（定时按键，单次跑完 cap 轮换）、`--no-build`。分析用 `scripts/analyze_uart.py`（按 cap 分组）。**只有改 RTL/IP/引脚/时钟才需要整包编译。**

- `scripts/build_fpga.ps1`：先跑 `scripts/build_firmware.ps1`，再 `call setup.bat && call efx_run.bat riscv_hdmi.xml --flow compile`。**显式先调 setup.bat**，因为 `efx_run.bat` 在 `EFINITY_HOME` 已定义时会跳过自举，导致 PYTHONHOME/PATH 未初始化。脚本以自身位置推导工程根（`$PSScriptRoot` 上一级）。
- `scripts/build_firmware.ps1`：用 `EFINITY_RISCV_TOOLCHAIN` 下的 gcc/objcopy 得到 `firmware/build/blit.bin`，再按字节道写成 `EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol{0..3}.bin`，共写入 3 处目录（**工程根**、`ip/soc`、`ip/soc/source/hardware/netlist`）。
- **重新 Generate IP 会覆盖 RAM 初始化文件，之后必须先跑 `scripts/build_firmware.ps1` 再编译 FPGA。**
- **片上 RAM 扩容上限（2026-09-12 实测）**：Ti60F225 块 RAM = 256 × EFX_RAM10（10 Kbit/块，全片 ≈320 KB）。当前设计 OCR 之外固定占用 **80 块**（DDR 控制器 FIFO、I$/D$、行缓冲、寄存器堆等；4 KB 时代总用量 84 块可交叉验证）。OCR 每 4096 字节耗 4 块（1 块/字节道），故 256 KB 需 256 块 → packing 报错 `capacity=256 usage=336` 编译失败；**OCR 实际可设上限 128 KB**（208/256，余 48 块）。Sapphire IP 其余配置（GPIO0 已启用宽度 4、USER_0 中断 IRQ16、APBSlave0 64KB@0xF8100000、DDR AXI4 128 位、SPI0/I2C0 启用但空置）经盘点全部无需改动，IP 变更只动 RAM 一项。
- 烧录：`outflow/riscv_hdmi.bit` 走 JTAG 临时运行（易失，断电即丢）。**固化 Flash 不能选直连 "SPI Active"**——2026-09-12 实测报 `No serial flash detected`：本板 Flash 为 GD25LQ64，挂在 FPGA 配置脚上，板载 FT4232H 只有 JTAG（+UART）接到 FPGA，通用板级配置里 FTDI 的 SPI 通道（interface 1）上根本没接 Flash（官方手册《TI60F225I3-V4 DEMO板软硬件设计说明》2.8 节还注明 AS 直连模式厂方也未验证）。**正确固化方式：Programming Mode 选 `SPI Active using JTAG Bridge`** 烧 `riscv_hdmi.hex`，经 JTAG 由 FPGA 内部桥写 Flash，成功提示 `JTAG2SPI programming done`（手册 p.86-87 的 SoC demo 流程）。本工程固件经 RAM 初始化打进比特流，烧单个 hex 即可，无需官方 bootloader 方案的 logic+firmware 合并流程。**JTAG Bridge 固化已于 2026-09-12 实测跑通**（SPI Active using JTAG Bridge，776 KiB 写入 0x00000000 + 校验通过）。注意烧完后 FPGA 里驻留的是桥接比特流，**必须断电重上电（或按 CRESET 重新配置）才会从 Flash 加载设计**，这是正常现象不是故障。。`scripts/run_on_board.py` 用 `EFINITY_HOME` 定位 `pgm\bin\ftdi_pgm.bat`，缺变量时在 `import serial` 之前就报错。

**固化 Flash 的命令行完整流程（2026-09-14 实测，两步，勿漏第一步）**：
命令行**不像 GUI 有 "Auto configure JTAG Bridge Image"**，所以**必须自己先烧桥加载器**，否则第二步报 `Unsupported JTAG Bridge version: 0.0`（因为板上当时跑的是我们自己的设计，不是桥）。
```bash
# 第一步：把 FPGA 配成 flash 编程器（预编译桥位流，路径 pgm/fli/<family>/u<IDCODE>.bit）
#         本机 IDCODE=0x10660A79（烧写时打印）→ u10660A79.bit；Titanium/Topaz 由 ID 自动匹配
ftdi_pgm.bat E:\Efinity\pgm\fli\titanium\u10660A79.bit -m jtag \
  --url ftdi://0x0403:0x6011:4:4/2 --board_profile "Generic Board Profile Using FT4232H" --jtag_clock_freq 6000000
# 第二步：经桥把 hex 写进 Flash
ftdi_pgm.bat outflow\riscv_hdmi.hex -m jtag_bridge --jtag_bridge_mode erase_and_write \
  --address 0 --url ftdi://0x0403:0x6011:4:4/2 --board_profile "Generic Board Profile Using FT4232H" --jtag_clock_freq 6000000
```
**实测输出**：识别到 **Winbond W25Q64 8 MiB（JEDEC 0xEF6017）**，擦除+写入 826 KiB，`JTAG2SPI programming...done`。（注：上文 2026-09-12 记录写的是 GD25LQ64；本次 programmer 按 JEDEC ID 报的是 Winbond W25Q64，**以实测 JEDEC 为准**，待进一步确认板型。）
**注意 `erase_and_write` 模式内部 `verify_method='none'`——它并不做内容校验**。要真正确认，用独立读回比对（实测 846815 字节逐字节一致）：
```bash
ftdi_pgm.bat -m jtag_bridge --jtag_bridge_mode read --address 0 --num_bytes 846815 -o logs\_readback.bin --url ftdi://0x0403:0x6011:4:4/2 --board_profile "Generic Board Profile Using FT4232H" --jtag_clock_freq 6000000
```
（该 `read` 会把 Flash 内容重新编码成与源 `.hex` **完全相同格式**的 ASCII 文本，所以可直接与 `outflow/riscv_hdmi.hex` 逐字节 diff。）

**CRESET 无法用软件脉冲触发（2026-09-14 查原理图确认，重要）**：`Ti60F225A_V4_SCH.pdf` 显示 **`CRESET_N` 由板载复位按键 `TS-KG89S-AT25F_SW` 经 R113(100K) 上拉驱动，未接 FTDI**。虽然 Efinity 的 `generic_ft4232h.json` 里写了 `"CRESET_N": "FTDI_ADBUS4"`、`ftdi_program.py` 也有脉冲 CRESET 的代码，但**本板实际没连**——实测用 pyftdi 脉冲 ADBUS4 无任何效果。因此**写完 Flash 后必须由人按板上的复位键（或断电重上电）才验证得了 Flash 启动**，工具链无法闭环。**别在此基础上做自动化尝试，会白费功夫。**
- 改引脚/PLL 后：Efinity 生成 Interface → 跑 `scripts/update_constraints.py` 更新生成约束 → 复核时钟域分组 → 完整编译。
- **2026-09-11 实测**：`scripts/build_fpga.ps1` 在环境变量下跑通全流程（map/interface/pnr/pgm 全 PASS），生成 `outflow/riscv_hdmi.bit`/`.hex`，时序无负 slack（最小 +0.026 ns）。这也验证了删除死代码不影响综合。

**仿真（Vivado 免费 xsim）**：仓库用 `xvlog`/`xelab`/`xsim` 验证，本机在 `E:\xilinx\Vivado\2019.2\bin`。RTL 里必须带 `` `timescale ``（xelab 要求全设计一致）。跑法：
```bash
cd tests/xsim_work
xvlog -sv ../../rtl/blit_dma.v ../tb_blit.sv
xelab -debug typical tb_blit -s tb_sim
xsim tb_sim -runall
```
`tests/xsim_work/` 属仿真产物，已被 `.gitignore` 忽略。注意 V2019.2 不接受 `reg[...]` 函数返回值做位选，也不接受 `` bit stall; `` 无括号调用，写 TB 时按 32 位显式拼接、函数带 `()` 调用。
- **2026-09-12 实测（128 KiB OCR 首次构建）**：Sapphire IP 以 `OCRSize=131072` 重新生成后，全流程再次全 PASS（18:06 产物），EFX_RAM10 占用 **208/256**（OCR 128 + 设计固定 80，余 48），时序无负 slack（最小 +0.333 ns）。同日事故与修复：Generate 后未重跑固件脚本导致综合读到 ip/soc 的默认引导桩（112 B NOP 桩），烧录后上电无 UART 无 HDMI；已重写 `build_firmware.ps1`（模板几何自适应 + 三处写后校验）并重建固件（2094 B，邮箱迁至 0xF901FE00）。

## 已验证 / 现状

- ModelSim `tb_video.sv`：614400 个来自 DDR 的像素逐点比对、VBlank 换帧、随机背压、与 DMA 并发读路由，0 丢行（`tests/simulation.log`）。
- **xvlog/xsim `tb_blit.sv`（2026-09-12）**：Fill / Copy / Blend / 颜色键控 / 32-beat 宽突发 6 组用例全部与位精确黄金模型逐像素一致（写法与固件相同的 `x/255` 近似）。键控用例故意让键色像素带非零 Alpha，因此"关掉键控后必须混合"能证伪键控是否真生效。
- **引擎 v2（2026-09-13 重构并验证）**：双引擎 ping-pong + `pixel_operator.v` 三级流水 + solid 旁路 + 快链。`tb_blit.sv` 黄金 8 组逐位全绿（op/寄存器语义 100% 兼容，固件零改动）；新增 `tb_blit2.sv` 60 组随机压力（随机宽高/步距/键控/突发上限含非 2 幂）0 错误。同台基准（xsim 行为 AXI 从机，读带 50% 随机停顿）：fill 640×480 345.6K→326.4K 周期（+6%）、blend 64×64 29.4K→25.1K（+17%）、copy 64×64 17.0K→12.7K（+34%）——真实 DDR 上读停顿形态不同，blend/copy 收益预计更大。综合：map/pnr/pgm 全 PASS，EFX_RAM10 210/256（+2 = 双块缓冲）、DSP 10×48+6×24、0 负 slack 最小 +0.026 ns。
- 综合/布局布线/配置生成通过；`outflow/riscv_hdmi.timing.rpt` **0 条负 slack，最小 +0.026 ns**（混合加入后仍成立）。资源：`EFX_RAM10` 210/256，`EFX_DSP48` 8 + `EFX_DSP24` 6（混合器用 3 个 DSP24 做 8×8 乘）。
- **（历史，640×480/960×540 时代）板上弹幕 Demo**：161 个同屏元素（64×16×16 敌人 + 96×8×8 子弹 + 1 玩家），全部走硬件 Alpha 混合 + 颜色键控；硬件 59 fps（受当时 59.52 Hz 像素时钟 vsync 上限）、软件纯 CPU **19 fps**；引擎忙 ~0.96 M 周期。**当前 720p 时代的结论见下方"内存访问优化轮"一节**（141 敌人/181 实体 @ 59 fps 零丢帧）。
- **物理 HDMI 出图已于 2026-09-12 实拍确认**（当时 640×480 链路；1080p 与 720p 链路均已回传整帧逐像素核对）。
- **（历史）Demo 曾于 2026-09-12 换成 GPL 素材的 ecs-survivors 玩法**。原 `reference/` 里的参考工程要么是半成品 Demo（cgs 系），要么是桌面引擎（taisei 99k 行 + SDL3/freetype/libpng，`crisp-game-lib-portable` 靠 `math.h`/emscripten 且大量浮点，RV32IM 无 FPU 也无 libm）。当时选定 **`ptidejteam/ecs-survivors`**（GitHub，**GPL-3.0**，raylib + flecs ECS，8 MB）：
  - 它是**完整游戏**：`assets/player.png`、`ghost.png`、`dagger.png`（16×16 调色板 PNG，带透明通道）+ 瓦片图集，玩法系统齐全（刷怪、碰撞伤害、经验、升级、回血、冷却）。
  - 渲染接缝干净：全部精灵只经 `draw_entity_with_texture_system()` 一处 `DrawTexturePro`，这正是"把渲染交给 FPGA"的切入点。
  - **素材经脚本提取为 ARGB8888 写入 `firmware/sprites.h`**（`player`/`ghost`/`dagger` 原样，非重绘）。游戏逻辑用定点数在固件内重写（`trig.h` 查表替代 `math.h`），无法直接搬运 5207 行 C++/ECS/raylib 代码。
  - **授权注意（重要）**：ecs-survivors 为 **GPL-3.0**，其素材已并入本工程。若赛题要求代码可闭源分发，需替换这部分素材（真机 Demo 可换成自绘或 MIT 素材）。此点务必在提交材料中说明。
- **元素分工（对应赛题任务 4/5）**：敌人走 **`op=3` Alpha 混合**；玩家、弹丸、经验球走 **`op=2` Copy + 颜色键控**（读流量减半、无乘法，且键控仍给出去背轮廓）。**两类都只画"墨迹包围盒"**（见"内存访问优化轮"）。
- **实测（2026-09-12，COM22）**：**58 fps 稳定**、`underflow=0`、`axi_errors=0`；`kills=251`、`level=9`、同屏 `alive≈125`（含 16×16 敌人）。`eng≈0.99 M` 周期，VBlank 预算 1.68 M。
- **刷怪是闭环控频**：以**实测每帧工作量**（`work_peak`：帧首到 present 前那次 cache flush，**不是**引擎忙周期——高人口时 CPU 侧阻塞 blit 占整帧 ~60%）驱动刷怪门（`LOAD_LIMIT` 78% 关 / `LOAD_LIMIT_LO` 66% 开，迟滞）+ 敌人硬上限 `ENEMY_CAP`（= `MAX_ENEMY` 200），人口自动停在硬件撑得住的数量，而不是写死常量。**稳态实测 141 敌人 / 181 实体 @ 59 fps 零丢帧**，这就是赛题"稳定 60 FPS 下同屏元素极限"的量化答案。
- **操作方式（2026-09-14 改版，重要）**：**玩游戏用键盘窗口 `Play.bat`（双击）或 `python scripts/board_window.py`** —— 它是**纯输入**窗口（**不回传画面**，画面看 HDMI 显示器），把真实按住状态按方向掩码流式发给固件，移动丝滑。**自动躲避（autopilot）默认关闭**，手动操作不会被抢方向盘；串口/按键 `O` 可随时切回自动（无人值守展台用）。
  - 按键：`WASD`/方向键移动、`F`/空格 确认升级、`R` 重开、`T` 切 HW/SW、`O` 切自动躲避、`C` 切 burst cap、`P` 请求一次整帧回传+审计（**仅验证用**，约 10 s，平时不需要）、`ESC` 退出。
  - 窗口里那行"held keys"用**箭头**显示方向（`D  ->`、`W  ^`）。**别用单个字母当方向标签**：早先它写成 `U`/`R` 表示上/右，看起来就像"按 D 变成了 R"（而 `R` 恰好是固件的重开键），极易误解。实测四方向掩码 `{1:A左,2:D右,4:W上,8:S下}` 本身是对的。
  - 窗口**只在自身获得焦点时**转发按键（有红/绿边框指示），所以不会和终端抢输入。**焦点检测用"前景窗口的 PID == 本进程 PID"**（本进程只有一个窗口，无歧义）；**绝不能拿 `winfo_id()` 去比 `GetForegroundWindow()`** —— Windows 上 Tk 的 `winfo_id()` 是**客户区子窗口**，而前景窗口是**带边框的顶层窗口**，两者永不相等（实测 `0x580586` vs `0x28070e`），这会表现为**"怎么点都显示没聚焦"**；需要顶层的句柄时用 `GetAncestor(winfo_id(), GA_ROOT)`。另外 ctypes 调 Win32 时**必须声明 `restype=c_void_p`**，否则 HWND 被截成 32 位。启动时用 `AttachThreadInput` 抢一次前台焦点，双击即可直接玩。
  - **别再同时跑 `game_shell.py`**：它用 `GetAsyncKeyState` 全局读键，会和窗口同时发方向掩码互相打架（已在文件头注明）。
- **无人值守模式**：`O` 打开自动躲避（按邻近敌人排斥向量移动）+ 阵亡后自动重开，展台不会停在游戏结束画面。串口直连时也可 `a/d/w/x` 单步移动、`r` 重开。
- **两个曾把画面搞花的坑（已修，勿重蹈）**：
  1. **D-cache 写回**：CPU 写的精灵 tile/HUD 像素必须先 `sync_cache()`（`0x500f` 自定义指令，官方 lwip 的 `flush_data_cache` 同款）。普通 `fence` 不清脏行，DMA 与扫描输出会读到旧 DDR，表现为精灵变成纯色光点或贴图不出现。
  2. **轨迹擦除在双缓冲下不成立**：曾试图用"只擦精灵上一帧矩形"替代整屏清屏。双缓冲下第 N 帧画 FB1、第 N+1 帧画 FB0，单一历史位置会擦错缓冲区，陈旧精灵累积成满屏噪点；即便改成每缓冲区各存一份历史，仍会留下框状残影。**已回退为整屏清屏**——32-beat 填充引擎在本负载下能在 VBlank 内完成，实测 underflow=0。
- **长突发填充：判决已改写（2026-09-14，720p 实测）**。旧规则"突发上限一律 32，调大就饿死扫描输出"**只对 1080p 成立**：那时扫描输出每帧读 960×540，是 720p 的 2.25 倍，长写突发确实能抢走 DDR 总线。换成 720p 后扫描读只剩 640×360，余量翻倍，于是**重新实测（高人口、每相 60 帧）**：
  | cap | bg 周期/帧 | underflow |
  | --- | --- | --- |
  | 32 | 439K | 0 |
  | **128** | **376K (−14%)** | **0** |
  | 256 | 362K | 0 |
  `cap=128` 是拐点：再往上收益变平（256 仅再省 4%）而帧率开始掉。**默认值已从 32 改为 128**（`firmware/game.c` 的 `burst_cap`，开机写 `0x48`）。**cap=256 实测 fps 掉到 55**，故不做默认。`C` 键仍可运行时轮换 64/128/256/32 复核。**教训：任何"实测过"的结论都绑定了当时的配置；本轮把 1080p 时代的所有结论逐条重测，只有这条真的翻转了。**

## 对照赛题二的缺口（当前工作重点）

基础要求已全部达标：指令解析、Copy/Fill、DDR 突发+内部 FIFO、C 驱动、VBlank 双缓冲；**显示时序已从 640×480 升级到 1280×720@60（2026-09-14，见"系统架构 → 显示链路：720p60"）**。
**高阶三项已于 2026-09-12 实现**：任务 4 硬件 Alpha 混合、任务 5 颜色键控去背、任务 6 高负载游戏 Demo，见 `blit_dma.v` 的 `op=3` 与 `main.c`。屏上帧率对比（任务 3.3）也已具备：HUD 同时显示 `HW=` / `SW=` 帧率并在两种模式间自动切换。

**游戏扩充为完整 VS 玩法（2026-09-13）**：新增升级三选一草稿（升级时世界冻结、弹出面板、串口 a/d 选择 f 确认、无人在场 4 秒自动选）、八种可叠加升级（POWER 穿刺 / RAPID 射速 / MULTI 弹幕 / SPEED 移速 / MAGNET 磁吸半径 / ORBIT 最多 4 把环绕刃第二武器 / HEART 加血上限 / GEMVAL 宝石价值）、宝石改为半径磁吸。`菜单期间自动驾驶暂停`。**许可决策（重要）**：用户曾要求无视许可直接抄无授权/GPL 仓库，已拒绝——机制从 MIT（SurvivorsStarterKit）/Apache-2.0（sentaur-survivors）参考合法翻译，代码全部自研可追溯；网上不存在"完整 + C + 宽松许可"的现成 VS 类（已搜索证实），crisp-game-lib-portable 的 gameSurvivor 实为跳桶街机非 VS 类且其 6×6 字符渲染会倒退画质，故未采用。

仍待完善：
1. ~~严格 60 Hz~~ **已解决**：720p 改造后输出 1280×720@60（74.25 MHz 像素时钟，严格 60.000），不再是 59.52。
2. **物理按键输入**：游戏左右移动走 UART（`a`/`d`）或板载 KEY1/KEY2/KEY3。串口输入读法 `while((U(4)>>24)!=0u) ch=U(0);`——**RX 占用在状态寄存器（偏移 4）的 bit31..24**，数据在偏移 0；不查占用直接读数据会拿到陈旧字节。
3. `dma_irq` 已接 `userInterruptA`，但固件仍清 `mie`/`mstatus` 纯轮询；高负载下可改中断驱动以省 CPU。
4. **survivors-roguelike-kit 玩法内容扩展**：9 攻击技能 / 14 属性升级 / 28 敌人 / 3 角色 / 关卡刷怪表 / Buff 尚未移植（见文末调研决策）。
5. ~~物理 HDMI 实拍~~ **已完成（2026-09-13）**（当时为 1080p；720p 链路同样已回传帧逐像素核对）。
6. **`god_mode=1` 仍未关**（玩家无敌 + 青色护盾框）。这是诊断/展台用的临时值，**正式演示前需决定是否保留**；归零后护盾框与审计里的对应豁免会自动失效（代码已按 `god_mode` 分支）。
7. **`tb_mux.sv` 未跑通**（扫描输出与另一 master 并发读 DDR）：卡在 TB 从机握手（`got=000000`），非 DUT 问题，但**该并发场景从未在真机验证**。

**引擎结构遗留说明**：`blit_dma` 仍是"一读一写"通道。混合通过**两次顺序读突发**（先 dst 背景进 `bg_buf`，再 src 前景进 `fifo`）在同一读端口完成，因此 `axi_read_mux` 与 SoC AXI 主口**无需增加通道**。代价是每元素两次读带宽；若将来要冲更高元素数，可考虑给引擎加第二读端口并同步扩 `axi_read_mux`（改仲裁时必须保证扫描输出不被饿死、且不中途改已接受 burst 的归属）。

## 待用户修改（工程/IP/引脚，需 GUI 操作）

1. ~~像素时钟改 25.175 MHz 以获得严格 60 Hz~~ **已由 720p 改造取代**：现在 27 MHz 基准 → 74.25 MHz 像素时钟，输出 **真 1280×720@60**（严格 60.000）。相关改动已落在 `riscv_hdmi.peri.xml`（`pll_hdmi` + `clk_27m` 引脚 `GPIOL_P_10`）与 `riscv_hdmi.sdc`，**若在 GUI 里重新 Generate Interface 需确认这些值不被覆盖**。
2. **接入板载 4 个按键做游戏输入（进行中）**：板载按键引脚（据 `01_Ti60F225_Key_led_osc_demo/LED_8bit_Test.peri.xml`）是 **`GPIOL_07 / GPIOR_22 / GPIOR_21 / GPIOL_03`**。当前已接入 **KEY1/KEY2/KEY3 = `GPIOR_22 / GPIOR_21 / GPIOL_03`**（`key_i[0..2]`，顶层 mux 进 `soc_gpio`，KEY0 被复位占用），KEY3 为 `soc_gpio[?]` 之外的独立端口。要改成别的键位只需在 Interface Designer 调整 `key_i` 的 `gpio_def`。
3. ~~物理 HDMI 实拍~~ **已完成（2026-09-13）**：接显示器实拍确认画面正常（精灵乱码已修，见"踩坑记录"）。

## 版本控制 / 远端

- 本地 Git 仓库已初始化，分支 `main`。`.gitignore` 只忽略构建/仿真/运行产物（`outflow/`、`work_syn/`、`work_pnr/`、`work_dbg/`、`work_pt/`、`ooc/`、`tests/work/`、`firmware/build/`、`logs/`、`*.ppm`、`*.vcd`、`*.qdb`、`*.qtl`、`*.wlf` 等），源码/约束/脚本/官方 BSP/IP 全部入库（约 532 个文件）。
- 远端：`origin` = https://github.com/nbstarhkc/QianSai_RISC-V_FPGA.git（**PRIVATE**，默认分支 `main`）。推送账号为 `gh` 已登录的 `nbstarhkc`，凭据走 Windows 凭据管理器。
- 远端为私有仓库；工程内含易灵思官方 Sapphire IP 生成码、BSP 与驱动（`ip/soc/`、`embedded_sw/`、`bsp/`），私有状态下无再分发暴露风险。
- 提交/推送仅在用户明确要求时执行。

## 源码边界：编译文件 vs 死代码 vs 厂商代码

**真正参与编译的 RTL（`riscv_hdmi.xml` 中列出的 22 个文件）**：
`blit_dma.v`、`pixel_operator.v`（2026-09-13 新增）、`ddr3_example_top.v`、`ddr3_controller/ddr3_parameter.vh`、`ddr3_controller/ddr3_top.v`、`ddr3_controller/local_bus_ctl/local_bus_ctl.v`、`ddr3_controller/memory_bus_ctl/memory_bus_ctl.v`、`ddr3_controller/axi4_bus_ctl/axi4_bus_ctl.v`、`ddr3_controller/phy_ctl/{ddr_mpr_rdlvl,ddr_phy_if,phy_ctl,ddr_phy_wrcal,ddr_phy_rdlvl_dqs,ddr_calibration_ini,ddr_phy_wrlvl}.v`、`rtl/common/simple_dual_port_ram.v`、`ddr3_controller/common/efx_fifo_v2.3/efx_fifo_wrapper.v`、`ddr3_controller/lb2_axi_clk.v`、`video_scanout.v`、`axi_read_mux.v`、`hdmi/dvi_encoder.v`、`hdmi/encode.v`，外加 `ip/soc/`（`include` 参数）与 `ip/soc/soc.v`（IP `soc`）。

**死代码已于 2026-09-11 清理**：`rtl/` 现恰好等于上面 21 个工程文件（43→21），删除 22 个文件、约 17446 行。已删内容（均经"构建可达集合 + 模块名全仓引用"双重确认无引用）：
- `rtl/common/Ddr_Read.v`、`rtl/common/Ddr_Write.v`：第三方（Richard Zhu，2021）DDR PHY 读写通路，依赖的 `Ddr_Ctrl_Sc_Fifo`/`SC_FIFO`/`Calc_Data_ChkSum` 本仓库**无定义**，无法编译。
- `rtl/memory_test/`（含 `common/`，16 个文件）：DDR 压力测试，无引用。
- `rtl/common/efx_fifo_v2.3/`：与工程实际使用的 `rtl/ddr3_controller/common/efx_fifo_v2.3/efx_fifo_wrapper.v` 重复。
- `rtl/ddr3_controller/axi4_bus_ctl/axi_upsizer.v`、`rtl/ddr3_controller/common/simple_dual_port_ram.v`：未在工程清单（后者与 `rtl/common/simple_dual_port_ram.v` 重复）。
- `rtl/define.v`：定义 `RISCV_SOFT_JTAG`，但顶层用 `` `ifdef SOFT_JTAG ``，拼写不匹配，且无 `include` 引用。

保留未删：`bsp/include/soc.dts`（0 字节，SoC IP 生成产物，删它可能影响 BSP 重生成，无害故留着）。
清理前请知悉：删除只动 `rtl/` 下未被编译的文件，`ip/`、`bsp/`、`embedded_sw/` 的生成/厂商代码均未触碰。

**厂商/生成代码（可读性低，不必逐行审计）**：
- `rtl/ddr3_controller/*` 除 `ddr3_parameter.vh` 外全部是易灵思**加密**源码（`Encryption begin/end` 包裹）。
- `ip/soc/soc.v`（约 1.6 MB）：由 `efx_ipmgr` 生成，内含 EfxSapphireSoc、BmbToApb3Bridge、BmbUartCtrl、BmbClint 等；`ip/soc/ipm/*.pickle` 为生成缓存。
- `bsp/`、`embedded_sw/`：易灵思官方 BSP/驱动/示例（coremark、dhrystone、memTest）。**实际固件是独立的**：`firmware/main.c` 只 `#include "soc.h"`（取地址宏），并不使用 `bsp.h`/`print.h`/`uart.h` 等；`print_full.h`、`semihosting.h`、`freertosHalConfig.h`、`compatibility.h` 均未被固件引用。

## 已知环境/配置问题

**0. 【重要，2026-09-14】板上可能跑的是「旧比特流」——表现为右侧脏条 + 开机自检 FAIL=0x101**
**症状**：开机自检在 `ST bledge extra` 一步硬失败（`BLT err op=3 src=0x300000 dst=0x0017d320 wh=0x20x0x20 ssds=0x800x0xa00` → `FAIL=0x101`），而该矩形**完全合法**；引擎寄存器 dump（`hw.c` 的失败路径新增）回读到的 `cfg_*` 与传入参数**逐字一致**、`ddr_ready=1`。同时用户报告**右侧脏条仍在**。
**根因**：FPGA 里跑的**不是 `outflow/` 里那份比特流**。本板 Flash 里固化的是 **2026-09-12 之前的旧设计**（早于 `axi_bridge_128` 宽度桥）。USB 链路掉线/枚举变动后器件可能从 Flash 重新配置，于是跑回那个"128 位主口不认窄传输"的旧版本 —— 这**同时**解释了两件事：引擎把合法矩形判为非法（旧版 bounds/接口行为不同），**以及右侧脏条**（正是桥要修的那个像素损坏，且在右缘列最明显）。
**判据（本轮实测）**：重新 JTAG 烧写 `outflow/riscv_hdmi.bit` 后，**开机自检立刻全绿**、全宽审计 `orphan=0/wrong=0`。所以**遇到"引擎拒绝合法矩形"或"右侧脏条"，第一步不是改代码，而是先重烧 `outflow/riscv_hdmi.bit`**。
**教训**：
- 固件只等 `V(4)&4`（video enabled），**不校验分辨率/设计版本**，所以哪怕跑的是旧比特流也会正常启动并出图 —— 这种"能跑但不对"最难查。可考虑在自检里加一条设计版本寄存器（如读某个 IP ID）来主动发现。
- **`outflow/riscv_hdmi.bit` 与 Flash 内容可能不一致**；`run_on_board.py` 在烧写前只比文件时间戳，查不出"器件里是什么"。
- 诊断这类问题时，**引擎错误路径必须 dump 回读的 `cfg_*` 寄存器**（已加），才能区分"配置没写进去"和"检查器拒绝了合法值"。

**另外修掉的两个固件缺陷（2026-09-14）**：
- **单字符移动键把玩家夹到"屏幕"范围**：`handle_input` 里 `a/d/w/s` 直接改坐标后，曾把 `player_x/y` 夹到 `W/H`（640×360）——这是**相机引入前**的残留。地图是 1280×1280，玩家本该走遍全图，被这样夹会**卡在地图左上角**。已删除这四行（函数末尾的**地图范围**夹取本来就会执行，掩码路径 `apply_key_mask` 也按地图夹），实测按键可走到 `x=1264`（地图右缘）。**这类"相机改造后没同步的旧夹取"是复用旧代码时最容易被忽略的一类 bug。**
- **自动躲避（autopilot）默认开启会抢操作**：`auto_dodge()` 原为**无条件**每帧调用（无人在场时保命用），但手动游玩时会**和键盘抢方向盘**。新增全局 `auto_dodge_on`（**默认 0**），`main.c` 改为 `if(auto_dodge_on && ...)`，串口/按键 `O` 可切换并把状态显示在横幅上。展台无人值守时按 `O` 打开即可。

**同时修掉的两个 RTL 潜在缺陷（2026-09-14）**：
- **`axi_bridge_128` 读 FIFO 越界**：`rf_wp/rf_rp` 是 **4 位**（0..15），而 `rf_mem` 只有 **8 项** —— 高负载下指针会索引 8..15 **越界**（Verilog 未定义；低位恰好别名到同一批槽位，占用量≤8 时"碰巧能用"）。已把 `RF_DEPTH` 改为 **16**，与指针位宽一致（多 128 B 缓冲，代价可忽略）。
- **开机自检暂存与 Boss 贴图重叠**：`ST_SRC/ST_DST` 原在 `0x310000/0x311000`，落在 64×64 Boss 贴图 `0x30E000..0x311FFF` **内部**，每次开机都把 Boss 下半张图覆盖掉。已移到 `0x320000/0x330000`（仍在引擎 DMA 窗口内）。**教训：新增/移动 tile 槽位后要复核所有 DDR 区间的重叠，包括自检暂存。**

**审计工具的两个盲区（已修，2026-09-14）**——这两个盲区正是"审计报 0 但用户看得到脏条"的原因：
- **只扫 `x=32..W-33`**：贴屏边的竖条（尤其**右缘**）**根本不在审计范围内**。已改为**全宽 `x=0..W-1`**，并新增**按列统计 orphan**、报告 `worst_col`/`worst_col_orphans`，竖条可直接读出来。
- **把 `BGCOL` 一律当合法**：这是"背景曾是单色填充"时代的残留。现在滚动地形**覆盖每个世界像素**，所以屏幕上的 `BGCOL` 只能意味着**没画到**（stale），该行已删。

**1. 调试器向导报 `FileNotFoundError: debug_profile.wizard.json`（2026-09-11 发现）**
`riscv_hdmi.xml` 的 `<efx:debugger>` 段为 `auto_instantiation=on` + `profile=debug_profile.wizard.json`，但该文件**从未存在**（git 历史中也没有）。Efinity 的 `efx_run.py::check_and_set_auto_dbg_mark_dbg` 仅当 `os.path.isfile(profile)` 为真才启用自动插入；本项目实际是 GUI/`dbg_auto` 流程把该路径直接传给 `efx_dbg.DbgWizard`，打开即崩：
```
FileNotFoundError: .../riscv_hdmi/debug_profile.wizard.json
```
设计里**没有任何 `mark_debug` 属性或调试核**（`outflow/debug_profile.mark_debug.json` 的 `selected_nets` 为空），故最稳做法是把 `auto_instantiation` 改为 `off`（或补一个有效 profile）。约 20:08 的 `--flow compile` 能成功，是因为文件缺失时 `debug_profile` 保持 None、不触发调试步骤。

**已于 2026-09-11 修复**：`riscv_hdmi.xml` 的 `auto_instantiation` 由 `on` 改为 `off`（`profile` 名保留，与官方 demo 的关法一致）。用 Python 复刻 `efx_run.py` 的 `check_and_set_auto_dbg_mark_dbg` 与 `ProjectMeta.IsDebuggerEnabled` 验证：两者均返回不启用，GUI 调试流程与 `compile`/`dbg_auto` 都不会再碰缺失的 profile。

**官方 demo 的做法（供参考）**：`C:\Users\31212\Desktop\Ti60F225_DemoBoard_v4` 下 17 个工程含 `<efx:debugger>` 段，规律是 `auto_instantiation=on` 一定配有真实存在的 `debug_profile.wizard.json`（内含 `debug_cores` + 绑定 `selected_nets` 到具体信号，如 17_uart_demo 抓 `rx_data/rx_valid/rxd`）；不想要调试器时改为 `off`（如 01_key、05_lvds、07_csi2dsi），profile 名可原样保留。**不存在"on 但文件缺失"的合法状态**——那正是本工程原来报错的原因。若将来要启用调试，需用 GUI 的 Debugger Wizard 生成 profile（选中要观测的信号），而不是手写。

**3. 启动 Efinity 报 `Failed to bind to address 127.0.0.1:60342`（2026-09-12，环境问题，与工程无关）**
现象：GUI 启动时 `Starting Efinity IP Manager RPC Service...` → `Error in Starting IPM RPC Server. Failed to bind to address 127.0.0.1:60342` → `IP Manager RPC Server Not Connected.`；此时 `efinity.exe` 对 60342 一直 `SYN_SENT`，而 `netstat` 显示 60342 **无人监听**。

根因：Efinity 每次启动用 `efinity_plugin/IpmRpc.py::get_free_port_number()`（`bind(("127.0.0.1",0))` 取临时端口）**动态**选 IPM gRPC 端口，没有固定端口配置；本次选中的 60342 落在 **Windows 保留（excluded）TCP 端口区间 `60334–60433`** 内，普通程序 bind 被拒（WSAEACCES），于是"无人占用却绑定失败"。保留区间由 Hyper-V/WSL2/HNS 产生（本机装有 WSL2 Ubuntu-24.04，`hns`/`vmcompute`/`winnat` 在运行）。`netsh int ipv4 show excludedportrange protocol=tcp` 可见多条 `57970-58069`、`60234-61133` 等区间。之前 6 次启动都成功（选到了未保留端口），故属偶发。

处理：
- 立即可用：**关掉并重启 Efinity**，会重新随机选端口，通常立刻恢复（无需管理员）。或在**管理员** PowerShell 里 `net stop winnat && net start winnat` 让 HNS 重排保留区间（会短暂中断 WSL/Docker 的网络）。
- 影响面：只影响 GUI 的 IP Manager（Generate IP / IP 设置）。`scripts/build_fpga.ps1` 走 `efx_run.bat` 批量流程、**不启动 ipm_server**，故编译出 bit 不受影响；本项目 soc IP 已生成，日常编译无需 IPM。


**2. 脚本曾硬编码 `D:\Efinity`，本机 Efinity 装在 `E:\Efinity`（2026-09-11 已修复）**
原先 `open_project.cmd`、`build_fpga.ps1`、`build_firmware.ps1`、`run_on_board.py` 都写死 `D:\Efinity\...`，而该机器上 `D:\Efinity` 不存在。现已全部改为读 `EFINITY_HOME` / `EFINITY_RISCV_TOOLCHAIN` 环境变量（见上一节）。

## 约定与注意

- **【铁律】只改了 C 代码就绝不要跑综合布线**：`riscv_hdmi.bit` 里的固件是**开机 RAM 初值**，而 CPU 从片上 RAM 执行、**JTAG 能直接写该 RAM**。所以改 C 的正道是 `scripts/dev.py`（编译 1.4 s + JTAG 写 0.5 s ≈ 2 s），**不要重跑 `build_fpga.ps1`（3–5 min）**；只有改了 RTL/IP/引脚/时钟才需要整包编译。**判据**：`git status` 里只有 `firmware/*.c|h` 变动 → 用 `dev.py`。（此条曾反复被违反，写死在约定里。）
- 不手写 CPU 内核；官方 IP 保持 Efinity 生成流程。
- 固件不得超（OCR 128 KiB − 4 KiB 余量），当前由 `build_firmware.ps1` 按模板几何自动校验；帧呈现地址只允许 FB0/FB1；DMA 地址限定 `0x00100000..0x003FFFFF`，COPY 不可重叠。
- 读通道仲裁改动必须保证扫描输出不被饿死，且不得中途改变已接受 burst 的归属。
- 跨时钟域沿用现有方式：持数据握手 + 同步器 + 双端口 RAM；时序报告不等于完整 CDC 签核。
- 日志里可能出现旧机器绝对路径（`C:\Users\Eren_change\...`），换机/重生成 IP 时留意。
- 汇报现状要区分：仿真通过 / 板上计数 / 物理显示器实拍，三者不可互相替代。

**完整 VS 蓝图与素材源（2026-09-13 深夜调研）**：GitHub API 按语言+许可过滤证实——"完整 + C + 宽松许可"的现成 VS 类仍不存在（c-blob 186★ 无许可禁用；MIT 的 SurviveAmongZombies 已克隆至 `reference/survive-among-zombies/`，单武器骨架+可复用 MIT 素材：crystals 蓝绿宝石、particles 01-07、弹丸爆炸帧；vs_in_c 极简）。实现蓝图取自两个宽松许可参考的并集：sentaur-survivors（Apache：Dart 直线飞刀 / Raven 环绕鸟 / Schnitzel 投掷爆炸 / Starfish 环形弹 四武器共存 + WeaponManager + Cooldown/Damage/ProjectileCount 全局升级 + 武器独立等级路径）+ SurvivorsStarterKit（MIT：minion/warrior/mage/archer/boss 五种敌人 + shooting/floating_sphere/spirit_water/lifesteal 拾取物 + 伤害粒子 + 血条）。固件按此蓝图实现，代码自研。

**完整 VS 套件上板验证（2026-09-14 凌晨）**：模块化固件 21.3 KB（hw/render/game/main 四文件），全流程 PASS，EFX_RAM10 210/256、0 负 slack。`game_shell --load --observe` 自动抓帧 + 识图迭代验证：升级三选一面板（红标题/青提示/光标块）、匕首扇形弹幕、敌方红子弹（弓手/法师远程开火）、敌人染色变体、宝石/宝箱掉落、命中粒子、TIME 计时——全部在实帧中确认；HW 58 fps、underflow=0、axi_errors=0、升级草稿自动选择正常（level 6 时 upg=5）。过程中修掉两个真 bug：game_shell BMP 写入器 R/B 字节序（画面红蓝互换的假象，游戏本身无误）、拾取贴图生成时心/磁铁被宝箱形状覆盖。已知小瑕疵：TIME 秒数无前导零、心/磁铁新贴图尚待自然掉落帧确认。

**内存访问优化轮（2026-09-14，720p，板上实测）——本轮把"减少内存访问"从猜测变成数字**。

先量化，再动手：固件里已埋好**分类引擎计量**（`cost_bg/cost_enemy/cost_copy` 与调用次数，每相经串口上报，`dev.py` 自动打印；用 `scripts/analyze_uart.py` 可按 cap 分组看）。**入手第一件事必须是跑一次 `dev.py --observe 25` 看三类占比**，否则会优化错对象。首测（26 实体）**背景 = 引擎时间的 79%**（448K/帧、66 次 fill），敌人仅 78K——**背景才是主要开销，不是精灵**。

**修掉一个让 Demo 只剩 1/15 人口的 bug（最重要）**：刷怪门的信号用错了。门限是"帧周期的 96%"，但被比较的 `load_peak` 跟踪的是**帧周期本身**（`cpf_frame`），而主循环 vsync 锁定，该值恒为帧周期的 ~101%（实测 1,692,396 vs 1,666,667）——**门永久关闭**，人口从 24 一路衰减到 `MIN_ENEMY`=10 并停在那里（实测 60 s：26→10）。修法：**改用"每帧真实工作量"**（`work_peak`，帧首到 present 前的那次 cache flush，`main.c` 测、`game.c` 用）+ **迟滞**（78% 关、66% 开，避免在门限上抖动）。为什么不能用引擎忙周期：高人口时引擎只占整帧 ~40%，**CPU 侧 400+ 次阻塞 blit 才是另一半**，只看引擎永远不关门（实测：只改引擎信号时人口冲到 200 上限、fps 塌到 34）。修后 **194/194 相 59 fps、硬件零丢帧**。

**三项真优化（均板上实测，改动只在固件）**：

1. **背景同色横向合并**：相邻同色格合并成一次 fill（`render.c` 的 `bg_emit`）。引擎按行发 burst，64 宽格 = 每行 64 字 burst，合并的 128 宽 = 每行一次 128 字 burst——**像素不变、burst 减半**。背景 **448K→358K 周期/帧（−20%）**，fill 次数 66→54。
2. **精灵只画墨迹包围盒**：开机 `measure_tiles()` 从贴图数据**实测**每张的不透明包围盒，只画该矩形。像素级等价（边距是透明/键控色，正是引擎本就跳过的写条件），但省掉大量空搬运——**宝石墨迹仅 6×11/1024、子弹 16×16、小兵 32×20**。全部 15 张合计 **13696/18432 = 省 26%**；常用的小兵 −38%、子弹 −75%、宝石 −94%。**关键：包围盒由数据现测，重新生成美术也不会失效**（手写常量会）。
3. **burst cap 32→128**：见"已验证/现状"的判决改写，背景再 −14%，underflow 仍为 0。

**净效果（3 分钟无人值守，板上）**：同屏 **181 实体 / 141 敌人**（旧纪录 180/108，但旧纪录是在坏门控下测的、人口靠 `--grab` 前的偶发冲高），**194/194 相 59 fps、硬件 0 丢帧、underflow=0、axi_errors=0**，`AUDIT orphan=0 wrong=0`（182 实体时）。引擎时间从"背景独大"变为 **bg 349K / enemy 361K / copy 59K** 三分。

**精确丢帧统计（新增，勿再只看 fps 均值）**：`fps` 是 60 帧平均，零星丢帧会被抹平。现在用扫描输出的 `V(0x14)` SCAN_FRAMES 计数：`present()` 每帧消耗恰好 1 个 vsync，**每相统计 `sc_delta` 与 `fdrop`**，真实帧率 = 3600/`sc_delta`。三个**已知的、非故障的**丢帧来源要区分开：① **发串口报告那一帧必然丢 1 个 vsync**（~450 B @230400 约 20 ms > 16.67 ms），已用 `skip_drop_once` 排除，否则每相都报假"1 丢帧"；② **请求抓帧的那一相丢几百帧**（实测 634）——`send_frame()` 阻塞 ~10 s 推 230400 字节，是诊断固有代价，`--grab` 后那一相不作数；③ **软件基线相**（真 29.7 fps，设计如此）。**实测硬件稳态相全部 `sc_delta=61`（59.02 fps）且 `fdrop=0`。**

**修掉软件基线沿用旧相机（任务 3.3 的有效性）**：`draw_world(fb,1)` 的纯 CPU 路径在加入相机后**没有跟着减 `cam_x/cam_y`**，导致 HW/SW 两条路径画**不同场景**（SW 把实体按世界坐标画，多数出屏），屏上帧率对比其实在比两件不同的事。修法：把"背景由哪些矩形构成"抽成**唯一实现** `bg_emit()`（硬件走 `fill_rect`、软件走 `bg_fill_sw` 适配器），并让两条路径共用同一对 `SX/SY` 相机宏。修后 SW 基线画出与硬件**同一场景**（相机跟随、玩家居中，已回传帧确认）。

**修掉 HW/SW 切换键根本不存在（任务 3.3）**：文档一直写"`s`/`t` 切 HW/SW"，但 `mode` 是 `main.c` 的局部量，**只有开机自动标定会改它，没有任何按键能切**（实测按 `t`/`s` 永不回到软件模式）。修法：把 `sw_mode` 提升为全局（`game.c` 定义、`game.h` 声明），`game.c` 的输入处理加 `t`/`T` 取反，`main.c` 的 `mode` 全部改为 `sw_mode`。**实测**：跑起来后按 `t` 确实进入软件模式（SW fps 随人口升高而降到 19–29）、再按回到硬件（59）。**教训：文档里的操作说明也要实机验证一遍，不能只信继承下来的描述。**

**新增/改动脚本**：`scripts/dev.py`（快速回路；新增 `--boot` 抓开机自检、`--keys` 定时按键以单次跑完 cap 轮换、`--send/--send-at`、精确丢帧与 `peak` 打印）、`scripts/analyze_uart.py`（新，按 cap 分组汇总一相一份报告）、`scripts/load_firmware.py`（新，只做 JTAG 写 RAM）。**`--boot` 的存在理由**：开机自检在复位后 1 秒内打完，`--observe` 才 attach 就必然错过，必须**先开串口再加载**。

**（历史）前一轮优化与识图闭环（2026-09-14）**：HUD 文本改为缓存、变化才重绘（每字符 ~64 次 CPU 访存，多数帧跳过）；ELEM 显示实时实体数。**串口提速 230400（分频 54）——注意 Sapphire UART 公式是 100MHz/(8×div)，不是 16×**（div107→115200 可交叉验证；27 会跑成 463K）。识图闭环修掉 3 个真 bug：BMP 写入器 R/B 字节序、拾取贴图形状互相覆盖、**环绕刃无 on_screen 防护**——玩家贴底边时刃出屏，落点写进贴图 ROM 区并与源贴图重叠，被引擎重叠保护拒绝导致 FAIL=0x101 冻结（该保护同时避免了一次贴图 ROM 踩踏）。blit() 失败路径已仪器化（op/src/dst/wh/ssds 现场 dump），后续再遇 FAIL 一跑便知。**注**：该轮曾报"同屏 180 实体@58fps"，但那是在刷怪门信号错误（见上）的状态下测的，人口靠抓帧前的偶发冲高，不代表稳态；本轮修门后的 181/141 才是真实闭环稳态。


**输入系统 v2（2026-09-14）**：PC 伴侣工具改用 GetAsyncKeyState 轮询真实按键状态，状态变化即流式发送 `'*'+4bit 方向掩码`（L/R/U/D），固件 `apply_key_mask()` 每帧平移——替代 OS 键盘自动重复的单步跳帧，60fps 丝滑移动、响应 ≤20ms。键位调整：**S=向下**（直觉），HW/SW 切换改到 **T**；终端直连时 X 或 S 均为下、S 仍保留切换。板载 **KEY1=左/菜单上、KEY2=右/菜单下、KEY3=确认**（GPIO0 bits2:0 低有效，KEY0 引脚被复位占用；顶层新增 key_i 端口 mux 进 GPIO0 读口，peri.xml 加 key_i 三键带上拉）。验证：串口直读玩家坐标（`px=`/`py=` 已入相位报告），按住左 2.5s px 320→142 ✓。遗留：TIME 前导零已修；玩家可能仍偶见升级菜单频繁（曲线已放缓 +8/级、上限 299、自动确认 2.5s）。

**美术全面替换（2026-09-14）**：固件不再使用 ecs-survivors 的 GPL 素材。新增 `scripts/make_sprites.py`（Pillow）：从 `art/src/` 的免费授权源图生成 `firmware/sprites.h`——Kenney Topdown Shooter 角色（**CC0**：survivor_gun=玩家、zombie=小兵、soldier=战士、hitman=弓手、robot=法师、manold=Boss 底图，64×64 LANCZOS 缩到 16×16）+ SurviveAmongZombies（**MIT**：绿水晶=经验宝石、蓝色能量弹=玩家弹丸）。每个敌人原生化双变体（alpha 供 op=3、键控供 op=2）。移速 16→6 px/帧（SPEED 升级 +4，上限 14）。boot 贴图生成相应简化（不再有染色变体）；TILE_ENEMY_K 地址保留未用。源图入库 `art/src/` 以便复现。

**survivors-roguelike-kit-1.7.zip 调研与决策（2026-09-13）**：`C:\Users\31212\Desktop\riscv_hdmi\survivors-roguelike-kit-1.7.zip`（65 MB）经解析为 **Unity 6（6000.0.23f1）完整工程**，**MIT 许可**（Copyright (c) 2026 Roo-Roo-Roo）——许可宽松，机制/数据可合法移植（保留版权声明）。构成：288 个 `.cs`（约 1 MB）、106 MB 美术（怪物图集单张 3937×3937、玩家为 **Unity 2D 骨骼动画** `.anim` 含 `Body/bone_1` 旋转曲线）、70 prefab、37 scene、DOTween/Addressables/TMP/Localization/InputSystem 等包。可移植的**玩法数据**（YAML 纯文本，已可读取）：
- **敌人 28 种**（`DataSO/Enemy/`）：HP/Speed/Attack/AttackCD 齐全，含 3 档（小怪 / StrongMonster / Boss 6 种如 Crow/Fairy(HP10000)/FlameDancerFairy/FrostCrystalFairy/PinkFairy/CrystalHealerFairy）。
- **攻击技能 9 种**（`DataSO/Skill/AttackSkill/`，含 Velocity/Duration/CD/Damage/Amount/Area 与 10 级 UpgradeAttribute）：BothSide / Bouncing / Chain / CircularAttack / CircularMotion / FourCorner / InsideScope / Random / ToNearest。
- **属性升级 14 种**（`DataSO/Skill/AttributeSkill/`）：Amount/Area/Armor/Cooldown/Curse/Duration/Greed/Growth/HPMax/Magnet/Might/MoveSpeed/Recovery/SkillSpeed —— 比现有固件的 8 种多 6 种。
- **角色 3 个**（Assassin/Fighter/Mage）、关卡 select + stage 波次时间表（SpawnSet 的 Count/StartTime/EndTime，如 Bat 60–360s）。
- **Buff 3 种**：Burn(DoT 3/s×3.1s) / Freezing / Slow(50%×3s)。
- 玩家基础属性表 `PlayerStat`（HP100/Might100/…/Level1）、经验曲线 `ExpConfig`（base100 +50/级）。
**硬约束**：Unity 工程本身**在裸机 RV32IM + 128 KiB RAM 上无法运行**（无 OS/运行时/libm、106 MB 美术装不下）；"保留所有内容"只能落地为**玩法数据与机制自研重写为 C**（合法，MIT）+ **美术全量重采样为板端图集**（32×32，骨骼动画需烘帧或退化为静态图）。
**当前状态**：2K 显示链路改造（含 128 位 SoC 主口、27 MHz PLL、960×540+2× 放大、32×32 精灵图集与全部地址/速度同步）**已完成并通过仿真与全流程综合**；**survivors kit 的玩法内容扩展（9 技能/14 属性/28 敌人/3 角色/关卡/Buff）尚未开始**——这是下一步工作，需在现有模块化固件（game.c/render.c/hw.c/main.c）上扩展，并在 `game_shell --load --observe` 识图闭环下迭代验证。技能移植按 `Scripts/System/Skill/{Skill,Sport,SkillCast}` 的结构分拆为"轨迹（Sport）× 释放方式（Cast）"，与现有 4 武器（瞄准/环绕/环形/投掷）可对齐扩展。
