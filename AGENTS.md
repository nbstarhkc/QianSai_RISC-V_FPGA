# 项目记忆：riscv_hdmi

本文件是 ZCode 在本工程的项目级指令/记忆。开工前先读它，再读 `README.md` 与相关源码。

> **维护约定（重要）**：本文件需随工程实时更新。每当发生下列变化，必须在同一次工作里同步修订本文件，不要等到用户提醒：
> 架构或数据流调整、新增/删除模块或文件、寄存器/地址/时钟变化、构建或烧录流程变化、验证结论变化（仿真/时序/板上/实拍）、完成度评估变化、约定或注意事项变化、版本控制与远端变化。
> 记录状态要标明日期，并区分"已验证"与"待确认"。

## 目标（赛题二）

2026 全国大学生嵌入式芯片与系统设计竞赛·易灵思 FPGA 创新设计赛道
**赛题二《基于 RISC-V 与 FPGA 异构架构的 2D 图形渲染加速引擎》**。

题目出处：桌面 `efinix.pdf`（选题指南，赛题二在第 7–9 页）。器件手册：桌面 `ti60-ds-v3.8.pdf`。
提示词里说的"各种 demo"在 `C:\Users\31212\Desktop\Ti60F225_DemoBoard_v4`（官方例程与原理图，非本工程源码）。

题目要点（用于对照完成度）：
- 基础：硬件 BitBlt 引擎解析"操作类型/源/目的/宽/高"指令；支持 Block Copy 与 Solid Fill；标准 VGA/HDMI 时序 ≥640×480@60Hz；突发传输 + 内部 FIFO；CPU 用 C 驱动配寄存器并做双缓冲防撕裂；Demo 需在屏上对比"纯软件 CPU 渲染 vs 硬件加速"的帧率。
- 高阶：硬件 Alpha 混合（前景×α + 背景×(1−α)）、颜色键控去背（跳过透明色）、高负载互动游戏 Demo 并挑战稳定 60 FPS 下的同屏精灵数量极限。

## 系统架构

单颗 Ti60F225 上：官方 Sapphire RISC-V 软核（RV32IM、100 MHz、片上 4 KiB RAM）跑裸机 C，通过 APB 下发指令；自定义加速器读/写 DDR3 帧缓存；扫描输出模块逐行取 DDR 并经 TMDS 编码送到板载 HDMI TX。

```
CPU(Sapphire) --APB--> blit_dma(Fill/Copy) --AXI写--> DDR3
CPU --APB换帧--> video_scanout --AXI读--> axi_read_mux <--AXI读-- blit_dma
DDR3 --AXI--> SoC/DDRC；video_scanout --> 双行缓冲 --> dvi_encoder/encode --> TMDS --> HDMI TX
```

顶层 `rtl/ddr3_example_top.v` 把 CPU、DDR、加速器、扫描输出、HDMI 连在一起。官方 Sapphire IP 由 Efinity 2026.1 生成在 `ip/soc/`，**不自实现 CPU 内核**。

## 关键文件

| 文件 | 作用 |
| --- | --- |
| `firmware/start.S`、`firmware/main.c` | 裸机程序：启动、**弹幕游戏逻辑 + 硬件/软件双渲染路径 + 屏上帧率对比 + 串口上报** |
| `firmware/link.ld` | RAM 起始 `0xF9000000`，**128 KiB**（2026-09-12 OCR 扩容后）；顶端 512 B（`0xF901FE00`）留给调试邮箱，栈向下生长 |
| `rtl/blit_dma.v` | **Fill/Copy/Key/Blend 引擎**（op=1/2/3/4）+ **批量命令 op=5/6/7**（DDR 描述符表 {src,dst,w,h}×N，一条命令连贴 N 个矩形），APB3 + AXI4 INCR，双块 buffer ping-pong，4 KB 边界拆分，COPY/KEY 禁止源目重叠 |
| `rtl/video_scanout.v` | 640×480 扫描、VBlank 换帧、DDR 行预取、双行缓存、显示状态计数 |
| `rtl/axi_read_mux.v` | 显示读与搬运读仲裁，锁定整个 burst 归属，优先扫描输出 |
| `rtl/hdmi/dvi_encoder.v`、`encode.v` | TMDS 8b/10b 编码（复用官方例程） |
| `riscv_hdmi.xml` | Efinity 工程（顶层 `ddr3_example_top`，IP `soc`） |
| `riscv_hdmi.peri.xml` | 引脚 / PLL / LVDS 配置；`riscv_hdmi.sdc` 时序约束 |
| `tests/tb_video.sv`、`tests/tb_blit.sv` | 扫描输出像素级仿真、**blit Fill/Copy/Blend/ColorKey 黄金模型比对（xvlog/xsim）** |
| `scripts/` | 所有可执行脚本（见下） |

## 目录结构

```
riscv_hdmi/
├─ riscv_hdmi.xml              Efinity 工程（顶层 ddr3_example_top，IP soc）
├─ riscv_hdmi.peri.xml         引脚 / PLL / LVDS 配置
├─ riscv_hdmi.sdc              时序约束（由 update_constraints.py 生成）
├─ EfxSapphireSoc..._symbol{0..3}.bin   4 个 RAM 初始化文件（**必须在工程根**，见下）
├─ rtl/                        21 个参与编译的 RTL（自研 + 加密 DDR 控制器）
├─ firmware/                   自研裸机固件（start.S / main.c / link.ld）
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

**为什么 `EfxSapphireSoc..._symbolN.bin` 有三份拷贝（工程根、`ip/soc`、`ip/soc/source/hardware/netlist`）**：`soc.v`/netlist 里的 `$readmemb("EfxSapphireSoc..._symbolN.bin", ...)` 用**裸文件名**，解析位置不受我们控制。**2026-09-12 事故实证：Generate IP 会把 `ip/soc` 与 netlist 下的模板覆盖成 112 字节默认引导桩，且综合读到的是模板而非工程根的固件拷贝**——17:49 的编译产物上电后 CPU 跑的是空桩、无 UART 无 HDMI。因此铁律是：**Generate 之后必须先跑 `scripts/build_firmware.ps1`（三处同时刷新+写后校验）再编 FPGA**，只更新工程根一份是不够的。同理 `riscv_hdmi.xml`/`.peri.xml`/`.sdc` 是工程文件、`bsp/` 由 `-I bsp\include` 引用，不能移出根目录。

**`scripts/` 内容**：`build_firmware.ps1`（编译固件并写 RAM 初始化）、`build_fpga.ps1`（整包编译）、`open_project.cmd`（打开 GUI 工程）、`run_on_board.py`（JTAG 下载+串口采集）、`update_constraints.py`（从 `outflow/*.pt.sdc` 生成 `riscv_hdmi.sdc`）、`fix_project.py`（调整 xml 中 design_file 顺序）、`inspect_boot.cfg` + `cpu0.yaml`（OpenOCD 查启动邮箱/寄存器，配套使用）。所有脚本都以自身位置推导工程根，从任意目录调用都行。

## 地址与寄存器（改动前务必确认）

DDR（DMA 仅限 `0x00100000..0x003FFFFF`）：
- `0x00100000..0x0022BFFF` 帧缓冲 0；`0x00230000..0x0035BFFF` 帧缓冲 1（各 640×480×4，STRIDE=2560）
- `0x00360000..0x00363FFF` 精灵图集（2026-09-12 起为 7 张 tile：4×16×16 敌人、2×8×8 子弹、1×32×32 玩家；各 tile 行 stride = 宽度×4）

APB 基址 `0xF8100000`；`apb_paddr[15:8]==0x01` 选中视频寄存器（即 `0xF8100100`），否则选搬运寄存器。

- Blit：`00` ID=`0x424c5431`；`04` 状态{ddr_ready,error,done,busy}；`08` 控制(bit0 start, bit1 clear)；`0c` op；`10` src；`14` dst；`18` width；`1c` height；`20` src stride；`24` dst stride；`28` color；`2c` cycles；`30` pixels；`34` error_code；`38` sequence_id；`3c` scratch；`40` key（颜色键，比对 RGB 低 24 位）；`44` flags（bit0=启用颜色键控）。
  - **op 语义**：1=Solid Fill、2=Copy、3=ColorKey、4=Alpha 混合（读回真目标像素）；**5=ColorKey 批量、6=Copy 批量、7=Solid Fill 批量**（2026-09-13 新增）。
  - **op=5/6/7 寄存器语义与其他 op 不同**：`10` src = **DDR 描述符表地址**（4 字对齐，`[0x1000,16MiB)`），`14` dst = **条目数 N**（1..4096，表 = N×16 字节）；`18/1c` w/h 只作条目上限（引擎按条目校验，超出即 `error_code=4`）；`20/24/28/40/44` 照旧（ss/ds/color/key/alpha 整批共用）。描述符条目 4 字：`{src, dst, w, h}`，逐条按单命令同规格校验（含 16 MiB 窗口与源目重叠）。
- Video：`00` ID=`0x56494431`；`04` 状态{locked,pending,enabled}；`08` NEXT_BASE（只允许 **FB0/FB1/FB2**）；`0c` PRESENT(写 1)；`10` FRONT_BASE；`14` SCAN_FRAMES；`18` UNDERFLOW_LINES；`1c` AXI_ERRORS；`20` FETCHED_LINES。
  **两条硬约束（2026-09-14 修 bug 时确立）**：① NEXT_BASE 只接受三个帧缓冲基址，越界写被 `pslverror` 拒绝且不生效；② **present 未 ack（`04`bit1=1）时任何视频寄存器写都被拒绝** —— 固件必须先等 pending 清零再写 NEXT_BASE/PRESENT，写完回读 `08` 校验（丢一次 = 屏幕重复上一帧，表现为移动画面闪烁）。
- 调试邮箱 `0xF901FE00`（2026-09-12 随 128 KiB RAM 扩容从 `0xF9000E00` 搬到 RAM 顶端）：`0x12340001` 启动、`0x600dc0de` 运行中、`0xdead....`/`FAIL=` 失败；后续字放 frame/hw_fps/sw_fps/underflow/axi。`scripts/inspect_boot.cfg` 的 dump 地址同步。
- 串口：`SYSTEM_UART_0_IO_CTRL`，波特率分频 107，115200 8N1（**本机现有板为 COM22，`run_on_board.py` 需 `--port COM22`**）。固件读 UART 接收字节做左右移动输入。

## 时钟

- 输入 `clk_25m` 25 MHz。`clk_100m`（DDR/core 域）、`clk_25m` 像素域。
- 像素时钟 `hdmi_tx_slow_clk` = 25.000 MHz，总时序 800×525 → **59.52 Hz（非严格 60）**；`hdmi_tx_fast_clk` = 125 MHz。
- 官方固定布线有"HDMI 时钟与 DDR 时钟相邻"的耦合警告，不要靠改引脚掩盖。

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

- `scripts/build_fpga.ps1`：先跑 `scripts/build_firmware.ps1`，再 `call setup.bat && call efx_run.bat riscv_hdmi.xml --flow compile`。**显式先调 setup.bat**，因为 `efx_run.bat` 在 `EFINITY_HOME` 已定义时会跳过自举，导致 PYTHONHOME/PATH 未初始化。脚本以自身位置推导工程根（`$PSScriptRoot` 上一级）。
- `scripts/build_firmware.ps1`：用 `EFINITY_RISCV_TOOLCHAIN` 下的 gcc/objcopy 得到 `firmware/build/blit.bin`，再按字节道写成 `EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol{0..3}.bin`，共写入 3 处目录（**工程根**、`ip/soc`、`ip/soc/source/hardware/netlist`）。
- **重新 Generate IP 会覆盖 RAM 初始化文件，之后必须先跑 `scripts/build_firmware.ps1` 再编译 FPGA。**
- **片上 RAM 扩容上限（2026-09-12 实测）**：Ti60F225 块 RAM = 256 × EFX_RAM10（10 Kbit/块，全片 ≈320 KB）。当前设计 OCR 之外固定占用 **80 块**（DDR 控制器 FIFO、I$/D$、行缓冲、寄存器堆等；4 KB 时代总用量 84 块可交叉验证）。OCR 每 4096 字节耗 4 块（1 块/字节道），故 256 KB 需 256 块 → packing 报错 `capacity=256 usage=336` 编译失败；**OCR 实际可设上限 128 KB**（208/256，余 48 块）。Sapphire IP 其余配置（GPIO0 已启用宽度 4、USER_0 中断 IRQ16、APBSlave0 64KB@0xF8100000、DDR AXI4 128 位、SPI0/I2C0 启用但空置）经盘点全部无需改动，IP 变更只动 RAM 一项。
- 烧录：`outflow/riscv_hdmi.bit` 走 JTAG 临时运行（易失，断电即丢）。**固化 Flash 不能选直连 "SPI Active"**——2026-09-12 实测报 `No serial flash detected`：本板 Flash 为 GD25LQ64，挂在 FPGA 配置脚上，板载 FT4232H 只有 JTAG（+UART）接到 FPGA，通用板级配置里 FTDI 的 SPI 通道（interface 1）上根本没接 Flash（官方手册《TI60F225I3-V4 DEMO板软硬件设计说明》2.8 节还注明 AS 直连模式厂方也未验证）。**正确固化方式：Programming Mode 选 `SPI Active using JTAG Bridge`** 烧 `riscv_hdmi.hex`，经 JTAG 由 FPGA 内部桥写 Flash，成功提示 `JTAG2SPI programming done`（手册 p.86-87 的 SoC demo 流程）。本工程固件经 RAM 初始化打进比特流，烧单个 hex 即可，无需官方 bootloader 方案的 logic+firmware 合并流程。**JTAG Bridge 固化已于 2026-09-12 实测跑通**（SPI Active using JTAG Bridge，776 KiB 写入 0x00000000 + 校验通过）。注意烧完后 FPGA 里驻留的是桥接比特流，**必须断电重上电（或按 CRESET 重新配置）才会从 Flash 加载设计**，这是正常现象不是故障。。`scripts/run_on_board.py` 用 `EFINITY_HOME` 定位 `pgm\bin\ftdi_pgm.bat`，缺变量时在 `import serial` 之前就报错。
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
- 综合/布局布线/配置生成通过；`outflow/riscv_hdmi.timing.rpt` **0 条负 slack，最小 +0.026 ns**（混合加入后仍成立）。资源：`EFX_RAM10` 210/256，`EFX_DSP48` 8 + `EFX_DSP24` 6（混合器用 3 个 DSP24 做 8×8 乘）。
- 板上 JTAG 下载成功运行**弹幕游戏 Demo**：161 个同屏元素（64×16×16 敌人 + 96×8×8 子弹 + 1 玩家），全部走硬件 Alpha 混合 + 颜色键控。
- **实测帧率（2026-09-12，COM22，串口计数）**：硬件模式 **59 fps**（受 59.52 Hz 像素时钟 vsync 上限），软件纯 CPU 渲染同场景 **19 fps**，约 3 倍差距；`underflow=0`、`axi_errors=0` 长期稳定。硬件模式每帧引擎忙 ~0.96 M 周期，压在 1.68 M 的 VBlank 预算之下，**同屏元素数已达 vsync 上限**。
- **物理 HDMI 出图已于 2026-09-12 实拍确认**。
- **Demo 已于 2026-09-12 换成真实发布游戏的素材与玩法**。原 `reference/` 里的参考工程要么是半成品 Demo（cgs 系），要么是桌面引擎（taisei 99k 行 + SDL3/freetype/libpng，`crisp-game-lib-portable` 靠 `math.h`/emscripten 且大量浮点，RV32IM 无 FPU 也无 libm）。最终选定 **`ptidejteam/ecs-survivors`**（GitHub，**GPL-3.0**，raylib + flecs ECS，8 MB）：
  - 它是**完整游戏**：`assets/player.png`、`ghost.png`、`dagger.png`（16×16 调色板 PNG，带透明通道）+ 瓦片图集，玩法系统齐全（刷怪、碰撞伤害、经验、升级、回血、冷却）。
  - 渲染接缝干净：全部精灵只经 `draw_entity_with_texture_system()` 一处 `DrawTexturePro`，这正是"把渲染交给 FPGA"的切入点。
  - **素材经脚本提取为 ARGB8888 写入 `firmware/sprites.h`**（`player`/`ghost`/`dagger` 原样，非重绘）。游戏逻辑用定点数在固件内重写（`trig.h` 查表替代 `math.h`），无法直接搬运 5207 行 C++/ECS/raylib 代码。
  - **授权注意（重要）**：ecs-survivors 为 **GPL-3.0**，其素材已并入本工程。若赛题要求代码可闭源分发，需替换这部分素材（真机 Demo 可换成自绘或 MIT 素材）。此点务必在提交材料中说明。
- **元素分工（对应赛题任务 4/5）**：敌人（ghost）走 **`op=3` Alpha 混合**；玩家、匕首弹、经验球走 **`op=2` Copy + 颜色键控**（读流量减半、无乘法，且键控仍给出去背轮廓）。
- **实测（2026-09-12，COM22）**：**58 fps 稳定**、`underflow=0`、`axi_errors=0`；`kills=251`、`level=9`、同屏 `alive≈125`（含 16×16 敌人）。`eng≈0.99 M` 周期，VBlank 预算 1.68 M。
- **刷怪是闭环控频**：以引擎实测忙周期（`load_avg`）驱动刷怪门限（`LOAD_LIMIT`）+ 敌人硬上限 `ENEMY_CAP`，人口自动停在硬件撑得住的数量，而不是写死常量。这是赛题"稳定 60 FPS 下同屏元素极限"的量化答案。
- **无人值守**：内置自动闪避（按邻近敌人排斥向量移动）+ 阵亡后自动重开，展台不会停在游戏结束画面。串口 `a/d/w/x` 手动移动、`r` 重开、`s` 切 HW/SW。
- **两个曾把画面搞花的坑（已修，勿重蹈）**：
  1. **D-cache 写回**：CPU 写的精灵 tile/HUD 像素必须先 `sync_cache()`（`0x500f` 自定义指令，官方 lwip 的 `flush_data_cache` 同款）。普通 `fence` 不清脏行，DMA 与扫描输出会读到旧 DDR，表现为精灵变成纯色光点或贴图不出现。
  2. **轨迹擦除在双缓冲下不成立**：曾试图用"只擦精灵上一帧矩形"替代整屏清屏。双缓冲下第 N 帧画 FB1、第 N+1 帧画 FB0，单一历史位置会擦错缓冲区，陈旧精灵累积成满屏噪点；即便改成每缓冲区各存一份历史，仍会留下框状残影。**已回退为整屏清屏**——32-beat 填充引擎在本负载下能在 VBlank 内完成，实测 underflow=0。
- **长突发填充是回归，勿再引入**：把连续填充的突发从 32 提到 255 会让 DDR 写压力大到饿死扫描输出读，现场表现为屏幕顶部品红 underflow 条。已回退，`chunk` 对所有 op 一律 32 拍上限。

## op=5/6/7 批量命令与 60fps 优化（2026-09-14 凌晨，已上板并固化）

- **RTL**：`rtl/blit_dma.v` 新增 **op=5/6/7**（分别是 op=3/2/1 的批量形态）。一条命令按 DDR
  描述符表（每条目 4 字 `{src,dst,w,h}`，16 字节）连贴 N 个矩形；`10`=表地址、`14`=条目数、
  `18/1c`=条目尺寸上限（逐条校验，越界 `error_code=4`）、其余寄存器整批共用。描述符抓取
  与像素块引擎共用读通道，条目在写引擎排空后启动（错误也只在排空后报，避免冻结 AXI 写通道）。
- **仿真**：`tests/tb_blit_dma.sv` 重写为对齐当前 RTL 并覆盖 op=1..7（旧 tb 引用的是从未提交
  的 8 深环实验信号，无法编译）。用例含混合尺寸/裁剪/条目互相覆盖、op=6 擦除式拷贝、
  op=7 填充与"未填充区保持原值"、以及四类非法条目（dst<0x100000、src>16MiB、表越界 code=1、
  w>2048）的拒绝路径；40 个 32×32 精灵的批量与逐条命令像素一致（引擎周期 97399 ≈ 40×2436）。
  跑法：`tests/run_blit_sim.sh op5_sim.log`（ModelSim，`D:\modelsim_new\win64`）。
- **固件**：`firmware/ecs.c` 每帧记录一张显示列表（`dl_add/dl_flush_run/dl_submit`），
  op/stride/颜色一变就把该 run 写 DDR（`DESCBUF=0x00C00000`）+ `sync_cache()`（`.word 0x500F`）
  + 一条批量命令；绘制顺序与逐条命令版完全一致（故像素不变）。命令数 **406 → 24~51**。
- **顺带修复**：升级菜单 5 个按钮写进 `opts[3]` 越界覆盖 `cam_x/cam_y`（-Warray-bounds 报出）；
  实体池每帧紧凑化（`compact_pools`，含 Pierce/Chain 命中集下标重映射），怪-怪分离从 4.4ms 降到
  0.17ms；FONT/ATLAS 的 stride 固定值改为按含义书写。
- **实测**（COM11，`logs/fps_check.py`）：**alive=94 时 55.0 fps、cmds=51、UF=0、SERR=0**
  （旧版 68 只怪 ~22fps / 406 命令）。遥测加 `upd_us/draw_us/eng_us/e5..e7/n5..n7/p1..p4`。
  当前瓶颈是 op=6 的整屏合成拷贝 4.8MB/帧（引擎有效带宽 ~276MB/s、32 位 AXI），
  下一步应做**带偏移的扫描输出**（世界图不动，只画新露出的条带）或加宽 blitter AXI 数据通路。
- **引擎效率**：开机 `BENCH idle` 实测单条 32×32 blit = 3941 引擎周期（~59 µs），批量每条目
  64 µs —— 批量无逐条目惩罚，省的是提交开销与 CPU 等待；每行 ~123 周期已接近该结构极限。
- **收尾清理**：删除永不触发的 state 4（胜利屏）与上一版遗留未用函数/变量，`-Wall` 无告警；
  串口 `I` 切换的同屏计数仪表保留（默认关闭，演示辅助）。
- **固化**：位流写 flash `0x000000`（675 KiB，`flash_tool.py write 0x0 outflow/riscv_hdmi_flash.bin`，
  从 `riscv_hdmi.hex` 解码）、应用 `0x380000`、图集 `0x400000`，三者回读校验一致；
  `cold_boot_check.py` 复现 `stage map copied len=00040000` + `running application len=0003b714`。
  注意：官方 `flash_tool.py active`（直连 SPI）在本板不可用（FTDI SPI 通道未接 flash），
  必须走 `write`（jtag_bridge）路径。**掉电配置路径尚未经过真实断电验证**（无法远程断电）。

## 两个显示 bug 的根因与修复（2026-09-14，已上板验证）

1. **英文/数字文字背后露出地图底色**：
   `hud_text`/`zh_text` 一律用 `map_restore_screen` 擦底，画在 HUD
   面板/升级菜单盒子上的文字于是把地图
   抠了一块当背景（字模透明像素=颜色键 0
   被跳过，露出背后的地图色）。修复：加
   `hud_bg`，非 0 时改用 `fill_rect` 以该底色铺文字带；
   面板文字用面板色、菜单文字用所在盒子色、
   标题仍用裸地图。
2. **移动时（尤其怪群经过经验条附近）画面闪烁**：
   `video_scanout.v` 的 NEXT_BASE 只放行 FB0/FB1，而固件自幸存者
   分支起就是三缓冲、每 3 帧写一次 `FB2(0x480000)`
   —— 该写被 `pslverror` 拒绝并丢弃，那一帧
   永远不上屏，显示端变成 2-1-2-1 的节奏（应用侧
   计数器看不出来）。修复：RTL 放行 FB2（`tb_video.sv`
   新增 FB2 接受 + 越界基址拒绝 + pending 期间 present
   拒绝三组用例，仿真 PASS）；固件 present 前等
   `pending` 清零（≤5 ms 有界）、写完回读 `V(8)` 确认，
   新增遥测 `vdrop`（应为 0）、`vst`、`sf`（扫描帧计数）。
   实测 vdrop=0、`vst=0x5`（locked+enabled）。位流与应用已重新
   固化（位流写 0x0 时收尾报 `Command timeout`，回读首
   256 KiB 与尾 64 KiB 均逐字节一致，属已知的无害
   收尾超时）。

## 引擎合并评估（2026-09-14）

`demo_runs/rrootage_engine` 那边有一套功能超集的引擎 v2（ADD/MOD/affine +描述符队列）。
评估结论、op 编号冲突、突发策略差异（32 拍 vs 256 拍）与合并工作量估算见
`引擎合并评估_rrootage_v2.md`。**用户已决定：先不合并，等 rrootage 侧验证完再说。**

## 对照赛题二的缺口（当前工作重点）

基础要求已全部达标：指令解析、Copy/Fill、DDR 突发+内部 FIFO、C 驱动、VBlank 双缓冲、640×480 时序。
**高阶三项已于 2026-09-12 实现**：任务 4 硬件 Alpha 混合、任务 5 颜色键控去背、任务 6 高负载游戏 Demo（161 元素 @ 59 fps），见 `blit_dma.v` 的 `op=3` 与 `main.c`。屏上帧率对比（任务 3.3）也已具备：HUD 同时显示 `HW=` / `SW=` 帧率并在两种模式间自动切换。
2026-09-14 追加：批量命令 op=5/6/7 使命令数从 406 降到 ~50，幸存者移植版在 alive=94 时 55fps（详见上一节）。

仍待完善：
1. **严格 60 Hz**：现为 25.000 MHz → 59.52 Hz。demo 的 59 fps 正是被这个 vsync 上限卡住；标准 640×480@60 需 25.175 MHz，改 `pll_hdmi` 输出分频即可，属**需要改 IP/引脚配置的一项**（见"待用户修改"）。
2. **物理按键输入**：游戏左右移动走 UART（`a`/`d`，`s` 切 HW/SW），板载 4 个按键未接入（引脚不是我们的 `soc_gpio`）。要变成完全脱离 PC 的**互动**游戏需改引脚，见"待用户修改"。
   串口输入读法是 `while((U(4)>>24)!=0u) ch=U(0);`——**RX 占用在状态寄存器（偏移 4）的 bit31..24**，数据在偏移 0；不查占用直接读数据会拿到陈旧字节。
3. `dma_irq` 已接 `userInterruptA`，但固件仍清 `mie`/`mstatus` 纯轮询；高负载下可改中断驱动以省 CPU。
4. 物理 HDMI 出图实拍已于 2026-09-12 完成（见“已验证”），不再挂此项。

**引擎结构遗留说明**：`blit_dma` 仍是"一读一写"通道。混合通过**两次顺序读突发**（先 dst 背景进 `bg_buf`，再 src 前景进 `fifo`）在同一读端口完成，因此 `axi_read_mux` 与 SoC AXI 主口**无需增加通道**。代价是每元素两次读带宽；若将来要冲更高元素数，可考虑给引擎加第二读端口并同步扩 `axi_read_mux`（改仲裁时必须保证扫描输出不被饿死、且不中途改已接受 burst 的归属）。

## 待用户修改（工程/IP/引脚，需 GUI 操作）

1. **像素时钟改 25.175 MHz 以获得严格 60 Hz**：Efinity → Interface Designer → `pll_hdmi`。当前 `hdmi_tx_slow_clk` 由 25 MHz 输入经 `multiplier=1, post_divider=1`（总 `/1`）得到 25.000 MHz。要得 25.175 MHz，把 `pll_hdmi` 改为 `multiplier=1007, pre_divider=1, post_divider=1000`（25×1007/1000 = 25.175），改完生成 Interface → 跑 `scripts/update_constraints.py` → 复核时钟域 → 完整编译。（备选：若 PLL 分频阶梯不够细，用最接近的 25.2 MHz。）
2. **接入板载 4 个按键做游戏输入（可选，若需脱离 UART 的互动）**：当前 `soc_gpio[3:0]` 在 `GPIOR_27 / GPIOR_24 / GPIOL_P_12 / GPIOL_P_02`，与板载按键无关。板载按键引脚（据 `01_Ti60F225_Key_led_osc_demo/LED_8bit_Test.peri.xml`）是 **`GPIOL_07 / GPIOR_22 / GPIOR_21 / GPIOL_03`**。若要接入：在 Interface Designer 里把这 4 个 `soc_gpio` 改到该引脚组（或新增 4 个 input 端口），固件再读 `SYSTEM_GPIO_0_IO_CTRL` 数据寄存器判键（通常按下为低）。这一步只动 `riscv_hdmi.peri.xml`/引脚，**不改 SoC IP 功能**（GPIO0 已在 IP 中启用、宽度 4）。
3. 物理 HDMI 实拍：接显示器确认出图与色彩。

## 版本控制 / 远端

- 本地 Git 仓库已初始化，分支 `main`。`.gitignore` 只忽略构建/仿真/运行产物（`outflow/`、`work_syn/`、`work_pnr/`、`work_dbg/`、`work_pt/`、`ooc/`、`tests/work/`、`firmware/build/`、`logs/`、`*.ppm`、`*.vcd`、`*.qdb`、`*.qtl`、`*.wlf` 等），源码/约束/脚本/官方 BSP/IP 全部入库（约 532 个文件）。
- 远端：`origin` = https://github.com/nbstarhkc/QianSai_RISC-V_FPGA.git（**PRIVATE**，默认分支 `main`）。推送账号为 `gh` 已登录的 `nbstarhkc`，凭据走 Windows 凭据管理器。
- 远端为私有仓库；工程内含易灵思官方 Sapphire IP 生成码、BSP 与驱动（`ip/soc/`、`embedded_sw/`、`bsp/`），私有状态下无再分发暴露风险。
- 提交/推送仅在用户明确要求时执行。

## 源码边界：编译文件 vs 死代码 vs 厂商代码

**真正参与编译的 RTL（`riscv_hdmi.xml` 中列出的 21 个文件）**：
`blit_dma.v`、`ddr3_example_top.v`、`ddr3_controller/ddr3_parameter.vh`、`ddr3_controller/ddr3_top.v`、`ddr3_controller/local_bus_ctl/local_bus_ctl.v`、`ddr3_controller/memory_bus_ctl/memory_bus_ctl.v`、`ddr3_controller/axi4_bus_ctl/axi4_bus_ctl.v`、`ddr3_controller/phy_ctl/{ddr_mpr_rdlvl,ddr_phy_if,phy_ctl,ddr_phy_wrcal,ddr_phy_rdlvl_dqs,ddr_calibration_ini,ddr_phy_wrlvl}.v`、`rtl/common/simple_dual_port_ram.v`、`ddr3_controller/common/efx_fifo_v2.3/efx_fifo_wrapper.v`、`ddr3_controller/lb2_axi_clk.v`、`video_scanout.v`、`axi_read_mux.v`、`hdmi/dvi_encoder.v`、`hdmi/encode.v`，外加 `ip/soc/`（`include` 参数）与 `ip/soc/soc.v`（IP `soc`）。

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

- 不手写 CPU 内核；官方 IP 保持 Efinity 生成流程。
- 固件不得超（OCR 128 KiB − 4 KiB 余量），当前由 `build_firmware.ps1` 按模板几何自动校验；帧呈现地址只允许 FB0/FB1；DMA 地址限定 `0x00100000..0x003FFFFF`，COPY 不可重叠。
- 读通道仲裁改动必须保证扫描输出不被饿死，且不得中途改变已接受 burst 的归属。
- 跨时钟域沿用现有方式：持数据握手 + 同步器 + 双端口 RAM；时序报告不等于完整 CDC 签核。
- 日志里可能出现旧机器绝对路径（`C:\Users\Eren_change\...`），换机/重生成 IP 时留意。
- 汇报现状要区分：仿真通过 / 板上计数 / 物理显示器实拍，三者不可互相替代。
