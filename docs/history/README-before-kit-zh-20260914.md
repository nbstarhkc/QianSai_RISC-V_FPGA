> 历史快照：包含已失效的地址、构建步骤和玩法描述。当前操作以工程根目录 AGENTS.md、README.md 为准。

# QianSai_RISC-V_FPGA

RISC-V 控制图像搬运并输出 HDMI

## 从文件夹打开

进入本目录，双击 **`scripts\open_project.cmd`**。它会用已安装的 Efinity 打开 `riscv_hdmi.xml`。

也可以先启动 Efinity，选择 **File → Open Project**，选择本目录的 `riscv_hdmi.xml`。不要直接双击 XML 让 Windows 按默认关联打开，也不要把 `firmware/build/blit.elf` 当作 EDA 工程。

本目录绝对路径：`C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\riscv_hdmi`。

## 现在能看到什么

HDMI TX 接显示器的 HDMI 输入，显示器选择对应输入源。上电后是一段**《吸血鬼幸存者》风格的生存游戏**（"BLOB SURVIVORS"）：

- 角色在场地中自动攻击最近的敌人；敌人（幽灵）从屏幕四边涌入；击杀掉落经验，经验自动被吸引拾取，升级后火力扇面变宽。
- 左上角实时显示 `SCORE / LV / KILLS / HP / ELEM`（同屏元素数）以及 `HW=`（硬件渲染帧率）`SW=`（纯 CPU 渲染帧率）。
- 精灵是**真实发布的游戏素材**——取自开源游戏 `ptidejteam/ecs-survivors`（GPL-3.0）的 `player.png` / `ghost.png` / `dagger.png`，原样转成 ARGB8888，不是自绘图形。
- 默认全硬件渲染，**58 fps 稳定**（受 59.52 Hz 像素时钟 vsync 上限），`underflow=0`、`axi_errors=0`。
- 内置**自动闪避**与阵亡自动重开，可无人值守长时间演示。

串口输入：`a`/`d` 左右、`w`/`x` 上下、`r` 重开、`s` 在硬件与软件渲染间切换对比。

## 硬件加速引擎

`rtl/blit_dma.v` 支持三种操作，由 APB 寄存器下发：

| op | 操作 | 说明 |
| --- | --- | --- |
| 1 | Solid Fill | 纯色填充 |
| 2 | Block Copy | 图像块拷贝（源/目的不得重叠） |
| 3 | Alpha Blend | 读背景 + 读前景，输出 `前景×α + 背景×(1−α)`；可开颜色键控跳过透明像素 |

混合用 DSP 硬件乘法器实现（8×8 乘 3 通道，`x/255` 用移位加近似，无除法器）。颜色键控通过按字屏蔽写选通（`wstrb=0`）实现，被键中的像素完全不改背景。

## 下载与 Flash

| 用途 | 文件 | Programmer 模式 |
| --- | --- | --- |
| 临时运行 | `outflow/riscv_hdmi.bit` | JTAG |
| 掉电保存、上电自启 | `outflow/riscv_hdmi.hex` | SPI Active using JTAG Bridge |

目标器件为 Ti60F225，JTAG ID `0x10660A79`。Flash 镜像已经包含软核启动 RAM 内的 C 程序，无需额外烧录 ELF。

烧录后等待校验成功，再断电重新上电测试 Flash 启动。当前已执行的是 JTAG 临时下载，**未替用户写 Flash**。

串口：板载 FT4232H，115200、8N1、无流控；**本机当前为 COM22**（`run_on_board.py --port COM22`）。每 120 帧输出一次 `HW fps=` / `SW fps=`、`eng=`（引擎每帧忙的时钟数）、`scan=`、`underflow=`、`axi_errors=`。正常时后两项均为零。

## 模块连接

```mermaid
flowchart LR
    CPU[官方 Sapphire RISC-V + C 程序] -->|APB 命令| BLIT[Fill / Copy 引擎]
    CPU -->|VBlank 呈现请求| VIDEO[帧缓存扫描]
    CPU <-->|读写校验| SOC[官方 SoC 总线]
    BLIT -->|AXI 写| SOC
    BLIT -->|AXI 读| MUX[读通道仲裁]
    VIDEO -->|AXI 读| MUX
    MUX --> SOC
    SOC <--> DDRC[官方 DDR3 控制器]
    DDRC <--> DDR[DDR3：图案与双缓冲]
    VIDEO --> LINES[双行缓冲]
    LINES --> TMDS[官方例程 TMDS 编码与 LVDS 串行输出]
    TMDS --> HDMI[板载 HDMI TX]
```

在原 `riscv_blit` 上增加了 `rtl/video_scanout.v`、`rtl/axi_read_mux.v` 和 HDMI TX 接口；TMDS 编码复用资料包彩条例程。

工程中官方 Sapphire IP 已由 Efinity 2026.1 重新生成到 **v3.4.1**，未自行实现 CPU 内核。原生成配置保留 RV32IM、100 MHz 和片上 4 KiB RAM。重新 Generate IP 会替换 RAM 初始化文件；生成之后必须运行 `scripts\build_firmware.ps1` 再编译 FPGA。

| DDR 地址 | 内容 |
| --- | --- |
| `0x00100000..0x0022BFFF` | 帧缓冲 0，640×480×4 字节 |
| `0x00230000..0x0035BFFF` | 帧缓冲 1，640×480×4 字节 |
| `0x00360000..0x00363FFF` | 64×64 ARGB8888 原图 |

## 编辑与编译

- `firmware/main.c`：颜色、图案、位置更新、C 命令提交与逐像素校验。
- `rtl/blit_dma.v`：Fill/Copy 加速器，最多 16 beat burst。
- `rtl/video_scanout.v`：VBlank 换帧、DDR 行预取、两个跨时钟行缓冲、显示时序和状态。
- `rtl/axi_read_mux.v`：显示与搬运的读请求仲裁，锁定整个 burst 的所属通道。
- `rtl/ddr3_example_top.v`：连接 CPU、DDR、加速器与 HDMI。
- `riscv_hdmi.peri.xml`：引脚和 PLL；`riscv_hdmi.sdc`：时序约束。

### 环境变量（只配一次）

构建脚本不再写死安装路径，请先设置两个环境变量：

```powershell
setx EFINITY_HOME "E:\Efinity"                       # Efinity 安装根目录（含 bin\efx_run.bat）
setx EFINITY_RISCV_TOOLCHAIN "E:\RISCV\toolchain\bin" # 含 riscv-none-elf-gcc.exe 的目录
```

改完需重开终端生效。`scripts\` 下的构建与下载脚本都从这两个变量取路径，缺任何一个都会明确报错。

在本目录 PowerShell 执行：

```powershell
.\scripts\build_fpga.ps1
cmd /d /c 'call "%EFINITY_HOME%\bin\setup.bat" && "%EFINITY_HOME%\python311\bin\python.exe" scripts\run_on_board.py'
```


第二步只做 JTAG 临时下载并收集约 10 秒串口，结束后 CPU 保持运行。不要用它验证是否从 Flash 启动。它与旧工程的脚本不同，不会在检查后暂停 CPU。

如果修改了引脚/PLL，先在 Efinity 生成 Interface 输出，再运行 `scripts\update_constraints.py` 更新相应生成约束，复核时钟域分组后重新完整编译。

## 视频寄存器

Fill/Copy 寄存器与原工程相同，基址 `0xF8100000`。新增视频寄存器基址为 **`0xF8100100`**：

| 偏移 | 名称 | 含义 |
| --- | --- | --- |
| 00 | ID | `0x56494431`，VID1 |
| 04 | STATUS | bit0 enabled、bit1 present pending、bit2 HDMI PLL locked |
| 08 | NEXT_BASE | 只允许两个预留帧缓冲地址 |
| 0C | PRESENT | 写 1，下一次 VBlank 切换到 NEXT_BASE |
| 10 | FRONT_BASE | 当前显示地址，等 pending 清零后读取 |
| 14 | SCAN_FRAMES | 显示帧计数 |
| 18 | UNDERFLOW_LINES | 未及时读到完整行的累计次数，异常行显示品红 |
| 1C | AXI_ERRORS | 显示读通道错误计数 |
| 20 | FETCHED_LINES | 已完成的行请求数 |

## 已验证与限制

2026-09-11：

- ModelSim 检查 614400 个实际 AXI 返回的显示像素、VBlank 换帧、随机背压、并行 DMA 读路由，零丢行，见 `tests/simulation.log`。
- Efinity 综合、Interface、布局布线、配置文件生成通过。core setup +3.556 ns、hold +0.026 ns；像素域 setup +35.776 ns、hold +0.043 ns；DDR 域报告的 setup/hold 均为正。
- 板上 JTAG 下载成功。连续呈现至少 600 帧，CPU 每次校验右图所有像素，串口显示 UNDERFLOW=0、AXI errors=0。见 `logs/latest_run.txt` 指向的记录。
- **用户当时尚未连接显示器，物理 HDMI 出图需接显示器确认。** 编译、像素仿真和板上计数不是显示器实拍证据。
- Bank 3A 使用 1.8 V，与原理图电源页及官方 HDMI+DDR 例程一致；DDR 引脚保持 1.5 V SSTL。官方固定布线有 HDMI 时钟与 DDR 时钟相邻的噪声耦合警告，未通过改动引脚掩盖。
- 时钟域通过持有数据的握手、同步器和双端口 RAM 跨越；时序报告不能替代完整 CDC 签核。
- 没有屏上 FPS、Alpha/Color Key、通用命令队列，也没有严格公平的 CPU 与硬件性能基准。
