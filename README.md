# RISC-V 控制图像搬运并输出 HDMI

## 从文件夹打开

进入本目录，双击 **`open_project.cmd`**。它会用已安装的 Efinity 打开 `riscv_hdmi.xml`。

也可以先启动 Efinity，选择 **File → Open Project**，选择本目录的 `riscv_hdmi.xml`。不要直接双击 XML 让 Windows 按默认关联打开，也不要把 `firmware/build/blit.elf` 当作 EDA 工程。

本目录绝对路径：`C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\riscv_hdmi`。

## 现在能看到什么

HDMI TX 接显示器的 HDMI 输入，显示器选择对应输入源。该程序持续输出：

- 640×480 弹幕场地：深色底、场地色带与上下边界条。
- 玩家是 32×32 ARGB8888 精灵（透明边缘 + 半透明内部），用 op=4 Alpha 叠加到真实背景上。
- KEY1/KEY2 左右移动玩家；敌方子弹按 5 组弹幕样式（直线、小散射、大散射、环形、快速）从顶部发射，子弹用 op=3 Color Key 精灵绘制。
- 每帧固定命令数：1 条场地 Fill + 每颗子弹 1 条 op=3 + 1 条玩家 op=4 + 1 条 Present。**RISC-V 全程不写任何像素**，只下发命令。

CPU 只在启动时生成精灵位图（一次性资源），运行期把所有绘制都交给硬件：场地清屏是一条 op=1 Fill，子弹是 op=3 色键 blit，玩家是 op=4 alpha blit。串口输出 GAME frame / SCAN frames / UNDERFLOW / AXI errors / HITS。

目前像素时钟 25.000 MHz，800×525 总时序，实际刷新率约 **59.524 Hz**。这是 HDMI 显示联调版本，尚不是赛题最终的严格 60 Hz 性能测试或完整游戏。

## 下载与 Flash

| 用途 | 文件 | Programmer 模式 |
| --- | --- | --- |
| 临时运行 | `outflow/riscv_hdmi.bit` | JTAG |
| 掉电保存、上电自启 | `outflow/riscv_hdmi.hex` | SPI Active using JTAG Bridge（与此前成功固化彩条相同） |

目标器件为 Ti60F225，JTAG ID `0x10660A79`。Flash 镜像已经包含软核启动 RAM 内的 C 程序，无需额外烧录 ELF。Flash 固化会替换原来上电运行的程序。

烧录后等待校验成功，再断电重新上电测试 Flash 启动。当前已执行的是 JTAG 临时下载，**未替用户写 Flash**。程序持续显示和输出串口状态，因此串口开晚也能看到后续日志。

串口：板载 FT4232H C 通道，目前 COM11，115200、8N1、无流控。固件周期性输出 `GAME frame=`、`SCAN frames=`、`UNDERFLOW lines=`、`AXI errors=`。正常时后两项为零。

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

工程中官方 Sapphire IP 已由 Efinity 2026.1 重新生成到 **v3.4.1**，未自行实现 CPU 内核。原生成配置保留 RV32IM、100 MHz 和片上 4 KiB RAM。重新 Generate IP 会替换 RAM 初始化文件；生成之后必须运行 `build_firmware.ps1` 再编译 FPGA。

| DDR 地址 | 内容 |
| --- | --- |
| `0x00100000..0x0022BFFF` | 帧缓冲 0，640×480×4 字节 |
| `0x00230000..0x0035BFFF` | 帧缓冲 1，640×480×4 字节 |
| `0x00360000..0x00363FFF` | 64×64 ARGB8888 原图 |

## 新开发流程：UART bootloader + DDR 应用

片上 RAM 只有 4 KiB（链接器限程序 3 KiB），装不下原生游戏。所以 bitstream 里改为只固化一个 UART bootloader，应用链接到 DDR 再通过串口灌入。官方 SaxonSoc 的机制是"片上 RAM 加载器 → DDR `0x1000` 跳转"（`SYSTEM_DDR_BMB = 0x1000`，官方 bootloader 从 SPI Flash `0x380000` 拷贝）；这里把手改成串口，**开发期不写 Flash**。

| 文件 | 作用 |
| --- | --- |
| `firmware/boot.c` | UART bootloader（1005 B，装进片上 RAM） |
| `firmware/start_app.S` | DDR 应用的启动代码，栈 `0x000b0000` 向下增长 |
| `firmware/link_app.ld` | 应用链接到 `0x00001000`，长度上限 `0x000A0000`（低于帧缓冲 `0x00100000`） |
| `build_boot.ps1` | 编译 bootloader 并写入 RAM 初始化文件 |
| `build_app.ps1` | 编译应用为 `firmware/build/app.bin` |
| `send_app.py` | 串口发送：先发 `R`（让已在运行的 app 跳回 bootloader），再发 `APP1`+长度+数据+字节和 |
| `read_uart.py` / `scan_ports.py` | 抓串口 / 扫描当前板子在哪个 COM 口 |
| `py_efx.cmd` | 用 Efinity 自带 python（含 pyserial）运行脚本 |

流程：

```powershell
.\build_fpga.ps1        # 综合并生成含 bootloader 的 bit（应用改了不需要重跑）
.\build_app.ps1         # 编译 DDR 应用
.\py_efx.cmd send_app.py COM11 firmware/build/app.bin   # 灌入并跳转
```

协议：`'APP1' | u32 长度 | 载荷 | u32 字节和`（均小端）。bootloader 校验通过回 `OK len=... sum=...` 并跳转，失败回 `ERR ...` 继续等待。

## quantum-burst 原生移植（第二款，画面可复现）

选它是因为三条同时满足：MIT、**源码美术随仓库发布**（`qb/res/**/*.png`，ship 128×80 / mine 16×16 / stage-1 1664×384）、绘制全是 Genesis VDP 精灵/瓦片调用。

> **更正（2026-09-12，实机核对后）**：这些 PNG 虽然随仓库发布，但**内容是占位/调试图**——`maps/stage-1.png` 只有 3 种颜色（黑/白/红，白+黑占 99.5%，实机显示为黑白棋盘）；`sprites/ship.png` 16 色调色板只用 2 色（黑+近黑）；`sprites/mine.png` 两个调色板项都是纯黑；`sprites/title.png` 是 16 级灰阶。**作者真实的关卡与精灵美术没有发布**，与 Tigermoth 的情况相同——仓库里 `/releases` 为空、README 无截图与 itch 链接。所以"和原版一样的画面"无法从公开仓库获得；要换真图只需替换 PNG 后重跑 `tools/qb_assets.py`。

| 部分 | 说明 |
| --- | --- |
| 游戏源码 | `qb/src`、`qb/inc` = 仓库原始文件（MIT, © Devon Powell），**只有两处标注清楚的移植补丁**：`qb/src/main.c` 起始状态 LOGO→PLAY；`qb/src/game/play.c` 死亡后回 PLAY 而不是 CREDITS |
| 平台 HAL | `firmware/hal/genesis.h` + `qb_hal.c`。SGDK 的定点语义照抄（**fix32 = 22 整数位+10 小数位、fix16 = 10+6**，`F32_mul/div` 同款移位实现），所以游戏算术逐位一致 |
| 背景 | `stage-1.png` 在 PC 端转成 ARGB8888（2.5 MB），用 `send_asset.py` 上传到 DDR `0x00400000`；每帧**一条 op=2 Copy** 出可见窗口（滚动只改源地址） |
| 精灵 | `ship.png`/`mine.png` 转 ARGB 图集（索引 0 透明）+ 逐帧垂直翻转副本，`objcopy` 嵌入镜像；每个可见精灵**一条 op=3 色键 blit** |
| 清屏 | `VDP_resetScreen` → 一条 op=1 Fill |
| 输入 | KEY1=左、KEY2=右、KEY3=开火（A）。**KEY3 不映射 START**——原版 START 是暂停，若同时映射会在游戏中被当成暂停；板子只有 3 个键，所以菜单改成同时接受 A（`qb/src/game/menu.c` 已标注补丁） |
| 补的库 | 定点宏、`min/max/clamp/abs`、`getApproximatedDistance`（照抄 SGDK）、`RGB24_TO_VDPCOLOR`、简易首次适配 `malloc/free`（96 KB 堆）、`memcpy/memset/strlen` |
| DMA 窗口 | `blit_dma` 地址窗口由 3 MiB 放宽到 **16 MiB**（`0x00100000..0x00FFFFFF`），让大素材能放在帧缓冲之上 |

跳过（未复现）：LOGO/标题/MENU 三个状态（依赖 SGDK 文字与调色板淡入淡出）；CREDITS 状态被改成"立刻重开 PLAY"（`qb/src/game/credits.c`，标注清楚），因为原文的字幕页需要文字渲染；音频（该游戏在仓库里本来就没有音频调用）。

**2026-09-12 板上实测（quantum-burst）**：

```
QB platform up: 320x224 game area at (160,128)
QB frame=000001e0 SCAN=00004398 UF=0 AXIE=0 MAP=005003c0 SPR=1
  [0:2,104,anim0.V] [1:-284,8,V] [2:-84,212,V] [3:116,12,V]
```

- `QB frame` 与 `SCAN` 每 120 帧同步推进 → 渲染锁定显示刷新率 **≈59.5 fps**
- 4 个精灵（玩家 + 3 颗雷）全部来自游戏自身的 actor 系统；坐标随相机滚动按原版数学变化（相机右移 → 雷的屏幕 x 递减），玩家在地图滚到末端后停在右边缘，与原版 camera/stage 逻辑一致
- `MAP` 滚动速率 120 帧走了 240 px = **2 px/帧**，正好等于原版 `speed = FIX32(120)/getFrameRate()`（120/60）
- 全程 `UF=0`（零丢行）、`AXIE=0`（零 AXI 错误）
- 地图资产（2.5 MB）在 DDR `0x00400000`，**FPGA 重新配置后仍然有效**（无需重传）；应用改用 `R` 重载，**改游戏不需要重新综合、不需要重下 bit**
- 镜像 96608 B（含 84 KB 精灵图集）

构建与运行：

```powershell
.\build_app.ps1                                             # 出 firmware/build/app.bin (95760 B) 与 qb_map.bin
.\py_efx.cmd program_bit.py                                 # 只在掉电后需要
.\py_efx.cmd send_asset.py 0x400000 firmware\build\qb_map.bin COM11   # 地图，一次即可（DDR 保持）
.\py_efx.cmd send_app.py COM11 firmware\build\app.bin
```

Tigermoth 那版构建脚本保留为 `build_app_tigermoth.ps1`（入口 `firmware/main_tigermoth.c` + `game/`）。

## Flash 固化与开机自启

三个区域写进板载 **Winbond W25Q64（8 MiB）** SPI Flash：

| Flash 地址 | 内容 | 大小 |
| --- | --- | --- |
| `0x000000` | FPGA 位流（上电自动配置） | 661 KiB |
| `0x380000` | 应用（头部 `'QBAP'`+长度+保留） | 194 KiB |
| `0x400000` | 关卡地图（头部 `'QBM1'`+长度+保留） | 2496 KiB |

上电流程：Flash 配置 FPGA → 片上 loader 给串口 **1.5 秒窗口**（此时发任意字节即可进入 UART 更新模式）→ 否则从 Flash 把应用搬到 DDR `0x1000`、把地图搬到 `0x400000`，然后跳转。

写 Flash 用 `flash_tool.py`（内部会先把 Efinity 自带的 `pgm/fli/titanium/u10660A79.bit` flash loader 装进 FPGA，再走 JTAG 桥）：

```powershell
.\py_efx.cmd flash_tool.py write 0x380000 firmware\build\qb_flash.bin      # 应用（含 QBAP 头）
.\py_efx.cmd flash_tool.py write 0x400000 firmware\build\qb_map_flash.bin  # 地图（含 QBM1 头）
.\py_efx.cmd flash_tool.py write 0x0 outflow\riscv_hdmi.hex 677418         # 位流（efx 原生 hex）
.\py_efx.cmd flash_tool.py read  0x380000 16 out.bin                       # 回读校验
```

**关键格式坑**：Efinity 的 "native efx hex" 是**每行一个字节的两位十六进制**（见 `efx_pgm/export_bitstream.py` 的 `convert_hex_to_bin`，要求 `len(line)==3`），不是 Intel HEX——用 Intel HEX 会被拒（`invalid literal for int() with base 16: ':0'`）。`outflow/riscv_hdmi.hex` 就是这种格式，由 `efx_pgm` 和 `.bit` 一起生成。`tools/bin_to_hex.py` 按同样格式转换应用/地图数据。

**2026-09-12 实测**（JTAG 重配等价于上电加载位流）：

```
BOOT: stage map copied, len=00270000
BOOT: running application from SPI flash, len=000309f0
QB platform up ... MCK=f7fff800 (与 PC 端校验和一致) TXT=4 → TXT=0x12 [MENU]
按 KEY3(START) 后：MAPON=1 TXT=0 SPR=4 MAP 以 2px/帧滚动 UF=0 AXIE=0
```

`MCK` 是地图前 16 KiB 的校验和，用于证明 Flash→DDR 的搬运逐字节正确（PC 端预算值 `0xf7fff800`）。

**注意**：固化后仍然可以随时用串口更新——上电 1.5 秒内发送任意字节（`send_app.py` 会先发 `R` 前缀）即可进入 UART loader。

## QUANTUM THUNDER：我们自己写的雷霆战机式射击游戏（当前主 Demo）

不再依赖第三方游戏逻辑，`firmware/shmup.c` 是**自己写的**竖版射击游戏：满屏滚动星空、4 种敌机（血量 1/2/3/5）、水雷、玩家双向子弹、敌机下射、4 帧爆炸、SCORE/WAVE/生命 HUD、GAME OVER 后按键重开、难度随波次递增。

- **美术**：Kenney.nl《Space Shooter Extension》，**CC0**（公有领域，可自由商用）。`tools/make_shmup_assets.py` 从自带 spritesheet+XML 切片、按屏幕尺寸缩放、转 ARGB8888（alpha 阈值化成透明键），并生成可滚动的星空底图；objcopy 嵌入镜像。
- **按键**：KEY1=左、KEY2=右、KEY3=开火（按住连发）。板子只有 3 个键，所以**没有上下移动**（正上方固定航线，横向走位）。
- **渲染（全命令）**：星空底图**只在启动时画一次**；每帧每个动态元素（星星/敌机/子弹/爆炸/玩家/HUD）只做两条命令——从底图**恢复旧矩形**（op=2）+ **画新位置**（op=3）。相比"每帧重画整屏"（1.2 MB 写）省下约 13 ms。

**性能优化记录（都有实测）**：

| 改动 | 效果 |
| --- | --- |
| 实测基线（每帧重画整屏 + 32 拍 burst） | 绘制 33.8 ms，**11.9 fps** |
| `blit_dma` burst 由 32 拍提到 **256 拍**（1 KB，缓冲 512 word） | 绘制 → 19~21 ms，约 30 fps |
| 改为"静态底图 + 增量擦除/重画"，精灵尺寸缩小、数量收敛 | 绘制 3~10 ms，**实测 53.3 fps** |

剩余差距（约 2 ms）：每元素两条命令的**每次 DDR 往返延迟**仍是主导，可用寄存器影子（只写变化的寄存器）、多 outstanding burst（需更大 RTL 改动）继续压。

**实机反馈修掉的坑（都记下来免得再犯）**：

1. **文字乱码**：字体图集里每个字形是**紧凑的 8×8 块**（行步进 = 8×4 = **32 字节**），我按"整条 95 字形的长条图"算了行步进（760×4）→ 每行都跳到别处取像素，字形全乱。已离线渲染 `SCORE 012345` 用视觉模型回读校验。
2. **生命掉太快**：死亡时只清掉撞到玩家的那一个实体；无敌 90 帧一过，若仍在敌机堆里会立刻再死。现改为死亡时**清空玩家周围 140×160 范围的敌机/陨石**、并清掉上方走廊的敌弹，无敌延长到 150 帧（≈2.5 s）。
3. **销毁后残留**：实体 `act=0` 后没有擦除自己已画的矩形。现在每个实体**按缓冲记录"最后绘制的位置与尺寸"**，销毁后由清理轮擦除；槽位复用时保留该记录（新一次绘制会先擦旧矩形）；重开一局会重铺底图清屏。
4. **生命图标不减少**：擦除矩形算成 `516+126=642 > 640`，越界被 `restore()` 跳过 → 旧图标从未擦掉。改为 `(480,16,160,64)`。

构建与烧录（已在 Flash 里，可直接上电）：

```powershell
.\build_shmup.ps1                                                    # 出 shmup.bin + sh_bg.bin
.\py_efx.cmd flash_tool.py write 0x380000 firmware\build\sh_app_flash.bin   # 应用（QBAP 头）
.\py_efx.cmd flash_tool.py write 0x400000 firmware\build\sh_bg_flash.bin    # 星空底图（QBM1 头）
.\py_efx.cmd flash_tool.py write 0x0 outflow\riscv_hdmi.hex 677418          # 位流
```

（quantum-burst 那版构建脚本保留为 `build_app.ps1`，Tigermoth 版为 `build_app_tigermoth.ps1`。）

## SURVIVORS：《吸血鬼幸存者》式同屏怪群 Demo（当前主 Demo）

`firmware/vsurv.c`（≈700 行，自包含，只下发硬件命令）。**玩法全方位对齐《吸血鬼幸存者》**：

- **自动武器**（4 种，各 8 级）：鞭子（身前交替横劈）、魔法杖（自动锁定最近敌人发弹）、飞刀（朝面向方向连发、可穿透）、大蒜光环（周期性范围伤害）。
- **升级三选一**：经验满 → 世界冻结，弹出 3 张卡（新武器 / 武器升级 / 最大生命 / 移速 / 拾取范围），KEY1/KEY2 选择、KEY3 确认。
- **掉落与经济**：XP 宝石（价值随怪种 1/3/5，池满时**合并到最近的宝石**——和原作用同一招控制同屏拾取物数量）、金币、烤鸡（回血 30）、**精英怪掉宝箱**（宝箱=一次免费升级+一簇宝石）。
- **波次与精英**：刷怪压力随时间上升；周期性「怪潮」（一圈 26 只）、周期性精英（40 血、掉宝箱）。
- **流程**：标题页 → 5:00 生存目标（`YOU SURVIVED`）/ 死亡（`YOU DIED`）→ 自动回标题；顶部全长 XP 条、`LV`、`MM:SS` 计时、`KILL`、金币、玩家头顶血条，以及 `ENEM/SPR`（同屏敌机数 / 本帧 blit 次数）作为渲染能力指标。

**美术（全部 CC0，来源可查）**

| 素材 | 来源 | 许可 | 挑选方法 |
| --- | --- | --- | --- |
| 主角、8 种人形敌人、草地地砖 | Kenney.nl《Topdown Shooter》 | CC0 | 逐张命名的 PNG（`survivor1_stand`、`zoimbie1_*`、`manBlue_*`…），无需猜坐标 |
| 地面砖确认 | 同上 `tile_01.png` | CC0 | 视觉模型从 55 张候选里选出，再用**数值接缝检验**（左右/上下环绕差 ≈ 0）复核 |
| 经验宝石/金币/烤鸡/宝箱/飞刀/鞭击/光环 | `tools/make_vsurv_assets.py` 程序化生成 | — | — |

素材下载脚本 `tools/dl_vsurv_art.py`（从 `ETdoFresh/kenney.nl` 镜像取，落地到 `<工作区>/vs_src_art/topdown`），生成脚本 `tools/make_vsurv_assets.py` → `firmware/build/vs_atlas.bin`（18 个精灵）+ `vs_bg.bin`（640×480 草地平铺底图）。

**操作**：KEY1/KEY2 左右、KEY3 冲刺（8 帧高速+无敌，45 帧冷却）。串口还支持四向（`a/d/w/s` 移动、空格冲刺）——**收到任何串口字节就永久切到手动**；在那之前是**自动演示 AI**（远离怪群、危险时冲刺、安全时吸宝石、自动确认升级），这既是比赛的 attract mode，也是无人值守下测性能的手段。

**渲染模型（按实测成本选的，不是拍脑袋）**

实测结论：一条命令的成本 ≈ `行数 × 2.6~3.2 µs + 字节/132 MB/s`，即**按行计费**（每行一次读突发+写突发的 DDR 往返延迟），与像素宽度几乎无关。因此：

1. **整屏重绘不可行**：实测一条 640×480 拷贝（1.2 MB）**17.6~18.2 ms**，光这一条就超 60 Hz 预算。→ 底图只在启动时画一次。
2. **每个实体两条命令**：`op=2` 从底图恢复自己上一帧的矩形 + `op=3` 颜色键画到新位置。销毁后再由清理轮擦一次。
3. **精灵高度就是成本**：怪 14~20 行（16 行 ≈ 50 µs/条），所以地砖/精灵都刻意做矮；HUD 每帧最后重画，被怪压掉会自动修复。
4. **RISC-V 不写一个像素**：全部是命令提交。

**实测数据**（`tools/bench_uart.py` 用主机时钟做地面真值，不依赖板上 tick 换算）

| 指标 | 实测 |
| --- | --- |
| 整屏 640×480 拷贝（1.2 MB） | **17.6~18.2 ms**（≈132 MB/s 的 DDR 往返） |
| 单条小命令（16 行精灵） | **~50 µs**（≈3 µs/行） |
| 空载（标题页）呈现帧率 | **59.1 fps**（显示路径上限） |
| 同屏 60 只怪 + 弹幕/掉落/HUD（≈200 次 blit/帧） | 绘制 7~13.5 ms，**57.3 fps** 满速 |
| 同屏 70 只怪 | 11~13 ms，57.2 fps |
| 同屏 110 只怪 | 16.0 ms，45.5 fps（超预算） |
| 同屏 136 只怪 | 21.2 ms，约 30 fps |

结论（**修扫描口之后**）：**当前引擎在 60 Hz 下能稳定同屏约 200 只怪（≈280 次 blit/帧、360~500 条命令/帧，绘制 9~12 ms）**，比修复前（60 只）提高约 3.3 倍。

### 粉红长条 = 扫描口行欠载（已修，2026-09-13 实测）

`rtl/video_scanout.v` 在 `pixel_good=0`（该行数据未及时到位）时会输出 `24'hff00ff`——**品红就是扫描口自己的"坏行"标记色**，所以画面上闪的粉条不是渲染内容，而是行缓冲欠载。

根因：扫描口把一行 2560 字节拆成 **40 次 64 字节小突发**去取，而读端口与 DMA 共用一个只支持单 outstanding 的 `axi_read_mux`；DMA 一忙，行就来不及时。

修法：把取行突发从 16 拍（64 B）改成 **128 拍（512 B）**，一行 40 次交易 → **5 次**。

| 指标（同一命令/同一场景） | 修复前 | 修复后 |
| --- | --- | --- |
| 扫描口欠载 `UF`（`V(0x18)`） | 2711→5175（**约 4 条粉线/帧**） | **0** |
| 12×16 精灵 blit 单命令 | 41~48 µs | **24~25 µs** |
| 游戏中绘制耗时 | 8~20 ms | **3.2~11.8 ms** |
| 同屏敌机上限（60 fps） | 60 | **200** |

意外收获：小突发占满了共用读通道的仲裁，改大突发后 **DMA 有效吞吐几乎翻倍**（单命令 48 → 24 µs），同屏元素数因此提高 3.3 倍。

### 中文化

UI 标签与提示信息用 **12×12 SimHei 点阵**（61 个字形，追加在同一个精灵图集尾部，所以每个字就是一次普通颜色键 blit），数字仍用 8×8 ASCII 字体。字形由 `tools/make_vsurv_assets.py` 生成到 `firmware/hal/vs_zh.h`，离线渲染成条带后用视觉模型回读校验 23 行标签全部正确（等级/击杀/时间/生命/金币/敌机/精灵/升级！/选择强化/你死了/按KEY3重开/生存成功/幸存者/存活5分钟/按KEY3开始/新武器鞭子/魔杖/飞刀/大蒜/武器强化/生命上限/移动速度/拾取范围）。

### 上板实测的成本分解（`BENCH` / `BENCH2` 行，见串口输出）

固件在开机时（显示器空闲）和游戏中（显示器扫描读出活跃）各跑一遍同样的基准命令，并读引擎自带的 `cycles` 寄存器（reg 0x2c，每条命令开始时清零）：

| 基准命令 | 显示器空闲 | 显示器开启（游戏中） |
| --- | --- | --- |
| 12×16 精灵 blit（引擎/墙上） | 12.25 µs / **13 µs** | 采样 57 µs / **29 µs** 均值 |
| 640×16 拷贝（10,240 px） | 23,545 周期 / **236 µs** → 348 MB/s | **642 µs** → 128 MB/s |
| 1×1 填充（命令地板） | 28 周期 / **1 µs** | 28 周期 / 1 µs |

- **CPU/APB 下发只占 ~0.4 µs**（空闲时引擎 12.25/13 µs）：瓶颈在引擎，不在软件提交。
- **开屏后同一条命令贵 2.2~2.7×，带宽 348 → 128 MB/s**。扫描读出本身只要 73 MB/s，所以这是**访问互扰**（DDR 行冲突/读写转向），不是纯带宽不足。
- 单条命令有 ~1 µs 的固定地板（含 0.28 µs 引擎），小精灵的成本 ≈ 地板 + 行数×~0.6 µs，竞争下整体被放大 → **同屏元素上限 ≈ 60 Hz 预算 ÷（命令条数 × 竞争后的单命令成本）**。

### 已确认的两个架构瓶颈

1. **`rtl/axi_read_mux.v` 只支持一个 outstanding burst**（文件头即写明），DMA 与视频扫描共用读端口时被按 burst 串行化。要真正隐藏读延迟必须先把仲裁器扩成「多个 outstanding + owner FIFO 按序回数据」（AXI 同 ID 响应保序）。
2. **重构 `blit_dma` 读通路（8 深环 + 读命令队列 + 解耦 AR）在仿真全过、时序/引脚/DDR 控制器映射与原件一致的情况下，上板整机不启动**（bootloader 一个字节都打不出，而它不碰 DMA）。已排除：环形深度（NBUF=2 同样死）、多 outstanding（限制成单条同样死）、存储被推成块 RAM、增量综合缓存、板子状态（冷启动后复现）、JTAG 时钟、位流损坏。**该重构目前不能上板，下一步应改为「先把 mux 扩成多 outstanding 并用原 DMA 验证」，再小步引入队列。**

**下一步性能路线**：优先级 1 = 扩展 `axi_read_mux` 支持多 outstanding（自包含、可用原 DMA 回归）；优先级 2 = 在新 op 上做**精灵列表批量命令**（一条命令内部流水处理 N 个精灵，摊薄每条命令的固定地板 —— 实测地板与竞争放大才是主成本，而非字节数）；优先级 3 = 再回到读通路流水。

### 2026-09-14：精灵列表批量命令已落地（op=5/6/7），命令数 406 → ~50

- **RTL**：`blit_dma` 新增 **op=5/6/7**——`op=3/2/1` 的批量形态。一条命令按 DDR 描述符表
  （每条目 4 字 `{src,dst,w,h}`）连贴 N 个矩形，寄存器 `src` 变成表地址、`dst` 变成条目数；
  逐条按单命令同规格校验（16 MiB 窗口、对齐、stride ≥ w×4、源目不重叠），非法条目
  `error_code=4`。抓取与像素读共用 AXI 读通道，条目在写引擎排空后启动。
- **固件**：`firmware/ecs.c` 每帧记录一张显示列表，op/stride/颜色一变就写 DDR 描述符区
  （`0x00C00000`）+ `sync_cache()`（`.word 0x500F`）+ 一条批量命令；绘制顺序与逐条命令版
  逐条一致，因此画面逐像素不变。**每帧 5 条左右的命令**覆盖实体/擦除/图块/填充/HUD。
- **实测**（COM11，`logs/fps_check.py`，120s 窗口）：**alive=94 时 55.0 fps、`cmds=51`、
  `UF=0`、`SERR=0`**；此前同场景为 68 只怪 ~22 fps / 406 命令。CPU 侧同时修掉怪-怪分离的
  O(N²) 缓存未命中（实体池紧凑化，4.4 ms → 0.17 ms）与升级菜单 `opts[3]` 越界。
- **新的瓶颈与下一步**：`op=6` 的整屏合成拷贝占 4.8 MB/帧（引擎有效带宽 ~276 MB/s、
  32 位 AXI 数据通路），是当前帧率的唯一大头。要冲 120 怪 + 60fps 需要**带偏移的扫描输出**
  （世界图留在 DDR 不动，只画新露出的条带）或加宽 blitter 的 AXI 数据通路，二者都属独立立项；
  **BLT_PUSH 自定义指令已无必要**（命令数已摊薄到每帧个位数，收益 ~150 µs/帧，不值得动
  Sapphire IP 生成流程）。另：`axi_read_mux` 多 outstanding 的老路线仍受"上板不启动"的历史
  结论约束，若要重启需先按上文第 1 条小步验证。

> **烧录注意**：`flash_tool.py` 过去的成功判据太松（日志里出现 `Command timeout ... ERROR ... aborting` 时仍报 PASS），曾导致应用写入实际失败而板子继续跑旧固件。现已改为「必须出现 `JTAG2SPI programming...done` 且不得出现 ERROR/timeout/aborting」，并用回读与本地镜像逐字节比对验证（100% 一致）。

构建与烧录（已固化在 Flash，可直接上电）：

```powershell
.\build_vsurv.ps1                                                        # 出 vsurv.bin + vs_bg.bin
.\py_efx.cmd flash_tool.py write 0x380000 firmware\build\vs_app_flash.bin   # 应用（QBAP 头）
.\py_efx.cmd flash_tool.py write 0x400000 firmware\build\vs_bg_flash.bin    # 草地底图（QBM1 头）
.\py_efx.cmd tools\bench_uart.py COM11 70                                   # 串口实测帧率
```

## 编辑与编译

- `firmware/main.c`：颜色、图案、位置更新、C 命令提交与逐像素校验。
- `rtl/blit_dma.v`：Fill/Copy/Color-Key/Alpha 命令引擎，最多 32 beat burst；所有像素数学统一交给 `pixel_operator`，op=4 为“读源块 + 读目标块 + 混合写回”的三段式。
- `rtl/pixel_operator.v`：已例化进 `blit_dma` 写通道，是 ARGB8888 实体/拷贝/透明色键/Alpha 的唯一实现。
- `rtl/video_scanout.v`：VBlank 换帧、DDR 行预取、两个跨时钟行缓冲、显示时序和状态。
- `rtl/axi_read_mux.v`：显示与搬运的读请求仲裁，锁定整个 burst 的所属通道。
- `rtl/ddr3_example_top.v`：连接 CPU、DDR、加速器与 HDMI。
- `riscv_hdmi.peri.xml`：引脚和 PLL；`riscv_hdmi.sdc`：时序约束。

在本目录 PowerShell 执行：

```powershell
.\build_fpga.ps1
cmd /d /c 'call "D:\Efinity\2026.1\bin\setup.bat" && "D:\Efinity\2026.1\python311\bin\python.exe" run_on_board.py'
```

第二步只做 JTAG 临时下载并收集约 10 秒串口，结束后 CPU 保持运行。不要用它验证是否从 Flash 启动。它与旧工程的脚本不同，不会在检查后暂停 CPU。

如果修改了引脚/PLL，先在 Efinity 生成 Interface 输出，再运行 `update_constraints.py` 更新相应生成约束，复核时钟域分组后重新完整编译。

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
- 当前硬件命令扩展：`op=1` 为实体 Fill，`op=2` 为普通 Copy，`op=3` 为 Color Key Copy（源像素等于 `KEY` 时以零 `WSTRB` 保持背景），`op=4` 为源 Alpha over **真实目标像素**：引擎按块先读源、再读目标帧缓冲、混合后写回，`COLOR` 寄存器在 op=4 不再充当背景色。Alpha 使用 straight ARGB8888，`KEY` 寄存器位于 `0x40`，`ALPHA` 寄存器位于 `0x44`。

2026-09-12：

- `pixel_operator` 已真正例化进 `blit_dma` 写通道，删除了原来内联的第二份 Alpha 数学；`op=4` 的目标像素读取也已实现。
- 新增 `tests/tb_blit_dma.sv`：op=1 实体填充、op=2 拷贝、op=3 Color Key 零 WSTRB 跳过、op=4 读改写真混合、源 Alpha=0 / 全局 Alpha=0 跳过、以及宽度 40 跨 4 KiB 目的边界的拆分，ModelSim 零失配，见 `tests/blit_dma.log`。
- 代价说明：op=4 由“源读 + 写”变为“源读 + 目标读 + 写”，每块多一趟 DDR 读；这是修复“叠加到常量色”正确性问题的必要带宽开销。
- 2026-09-12 性能优化：`pixel_operator` 改为 **3 级流水**（两级乘法拆到不同流水级 + 精确移位除法），块尾标志随数据流动（新增 `in_last/out_last`），使编译器把 Titanium DSP 的 A/B 输入寄存器用起来。core_clk setup slack：**-7.062 ns（未通过）→ +0.096 ns（组合除法版）→ +3.171 ns（流水版）**，hold +0.026 ns；关键路径已从 `fifo → pixel_operator → dma_wdata` 移出，转到达 DDR PHY 校准路径（rx_cal_clk）。综合 `DSP Usage Report` 中 pixel_operator 的 DSP24 由 `REGS` 空变为 `A,B`。当前资源 6708 LUT4 / 6062 FF / 15 DSP，bit 时间戳 2026-09-12 17:41:49。
- `tb_pixel_operator`、`tb_video`（614400 显示像素、随机背压、并发 DMA 路由）回归通过。
- 2026-09-12 读/算/写重叠：`blit_dma` 拆成独立**读引擎 + 写引擎**，共用两个 ping-pong 块缓冲（op=4 另有同样两份目标缓冲），写第 N 块时读引擎已取第 N+1 块。AXI 读/写通道物理独立，因此是真并发；`tb_blit_dma` 增加并发见证（读 burst 必须在写引擎非空闲时发出，否则失败）。资源 6595 LUT4 / 6022 FF / 15 DSP，core_clk setup slack **+3.360 ns**，bit 时间戳 2026-09-12 17:56:40。
- 仍未做：宽 AXI（master 仍 32 bit）、多 outstanding 读、descriptor ring、屏上 FPS、纯 CPU 基线、第二个 master。
- **2026-09-12 板上实跑（JTAG 临时下载，未写 Flash）**：命令驱动弹幕游戏运行成功，证据在 `logs/board_20260912_180915/`。JTAG ID 0x10660A79 编程成功；GAME frame 与 SCAN frames 始终相差 3 且每 120 帧同步推进，即渲染锁定显示刷新率 **≈59.5 fps**；UNDERFLOW=0、AXI errors=0；HITS 从 0 递增到 0x11，说明生成/更新/碰撞逻辑在运行。玩家移动与画面内容需接显示器确认，串口计数不是实拍证据。
- 固件 text 2792 B（3 KiB 限额内）；旧的竞技场版本备份在 `firmware/main_arena_backup.c.txt`。
- **2026-09-12 UART bootloader + DDR 执行验证**：JTAG 编程后 bootloader 打印 `BOOT: waiting (APP1 len payload sum)`；`send_app.py` 发送 1712 B 应用，收到 `OK len=6b0 sum=...`（校验通过）并跳转，应用在 DDR `0x1000` 执行，`APP frame` 递增、`SCAN frames`/`UNDERFLOW`/`AXI errors` 均可读，UNDERFLOW 与 AXI errors 全程为 0。**未写 Flash**。
- 同一工作流改动：`build_fpga.ps1` 现在改为打包 bootloader；`run_on_board.py` 的时间戳守卫改为容忍不存在的文件（原来硬编码 `firmware/build/blit.bin`）。
- **2026-09-12 原生 Tigermoth 子弹引擎在板上运行**：`game/maths.c`、`game/bullets.c`、`game/stage_play_patterns.c` 是仓库**原始文件未修改**，只加了 `firmware/hal/` 一层 shim 头。HAL 把 `SetPixel` 记录成点队列，每帧用 op=2 的 2×2 拷贝命令刷进后缓冲；场地擦除是一条 op=1 Fill；玩家是一条 op=4 alpha。RISC-V 不写任何像素。实测（`OK len=00002ab6`，10934 B）：GAME frame 与 SCAN frames 每 120 帧同步推进（锁定 **≈59.5 fps**），ACTIVE bullets 稳定 66–84，DOTS 330–420/帧，UNDERFLOW=0、AXI errors=0，连续 2000+ 帧。
- **踩到并修掉的坑**：bootloader 跳转前只做了数据 `fence`，缺 `fence.i`。同一段 DDR 被新镜像覆盖后 I-cache 里仍是上一个应用的指令，表现为"校验通过、横幅却是乱码"。官方 `embedded_sw/soc/software/standalone/driver/vexriscv.h` 写明 `instruction_cache_invalidate() = fence.i`（另有 `iCacheFlushDemo` 演示），bootloader 已改为 `fence; .word 0x500F; fence.i`。
- **2026-09-12 原生游戏层（OAM 精灵 + 真实关卡数据）在板上运行**：`game/stage_play_leveldata.c`（11 关编队，原始文件）也编进来了。程序按游戏原本的写法往 `OAM[n].attr0/attr1/attr2` 写精灵（`OBJ_Y/OBJ_X/OBJ_CHAR/ATTR1_SIZE_32/OBJ_HFLIP/ATTR2_PRIORITY`），再由一个渲染 pass 解码 OAM 并逐个发出 op=3 blit；编队每 900 帧推进一关。实测 level 9：`OAM sprites=00000009`（9 个部位全出），子弹随弹幕表累积到 20+，GAME/SCAN 仍 1:1（≈59.5 fps），AXI errors=0。
- **素材重要发现**：关卡数据里的 `SpriteID` 是 516/532/548/564/580（间隔 16 个 tile = 一个 32×32 精灵），最大用到第 596 个 tile ≈ 19 KB；但公开仓库的 `tigermoth.bin` 只有 148 个 tile（4736 B）。也就是说**仓库里的精灵图是占位素材，跟它自己的关卡数据对不上**——MIT 只覆盖代码，原始美术没有随代码发布。因此图集目前用程序生成的占位图，**换真图不需要改代码**（只要 32×32 精灵图集按 tile 号摆放）。
- **启动瞬态**：每次应用（重）启动会让 `UNDERFLOW` 增加约 33 行（初始化时大批 Fill 写的是正在显示的缓冲）；稳定运行期间不再增长（连续观察 700+ 帧计数不变）。
- **图集改为用仓库自带美术**：`tools/make_atlas.py` 在 PC 上把 `game/assets/tigermoth.bin` 里的 32×32 精灵转成 ARGB8888（索引 0 → 全透明），`build_app.ps1` 用 `objcopy -I binary` 把它嵌进应用镜像（5 张 + 水平翻转副本，共 40 KB）。板子上的 RISC-V 依然不做任何像素转换。应用镜像因此变为 57930 B。
- **USB 稳定性**：FT4232H 会在 JTAG 编程后重新枚举（已用 `program_bit.py` + 发送前等待端口规避），但在传输约 58 KB 大镜像时又出现过整机掉线（`ftdi_pgm --list_usb` 返回 `No USB target detected`，系统无 VID_0403 设备）。这一步需要物理重插后才能继续板级验证。
- 已确认的美术结论（三条独立证据）：①`main.c` 只把 `tigermoth.bin`（148 tile）拷进 OBJ 显存，而关卡数据索引到第 596 个 tile（需 19072 B）——代码自相矛盾；②git 全历史里 `tigermoth.bin` 只有 2688 B（Alpha2/Beta2）/4736 B（Beta3），从未接近 19 KB；③视觉核验：`rules.bin` 渲染出来是一页**英文规则说明文字**（tile 532 的 32×32 切片是位图碎块），`tigermoth.bin` 才像精灵表。**结论：公开仓库不含那份完整精灵表，itch 截图里的敌人/机体美术不在仓库内。**
- 尚未移植：`stage_play.c` 的编队移动缓冲（现在排间距用了一张替代表）、玩家子弹对敌机的伤害/击破、菜单（`stage_menu*`/`stage_gameover`/`stage_setuparena`/rules 全屏页）、音频。
