> 历史快照：包含已失效的地址、构建步骤和玩法描述。当前操作以工程根目录 AGENTS.md、README.md 为准。

# riscv_hdmi 交接文档（2026-09-14）

> 面向新会话。读完这一份就能接手，不需要之前的对话历史。
> 所有"已验证"均有板上实测或仿真证据；"待办/未验证"已明确标注。
> **最近一轮（"减少内存访问"优化）已完成并板上验证，结论见 §7 与 §8.1。**

---

## 最新进行中：64 KiB OCR / Flash / DDR 分层（2026-09-14）

用户已生成 64 KiB SoC IP。平台已改用 DDR 应用镜像、OCR 1.6 KiB 启动器、OCR 热点代码复制与 JTAG→DDR 快速热重载。详细地址、脚本、队列寄存器见 AGENTS.md 顶部“当前优先架构”。旧下文的 128 KiB/整份应用嵌入 bitstream 说明已被本节覆盖。
已板测 DDR 下载和执行、缓存一致性、SPI JEDEC；已完成 64 KiB+命令队列 FPGA 全流程，资源 RAM182/256。Flash 应用（60148 B）和 FPGA 配置（796308 B）两区独立读回一致；JTAG 恢复游戏配置后 OCR bootloader 从 Flash 读出 60116 B 应用进入 DDR，启动自检全零，queue=1，约59 fps，fdrop/underflow/axi_errors=0。证据：logs/flash_boot_uart.log、logs/flash_20260914_123841/。物理断电/CRESET 冷启动尚未验证。
原始游戏目标仍为 `../survivors-roguelike-kit-1.7.zip` 全量内容还原，目前原工程数据/源码已阅读，尚未完成 9 技能/14 属性/28 敌人/3 角色/关卡内容的移植，不可声称游戏已完整。

## 1. 任务与硬件

2026 全国大学生嵌入式芯片与系统设计竞赛·易灵思 FPGA 赛道
**赛题二《基于 RISC-V 与 FPGA 异构架构的 2D 图形渲染加速引擎》**。

- 器件：**Ti60F225**，速度等级 **I3**（`riscv_hdmi.xml` 里 `device name="Ti60F225"`）。
- 板：Ti60F225-DK 类开发板，三个有源差分晶振 **25M / 27M / 50M**；27M 走 GCLK，手册明确"**可用于常用视频参考时钟**"。
- 关键器件上限（`ti60-ds-v3.8.pdf` Table 46 / Table 62）：
  - HSIO LVDS **半速模式上限 1500 Mbps**（全速 1000）。
  - PLL **VCO 必须落在 2200–5500 MHz**。
  - 块 RAM 256 × 10 Kbit（≈320 KB），DSP 160。
- DDR3：**MT41J128M16JT-125**，16 位，最大 800 Mbps/引脚 → 约 1.6 GB/s。
- 板载 FT4232H，**只有 JTAG + UART** 接到 FPGA；Flash 为 GD25LQ64，**固化必须用 `SPI Active using JTAG Bridge`**（直连 "SPI Active" 会报 `No serial flash detected`）。

## 2. 当前架构

```
CPU(Sapphire RV32IM @100MHz, 64KiB 片上RAM) --APB--> blit_dma --(32b AXI)--> axi_bridge_128 --(128b)--> axi_read_mux --> SoC io_ddrMasters_0 --> DDR3
CPU --APB 换帧--> video_scanout --(128b AXI 读, 经同一 mux)-->
                 video_scanout --双行缓存 + 2x 放大--> dvi_encoder/encode --> TMDS --> HDMI
```

- **官方 Sapphire IP 不自实现**，由 Efinity 生成在 `ip/soc/`（`soc.v` 等）。
- 顶层 `rtl/ddr3_example_top.v`。

### 显示链路：720p60（2026-09-14 最新）

- 输出 **1280×720@60**，CEA-861：H 1280/110/40/220 = **1650**，V 720/5/5/20 = **750**，两同步均正极性。
- 像素时钟 **74.25 MHz** → **严格 60.000 Hz**，TMDS **742.5 Mbps**。
- **内部渲染 640×360**，`video_scanout` 对每个源像素 2× 整数放大（`x[0]/y[0]` 选择）。32×32 精灵屏上呈 64×64。
- **为什么不是 1080p60**：TMDS = 10×像素时钟，1080p60 需 **1485 Mbps = 器件上限 1500 的 99%**，余量仅 1%。实测在该速率下会出现**精灵边缘细竖条 + USB 链路掉线**。720p60 只要 742.5 Mbps（正好是官方 HDMI 例程的速率），余量翻倍。**这是本板可被信任的最高模式。**
- PLL：`pll_hdmi` 27 MHz 基准，`M=1/pre=1/post=1`，`FB=110` → VCO **2970 MHz**；`slow=2970/40=74.25 MHz`、`fast=2970/8=371.25 MHz`。
  （Efinity 公式，源码 `Efinity/pt/bin/common_device/pll/pll_utility.py`：本地反馈 `VCO = ref × M × (post × FB_div) / pre`）

### 相机 + 滚动世界（2026-09-14）

- **玩家固定显示在屏幕正中**，世界在其下滚动（用户明确要求的效果）。
- 所有实体存**世界坐标**；`draw_world()` 绘制时减去 `cam_x/cam_y`。
- 世界 **40×40 个 64px 格 = 1280×1280 px**；相机夹取保证视野不出图。
- 背景是**程序化地形**：每格颜色由世界格坐标哈希得到（草地/枯草/泥土/岩石/水域），无需瓦片美术，每格一次被裁剪的 `fill_rect`。
- 敌人**围绕当前视野外缘**刷出。
- 屏幕上可见的**方块状色块边界就是地图格子**，不是渲染缺陷。

## 3. 地址与寄存器地图

DDR（引擎 DMA 窗口 **0x00100000..0x003FFFFF**，3 MiB）：

| 区域 | 地址 | 说明 |
| --- | --- | --- |
| FB0 | `0x00100000` | 640×360×4 = `0xE1000`，STRIDE=**2560** |
| FB1 | `0x00200000` | 同上 |
| 精灵图集 | `0x00300000` | 15 个槽 × 4096 B（见 `game.h` 的 `TILE_*`） |
| 自检暂存 | `0x00310000` | 开机自检的 scratch |

- **APB 基址 `0xF8100000`**；`apb_paddr[15:8]==0x01` → 视频寄存器（`0xF8100100`），否则搬运寄存器。
- **Blit**：`00` ID=`0x424c5431`；`04` 状态{ddr_ready,error,done,busy}；`08` 控制(bit0 start)；`0c` op(1=Fill,2=Copy,**3=Blend**)；`10` src；`14` dst；`18` width；`1c` height；`20` src stride；`24` dst stride；`28` color；`2c` cycles；`30` pixels；`34` error_code；**`40` key；`44` flags(bit0=键控)**；`48` burst 上限（固件开机设 **128**）。
- **Video**：`00` ID=`0x56494431`；`04` 状态{locked,pending,enabled}；`08` NEXT_BASE；`0c` PRESENT；`10` FRONT_BASE；`14` SCAN_FRAMES（**精确丢帧统计用它**）；`18` UNDERFLOW_LINES；`1c` AXI_ERRORS；`20` FETCHED_LINES。
- 调试邮箱 `0xF900FE00`。串口 `SYSTEM_UART_0_IO_CTRL`，分频 54 → **230400**（Sapphire 公式 `100MHz/(8×div)`，**不是 16×**）。

## 4. 构建 / 下载（**最关键的一节**）

环境变量（必须先设）：

```powershell
setx EFINITY_HOME "E:\Efinity"
setx EFINITY_RISCV_TOOLCHAIN "E:\RISCV\toolchain\bin"
```

### 4.1 快速回路（**改 C 代码只用这个，~2 秒**）

CPU 从片上 RAM `0xF9000000` 执行，而 **JTAG 能直接写该 RAM**，所以固件改动**完全不需要重跑 FPGA 全流程**。

> **【铁律】只改了 C 就绝不要跑综合布线。** 判据：`git status` 里只有 `firmware/*.c|h` 变动 → 用 `dev.py`；只有 RTL/IP/引脚/时钟变了才 `build_fpga.ps1`。这一条曾被反复违反（为改 C 跑整包约 20 次），务必先看改动类型。

```bash
# 一条命令：编译 -> JTAG 写内存 -> 观察串口（Git Bash；PowerShell 把 cmd //c 换成 cmd /c）
cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\dev.py --observe 25"
```

`scripts/dev.py` 选项：

| 选项 | 作用 |
| --- | --- |
| （默认） | 编译 + 加载 + 观察 `--observe` 秒串口 |
| `--grab` | 额外回传一帧存 BMP 到 `logs/frames/dev.bmp` |
| `--run-seconds N` | **抓帧前先让板子跑 N 秒**（人口爬升后再看） |
| `--boot` | **先开串口再加载**，抓开机自检（`observe` 才 attach 必然错过） |
| `--keys=40:C,70:C,100:C` | 观察期内定时按键（单次跑完 burst cap 轮换） |
| `--send X` / `--send-at N` | 加载后立刻/延时发字符 |
| `--no-build` | 只重载现有 `blit.bin` |
| `--out PATH` | 指定 BMP 路径 |

实测耗时：**gcc+objcopy ~1.0 s，JTAG 加载 ~0.5 s**。对比 FPGA 全流程 **3–5 分钟**。
（2026-09-14 实测本轮把固件从 56608 B 增到 57524 B，仍在 128 KiB 预算内。）

**必须经 `setup.bat`**：直接调 `E:\Efinity\python311\bin\python.exe` 会因缺 `PYTHONHOME` 报 `No module named 'encodings'`。Git Bash 下用 `cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\dev.py ..."`。

### 4.2 只编固件

```bash
.\scripts\build_firmware.ps1     # 产出 firmware/build/blit.bin，并刷新 3 处 RAM 初始化文件
```

### 4.3 完整 FPGA（**只有改 RTL/IP/引脚/时钟时才需要**）

```bash
.\scripts\build_fpga.ps1         # 内部先跑 build_firmware.ps1，再 efx_run --flow compile
```

> **铁律**：重新 Generate IP 会覆盖 RAM 初始化文件，**必须先跑 `build_firmware.ps1` 再编 FPGA**，否则上电无 UART 无 HDMI（2026-09-12 事故实证）。

### 4.4 效率经验（避免重复踩）

- 别用 `sleep 5` 轮询等构建；用 `run_in_background: true` 让命令后台跑，完成时自动通知。
- 别为只改 C 而重跑 FPGA（我此前浪费了约 20 次）。
- 别反复用 `--load` 重烧 2.5 MB 比特流；用 `dev.py` 直接写 RAM。
- 抓帧回传走 UART（`FRM2` 分带协议，640×360 分 5 带、每带独立校验和）。

## 5. 验证工具

| 工具 | 用途 |
| --- | --- |
| `scripts/board_window.py` | **键盘窗口（输入专用，不回传画面）**：双击 `Play.bat` 即玩；只在自身获焦时转发按键 |
| `scripts/dev.py` | **快速回路**：编译+加载+观察/抓帧 |
| `scripts/load_firmware.py` | 只做 JTAG 写内存（`dev.py` 的加载部分） |
| `scripts/game_shell.py` | 仅文件式验证：`P` 整帧回传存 BMP + 脚本化跑；**玩游戏用 `board_window.py`，别同时跑** |
| `scripts/run_on_board.py` | JTAG 烧比特流 + 串口采集 + 验收判据 |
| `scripts/build_firmware.ps1` / `build_fpga.ps1` | 固件 / 整包 |
| `scripts/make_sprites.py` | 从 `art/src/` 生成 `firmware/sprites.h` |
| `scripts/analyze_uart.py` | 把 `dev.py` 的串口捕获**按 burst cap 分组**汇总（一行一相一份报告） |
| `scripts/board_window.py` + `Play.bat` | **键盘窗口 + 双击入口**：输入专用、不回传画面；`Play.bat` 自动找装好 tkinter+pyserial 的 Python |
| `scripts/update_constraints.py` | 从 `outflow/*.pt.sdc` 生成 `riscv_hdmi.sdc` |

**OpenOCD**：`E:\Efinity\debugger\openocd\bin\openocd.exe`，配置模板见 `dev.py` 生成的 `logs/dev_load.cfg`。

### 仿真（Vivado xsim，`E:\xilinx\Vivado\2019.2\bin`）

```bash
cd tests/<dir> && xvlog -sv ../../rtl/<file>.v ../tb_<name>.sv && xelab -debug typical tb_<name> -s s && xsim s -runall
```

**V2019.2 约束**：必须有 `` `timescale ``；**不支持变量位选**（`x[i*8 +: 8]` 里的 `i` 非常量会报错）；不支持函数返回值后直接位选；不支持块内声明 `integer`。

现有 TB：`tb_blit.sv`、`tb_blit2.sv`（黄金模型+随机压力）、`tb_bridge.sv`、`tb_bridge_wr.sv`（**带写反压**）、`tb_video720.sv`、`tb_mux.sv`（未通过，见 §8）。

## 6. 已验证结论

### 板上（720p 时代，实测）

- **720p60 出图正常**，`orphan=0`、`wrong=0`、`underflow=0`、`axi_errors=0`。
- **相机+背景地图效果正确**（回传帧确认：玩家居中、地形格铺满、敌人分布合理）。
- **本轮优化后（2026-09-14）稳态：181 实体 / 141 敌人 @ 59 fps，194/194 相零丢帧**（精确统计，见 §6b）。引擎时间 **bg 349K / enemy 361K / copy 59K**。
- **软件基线现在画同一场景**（修复相机遗漏后），慢是设计使然（实测 ~29 fps）。**`t` 键可实时切换 HW/SW**（2026-09-14 实测生效；SW fps 随人口升高降到 19–29）。
- 开机自检全绿（见 `dev.py --boot`）：`copy24/copy20u/fill24/edge/edge_extra/bledge_extra/blend32 bad=0`；cache 探针 `stale=ff112233` / `fresh=ff445566`（正确展示 D-cache 危害）。
- **审计已改为全宽扫描**（2026-09-14）：`AUDIT total=0 / orphan=0 / wrong=0 / worst_col=0 / worst_col_orphans=0`，**在 241 实体高负载下**（旧版只扫 `x=32..W-33`，屏边竖条不在范围内）。
- **注意**：以上结论是在**重新 JTAG 烧写 `outflow/riscv_hdmi.bit` 之后**取得的；此前器件跑的是旧比特流（见 §7 第一条）。**JTAG 烧写是易失的**——若掉电后问题复现，说明 Flash 里仍是旧设计，需按 AGENTS.md 用 `SPI Active using JTAG Bridge` 更新 Flash。

### 6b. 验收指标怎么读（重要）

- **不要只看 `fps` 均值**：它是 60 帧平均，零星丢帧会被抹平。现在用扫描输出 `V(0x14)` SCAN_FRAMES 统计**每相 `sc_delta` 与 `fdrop`**，真实帧率 = `3600/sc_delta`。硬件相应全部 `sc_delta=61`（59.02 fps）。
- **发串口报告那一帧必然丢 1 个 vsync**（~450 B @230400 ≈ 20 ms > 16.67 ms），固件已用 `skip_drop_once` 排除，否则每相都报假"1 丢帧"——**看到"每相恰好丢 1"就是测量噪声，不是渲染问题**。
- **请求抓帧（`P`/`--grab`）的那一相会丢几百帧**（实测 634）：CPU 在 `send_frame()` 里阻塞 ~10 s 推 230400 字节。这是诊断的固有代价，`--grab` 之后别拿那一相判断帧率。
- 软件基线相 `sc_delta=121`（真 29.7 fps）是**预期**，别当成故障。

### 仿真

- `tb_video720.sv`：**920,881 像素 0 错**、`underflow=0`、hsync 40 / vsync 5 行、2× 放大正确。
- `tb_bridge_wr.sv`：写路径在**写入反压**下 4 车道 × 长度 1..20 **全部通过**。
- `tb_blit.sv`：8 组黄金模型全绿（含非对齐起点）。`tb_blit2.sv`：60 组随机压力 0 错。
- Efinity 全流程 **map/interface/pnr/pgm 全 PASS**。

## 7. 已修复的 Bug（都值得记住）

**！！！最先看这条：右侧脏条 = 板上跑的是旧比特流（2026-09-14）**
用户报"右侧脏条还在"。排查发现**器件里跑的不是 `outflow/riscv_hdmi.bit`**，而是 **Flash 里 2026-09-12 之前的旧设计**（早于 `axi_bridge_128` 宽度桥）。证据链：开机自检在 `ST bledge extra` 硬失败 `FAIL=0x101`（`op=3 dst=0x17d320` 这个矩形其实完全合法），失败路径 dump 出的 `cfg_*` 回读值与传入参数**逐字一致**，说明不是"没写进去"而是"跑的硬件不认"。**重烧 `outflow/riscv_hdmi.bit` 后自检立刻全绿、全宽审计 0 错。** 右侧脏条正是宽度桥要修的那个像素损坏。
**判据：遇到"引擎拒绝合法矩形"或"右缘脏条"，先重烧 `outflow/riscv_hdmi.bit`，再改代码。** 成因很可能是 USB 掉线/枚举变动后器件从 Flash 重新配置。固件只等 `V(4)&4`、**不校验设计版本**，所以旧比特流也能正常启动出图（"能跑但不对"，最难查）。

**审计工具曾有两个盲区（已修）** —— 这正是"审计报 0、用户却看得到脏条"的原因：
- 审计**只扫 `x=32..W-33`**，贴右缘的竖条**根本不在范围内**。已改**全宽扫描**并新增 `worst_col`/`worst_col_orphans`（按列统计 orphan），竖条可直接定位。
- 审计把 `BGCOL` 一律当合法（背景曾是单色填充的残留）。现在滚动地形覆盖每个像素，屏幕上的 `BGCOL` 只可能是**没画到**；该豁免已删。

**另外两个真缺陷（2026-09-14 一并修）**：
- **`axi_bridge_128` 读 FIFO 越界**：指针 `rf_wp/rf_rp` 是 4 位（0..15）而 `rf_mem` 只有 8 项 → 高负载时索引 8..15 **越界**（Verilog 未定义，低位别名"碰巧能用"）。`RF_DEPTH` 已改 **16**，与指针位宽一致。
- **开机自检暂存压住 Boss 贴图**：`ST_SRC/ST_DST` 原在 `0x310000`，位于 64×64 Boss 贴图 `0x30E000..0x311FFF` **内部**，每次开机覆盖 Boss 下半张。已移到 `0x320000/0x330000`。

0. **刷怪门信号用错，Demo 只剩 1/15 人口**（2026-09-14，本轮最重要）
   门限是"帧周期的 96%"，但被比较的 `load_peak` 跟踪的是**帧周期本身**，而主循环 vsync 锁定，该值恒为帧周期的 ~101%（实测 1,692,396 vs 1,666,667）→ **门永久关闭**，人口从种下的 24 衰减到 `MIN_ENEMY`=10 并停住（实测 60 s：26→10）。
   **修法**：门控信号改为**每帧真实工作量** `work_peak`（帧首到 present 前那次 cache flush；`main.c` 测、`game.c` 用），并加迟滞（78% 关 / 66% 开）。**为什么不能用引擎忙周期**：高人口时引擎只占整帧 ~40%，CPU 侧 400+ 次阻塞 blit 才是另一半（实测只改引擎信号时人口冲到 200 上限、fps 塌到 34）。
   **教训**：反馈门的输入必须真的反映"要被限制的那件事"；被 vsync 锁定的周期量永远不能当负载信号。

0b. **软件基线没跟着相机走 + HW/SW 切换键根本不存在**（2026-09-14，两条都影响赛题任务 3.3）
   (a) 加入相机后只有硬件路径减了 `cam_x/cam_y`，`draw_world(fb,1)` 仍按世界坐标画 → 两条路径画**不同场景**，对比在比两件不同的事。修法：背景矩形生成抽成唯一实现 `bg_emit()`（硬件 `fill_rect` / 软件 `bg_fill_sw`），两条路径共用同一对 `SX/SY`。
   (b) 文档一直写"`s`/`t` 切 HW/SW"，但 `mode` 是 `main.c` 的局部量，**只有开机自动标定会改，没有按键能切**（实测按 `t`/`s` 永不回软件模式）。修法：`sw_mode` 提升为全局，`game.c` 加 `t`/`T` 取反。**实测按 `t` 确实进入 SW（fps 随人口降到 19–29）、再按回 HW（59）**。
   **教训：文档里的操作说明也要实机验证一遍。**

0c. **手动游玩被抢方向 + 按键把玩家夹进地图角落 + 窗口"怎么点都显示没聚焦"**（2026-09-14）
   (a) `auto_dodge()` 原本**无条件**每帧调用（为无人值守保命），手动玩时会和键盘抢操作。新增全局 `auto_dodge_on`（**默认 0**），`O` 键切换（横幅显示 AUTO DODGE ON / MANUAL）。无人值守展台按 `O` 打开。
   (b) `handle_input` 里 `a/d/w/s` 改完坐标后把 `player_x/y` 夹到 **`W/H`（屏幕 640×360）**——这是**相机引入前**的残留；地图是 1280×1280，被这样夹会**卡在地图左上角**。已删（函数末尾的地图夹取本来就会执行）。实测按键可走到 `x=1264`。
   (c) **键盘窗口焦点检测写错**：`winfo_id() == GetForegroundWindow()` **永不成立** —— Windows 上 Tk 的 `winfo_id()` 是**客户区子窗口**，而前景窗口是**带边框的顶层窗口**（实测 `0x580586` vs `0x28070e`），表现为**"怎么点都显示没聚焦"**。修法：改用**前景窗口 PID == 本进程 PID**；需要顶层句柄时用 `GetAncestor(winfo_id(), GA_ROOT)`。同时 ctypes 调 Win32 **必须声明 `restype=c_void_p`**（否则 HWND 截成 32 位），并用 `AttachThreadInput` 抢一次前台焦点，双击即玩。
   (d) 窗口的方向显示原写成 `U`/`R`（上/右），**看起来像"按 D 变成了 R"**（`R` 还是固件的重开键）。已改为箭头 `D  ->` / `W  ^`。**实测四方向掩码 `{1:A左,2:D右,4:W上,8:S下}` 本身是对的**（D +408 / A −1248 / S +1017 / W −1248）。

1. **SoC 的 128 位主口不认窄传输**（重要）
   板端自检铁证：拷 24 个已知字，**只有索引 0,4,8,12,16,20 对（每第 4 个）**，18/24 错；改成"右对齐"结果**一模一样** → 该端口**忽略 `awsize`、每拍固定前进 16 字节**。
   **修法**：引擎保持 32 位 SIZE=2，新增 `rtl/axi_bridge_128.v` 做 32↔128 转换。
   **教训：仿真 TB 的 AXI 从机按规范写，发现不了真实 IP 的这类偏差；加宽总线后必须在板上用"已知数据自检"验证。**

2. **宽度桥写路径在 DDR 写反压时重复计拍**
   原实现允许"发出的同一拍也接收下一个 beat"，导致 `w_recv` 多计一次 → **burst 内固定位置的一个 16 字节字被破坏**，表现为**精灵上一条竖条**。
   **修法**：重写为**先收满整个 16 字节字、再发**（gather-then-present），杜绝重叠竞态。`tb_bridge_wr.sv` 专门验证（原 TB 从**从不反压 W**，因此漏检）。

3. **`LOAD_LIMIT` 未随分辨率缩放**
   640×480 时代的 1,050,000 在 960×540 下**低于无敌人时的基线负载**，刷怪门**永久关闭** → 场上只剩掉落物，**看起来像画面卡死**。
   **修法**：从帧预算推导（`FRAME_CYCLES = 100MHz/60Hz = 1666667`）。并加了 `MIN_ENEMY` 人口下限兜底。

4. **控频门限用"平滑负载"滞后** → 60/30 fps 反复跳
   平滑值在人口激增时跟不上，门关得太晚，**负载冲过 16.67 ms 死线**。
   **修法**：改用**每帧真实周期**（`tick()` 差值）做门控。修后 22/22 相位稳定 59–60 fps。

5. **背景改为滚动地图后，脏区擦除变成纯浪费**
   地图每帧重绘视野内**每个像素**，单独擦除一遍毫无意义。**已删除**整套 dirty-cell 机制。

6. **精灵素材的低 alpha 碎点 / LANCZOS 振铃**
   源图自带 alpha∈1..95 的散点（实测 slime 17 个），缩放后被涂成**紧贴精灵的孤岛**；`ALPHA_FLOOR=40` 清不掉 alpha=50 的。
   **修法**（`make_sprites.py`）：① 缩放**前**做**连通域清理**，只留最大连通块；② `ALPHA_FLOOR` 40→**96**，缩放后清残余。

7. **CPU 读帧缓存必须失效 D-cache**
   CPU 走 D-cache，引擎直写 DDR。**实测：CPU 写入 ff112233、引擎覆写 ff445566后，CPU 仍读到 ff112233**。
   所以**所有回传/审计在读 DDR 前必须 `sync_cache()`**（`0x500f`，官方 `vexriscv.h` 的 `data_cache_invalidate_all()`）。此前未加，导致多轮诊断结论无效。

## 8. 待办 / 未解决

### 8.1 【已完成】减少内存访问（2026-09-14 本轮工作）

**方法**：先量化再动手。固件已埋分类计量（`cost_bg/cost_enemy/cost_copy` + 调用次数，每相经串口上报，`dev.py` 打印、`analyze_uart.py` 按 cap 分组）。首测（26 实体）**背景 = 引擎时间的 79%**，敌人仅 21% —— 优化对象是背景，不是精灵。

**三项优化（改动只在固件，无需重综合）**：

| # | 优化 | 机制 | 实测效果 |
| --- | --- | --- | --- |
| 1 | 背景同色横向合并 | 相邻同色格合并成一次 fill（`bg_emit`）；引擎按行发 burst，合并后每行一次 128 字 burst 而非两次 64 字 | 背景 448K→**358K** 周期/帧（−20%），fill 66→54 |
| 2 | 精灵只画墨迹包围盒 | 开机 `measure_tiles()` 从贴图数据**实测**不透明包围盒，只画该矩形（像素级等价：边距正是引擎本就跳过的透明/键控像素） | 15 张合计省 **26%** 像素；小兵 −38%、子弹 −75%、宝石 −94% |
| 3 | burst cap 32→128 | 旧"只能 32"的结论只对 1080p 成立（扫描读是 720p 的 2.25 倍），720p 重测后 128 最优 | 背景再 −14%，underflow 仍 0 |

**净效果（3 分钟无人值守，板上实测）**：同屏 **181 实体 / 141 敌人**、**194/194 相 59 fps、硬件 0 丢帧、underflow=0、axi_errors=0**，`AUDIT orphan=0 wrong=0`。引擎时间从"背景独大"变为 **bg 349K / enemy 361K / copy 59K** 三分。

**仍可做的候选**（按收益/风险排序，供后续）：
1. **让引擎支持"批量指令"**：一次 APB 命令画多个精灵，消除 CPU 侧 100+ 次阻塞往返。**收益最大，但要改 RTL**（现在 CPU 侧已占整帧 ~60%，这是最贵的部分）。
2. **背景改预渲染纹理**：把地形烘到图集，用 1 笔 COPY 画整屏（现为 54 笔 fill）。
3. **省掉 blend 的背景读**：若背景可保证为已知纯色，blend 能少读一次（现每元素读两次）。
4. 降低 `copy` 类开销（本轮 copy 仅 59K，优先级低）。

**注意**：`work_peak` 是门控信号，改动画路径后要重新看它的分布（`dev.py` 会打印 `peak`）。

### 8.2 其他

- `tb_mux.sv`（扫描输出与另一个 master 并发读 DDR）**未跑通**，卡在我的 TB 从机握手（`got=000000`，扫描输出拿不到数据）。不是 DUT 问题，但**这个并发场景从未在真机上验证过**。
- **`god_mode=1`**（玩家无敌 + 青色护盾框）**仍是诊断/展台值，正式演示前需决定是否关掉**。关掉后护盾框与审计里针对它的豁免会自动失效（代码按 `god_mode` 分支）。`ENEMY_CAP` 已收敛为 `MAX_ENEMY`=200（原 260 高于数组界，永远绑不住），刷怪门限已统一为 `LOAD_LIMIT`(78%)/`LOAD_LIMIT_LO`(66%) 一对，旧的 `LOAD_LIMIT_HI` 已删。
- AGENTS.md 的 720p/相机/地址/时钟/门控/本轮结论**均已同步**。
- **git 全部改动未提交**（`firmware/*.c`、`rtl/*.v`、`ip/soc/*`、`riscv_hdmi.peri.xml` 等均为 modified/untracked）。提交前需按 AGENTS.md 约定同步文档。

## 9. 重要约定（来自 AGENTS.md）

- 不手写 CPU 内核；官方 IP 保持 Efinity 生成流程。
- 帧呈现地址只允许 FB0/FB1；DMA 地址限定 `0x100000..0x3FFFFF`；COPY 不可重叠。
- 读通道仲裁改动必须保证扫描输出不被饿死，且不得中途改变已接受 burst 的归属。
- **汇报现状必须区分：仿真通过 / 板上计数 / 物理显示器实拍**，三者不可互相替代。
- **burst cap 的判决已改写（2026-09-14，720p 实测）**：旧"一律 32，调大就饿死扫描输出"**只对 1080p 成立**（那时扫描读 960×540，是 720p 的 2.25 倍）。720p 重测：cap 32→bg 439K、**128→376K（−14%）**、256→362K，**三者 underflow 全 0**；cap 256 实测 fps 掉到 55，故**默认取 128**（固件开机写 `0x48`），`C` 键可运行时轮换复核。**教训：任何"实测过"的结论都绑定了当时的配置，换分辨率后要重测。**
- 素材许可：当前用 Kenney Topdown Shooter（**CC0**）+ SurviveAmongZombies（**MIT**）；**不得再用 ecs-survivors 的 GPL 素材**。

## 10. 关键文件

| 文件 | 作用 |
| --- | --- |
| `rtl/ddr3_example_top.v` | 顶层：CPU/DDR/引擎/扫描输出/HDMI 互联 |
| `rtl/blit_dma.v` | 引擎 v2：读/写双引擎 ping-pong，32 位 AXI(SIZE=2)，burst 上限 `0x48` |
| `rtl/pixel_operator.v` | 三级流水 ARGB 像素运算（Fill/Copy/Blend + 键控） |
| `rtl/axi_bridge_128.v` | **32↔128 位宽度桥**（SoC 主口不认窄传输，必须有它） |
| `rtl/axi_read_mux.v` | 扫描输出与引擎的读仲裁（128 位，透传 `size`） |
| `rtl/video_scanout.v` | 720p60 输出 + 640×360 源 2× 放大，行预取、双行缓存 |
| `rtl/hdmi/dvi_encoder.v`、`encode.v` | TMDS 8b/10b |
| `firmware/game.h` | 全部几何/地址/常量（含 `FRAME_CYCLES`）、共享类型与原型、`tile_crop` 声明 |
| `firmware/render.c` | 字体、**`bg_emit`（背景唯一实现）**、**`measure_tiles`/`draw_tile`（墨迹包围盒）**、软件基线、相机+背景地图、HUD、审计与分类计量 |
| `firmware/game.c` | 模拟、武器、升级草稿、输入、**闭环刷怪（读 `work_peak`，含迟滞）** |
| `firmware/hw.c` | UART、blit 驱动、缓存失效、分带回传 |
| `firmware/main.c` | 启动、贴图上传、开机自检（含 cache 探针）、主循环、**`work_peak` 门控信号与精确丢帧统计** |
| `riscv_hdmi.peri.xml` | 引脚/PLL/LVDS（`pll_hdmi` 27MHz→74.25/371.25） |
| `riscv_hdmi.sdc` | 时序约束（由 `update_constraints.py` 生成） |
| `scripts/make_sprites.py` | 图集生成（连通域清理 + alpha 阈值） |
| `scripts/analyze_uart.py` | 把 `dev.py` 的串口捕获按 burst cap 分组汇总 |

---

## 11. 立刻可复现的命令

**玩游戏**：双击工程根的 **`Play.bat`**（自动挑一个装了 tkinter+pyserial 的 Python），或 `python scripts/board_window.py`。**纯键盘输入，不回传画面**；画面看 HDMI 显示器。

**改 C 代码**（所有命令都要经 `setup.bat`，否则 `No module named 'encodings'`）：

```bash
# 1) 最常用：改完 C 代码，编译+加载+看指标（~2 秒 + 观察时长）
cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\dev.py --observe 25"

# 2) 只重载现有二进制、不编译
cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\dev.py --no-build --observe 25"

# 3) 看开机自检（必须先开串口，所以用 --boot）
cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\dev.py --boot --observe 0"

# 4) 3 分钟长测 + 按 cap 汇总
cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\dev.py --observe 180"
cmd //c "call E:\Efinity\bin\setup.bat >nul 2>&1 && E:\Efinity\python311\bin\python.exe scripts\analyze_uart.py"

# 5) 只有改了 RTL/时钟/引脚才需要（3–5 分钟）
.\scripts\build_fpga.ps1
```

**验收一次成功长什么样**（板上实测基线，用来对账）：`fps` 全 59、`underflow max 0`、`axi_errors max 0`、`dropped frames ... total 0`（硬件相）、`alive ≈ 180`、`AUDIT orphan=0 wrong=0`。若看到"每相恰好 1 丢帧"是串口报告本身的开销（见 §6b），不是故障。
