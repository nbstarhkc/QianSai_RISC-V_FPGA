# 项目记忆：riscv_hdmi

## 2026-09-15 第十三轮：开机自启的应用中心（GAME CENTER）

**状态**：Flash 现在装的是**应用中心**（不再是"单一位流 + 单一应用"）：
`0x0` 合并镜像（image0=应用中心位流 / image1=第二个镜像）、`0x380000` 菜单 app、
`0x390000` 游戏 app。按复位/上电应进菜单。位流 `0xac=0x26091504`、能力位 `0xa4=0x1f`。
产物与 sha256 在 `deliver_bootcenter/README.md`；设计说明在 `../docs/app_center_2026-09-15.md`。

**为什么不是"一个位流装三个应用"**：三个游戏（幸存者 `blit_dma` v1 / 本工程 v2 /
队友 AFF1）各自的引擎、SoC 配置、显示模式、DDR 布局都不同 → 一个位流跑不了另一个的 app。
本轮走 **Efinix 官方 internal reconfiguration（多镜像，最多 4 个）**：golden 在 Flash `0x0`，
菜单直接驱动配置控制器的 `cfg_CBSEL[1:0]`/`cfg_CONFIG` 换镜像，不是循环轮换。

**改动**
1. **`rtl/blit_dma_v2.v`（+ 根 `rtl/`）**：新增寄存器 `0xb4`（`o_boot_cbsel/o_boot_config/i_cfg_error_n`）。
   写 `0xb4` 且 `bits[31:16]==0xB007` 才生效：`bit[1:0]`=CBSEL、`bit8`=1 拉高 CONFIG。
   读回 `bit[1:0]`=CBSEL、`bit8`=CONFIG、`bit9`=cfg_ERROR。**0xa4 bit4 / 0xac 也一并变了。**
2. **`rtl/ddr3_example_top.v`**：加顶层端口 `cfg_CBSEL/cfg_CONFIG/cfg_ENA(恒1)/cfg_ERROR`
   接到引擎实例；`riscv_hdmi.peri.xml` 的 `CONFIG_CTRL0` 打开 `is_remote_update_enable="true"`、
   时钟 `core_clk`。**没动 SoC IP、没动 peri 其它部分、没提频。**
3. **`firmware/boot.c`**（loader，2660 B）：`QBAP` 头第 3 个字变成**载入地址**（0=老的 0x1000）；
   应用槽偏移由 `-DRR_BOOT_SLOT=0x...` 定（同一份 loader 编出不同镜像）；
   开机横幅多打 `BOOT: hw <0xac> boot_ctr <0xb4>`；`QBM1` stage map 拷贝改成只在
   `-DRR_BOOT_MAP` 时做。
4. **`firmware/menu_main.c` + `link_menu.ld` + `build_menu.sh`**：菜单 app，**链接在 DDR `0xC0000`**
   （应用区 `0x1000..0xB0000` 之上、帧缓冲 `0x100000` 之下那段空闲区）。这是关键：
   菜单能把游戏 app 装回 `0x1000` 再跳转而不覆盖自己 → **同镜像内换应用不需要重配置，
   也不需要任何跨重配置的状态位**（复位后行为完全确定）。画面用引擎 SOLID 矩形 +
   `board/tools/font8x8_basic.h` 的 8x8 字体画，只在选择变化时重画。`p` = 抓帧（SHOTRAW1）。
5. **工具**：`tools/make_bootcenter.py`（QBAP 带头 → 调官方 `multi_image_merger.py` 生成
   合并镜像 → 打印/执行三条 `flash_tool.py write`）、`tools/appcenter_test.py`（JTAG 灌位流 +
   抓串口 + 定时按键）、`tools/backup_flash.py`（整片备份）。

**已验证（串口日志 + 抓帧程序化核对）**：loader→菜单→"PLAY rROOTAGE"→从 Flash 槽装 app
到 `0x1000`→游戏正常启动并跑起来（`[rr] stage 3 ... CAL: 60 vsync`）；菜单画面色板/版式与代码一致。

**未验证（需要用户按一次复位或断电）**：菜单写 `0xb4` 触发换镜像 —— **JTAG 配置进来的镜像里
写这个寄存器不触发重配置**（寄存器读回 `00000100` 已置位，但器件没动；interface.csv 确认五个
信号确实接到了配置控制器）。推测 RU 要求当前镜像是"从 Flash 配置进来"的。这一步同时也验证
长期挂着的"真实断电后 FPGA 从 Flash 配置位流"。

**大坑（务必记住）**：`build_boot.ps1` 原来按**旧几何**写 loader 的 RAM 初始化
（4 lane × 1024 word），而本工程 SoC 的 RTL 是 `reg [7:0] ram_symbol0..7 [0..511]`
（**8 lane × 512**）。两者同名文件、混写就把 loader 装错位，板上表现是**串口一行都不出**。
本轮踩了这个坑（连"源码完全回退"编出来的位流也静默，误判过时序/PnR/Flash）。
**已修** `build_boot.ps1`（`tools/ram_init_new_geom.py` 是 python 版，注释里早有警告）。
自检：`wc -l board/EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol0.bin` 应为 **512**。

**第四个坑（本轮踩）：loader 的"应用槽"是烧进位流的 RAM 初始化里的，而它是所有镜像共用的同一份文件。**
`build_boot.ps1 -Define "-DRR_BOOT_SLOT=0x390000u"` 编镜像 B 时会**覆盖** RAM 初始化；
之后若只跑 `compile_bit`（不重跑 build_boot），编出来的位流就带着 B 的槽位 ——
本轮 image0 因此变成"直接加载 0x390000 的游戏 app"，开机**跳过菜单直接进游戏**
（用户看到的就是"开机没进应用中心"）。
规矩：**每个镜像在 compile 之前必须重跑一次对应的 build_boot**；灌 Flash 前先用
JTAG 看一眼启动横幅 `BOOT: image app 0x......` 确认槽位，再合并/烧写。
（根治办法：让 loader 从 Flash 里的槽位表读自己的 app 槽，一份构建通吃所有镜像 —— 待做。）

**另一个坑**：构建**不可复现** —— 同源码同 seed 编两次位流字节不同。交付的 `.bit/.hex`
必须连 sha256 记录，别用"重编一遍对比"判身份。

**第三个坑（本轮实修）**：**任何在游戏之前 present 过的应用，都可能把游戏冻死。**
扫描器 `0x04` bit0 = `enabled`（present 过一次就恒 1），front 停在最后 present 的那块；
而游戏侧 `g_back_fb` 初值是 0 → 主循环里"别写正在扫描的缓冲"的自旋条件
`enabled && back == front` 永远成立（若 front 恰好是 FB0）→ 死等：画面冻住、串口一条
帧统计都不出（`CAL:` 那行还是有的，别把它当"跑起来了"）。
修法（`sim/frame_sim.c`，只动帧调度）：启动时从当前 front 推 `g_back_fb/g_disp_fb` 并挑
一块 ≠ front 的，自旋加 5 ms 兜底；`menu_main.c` 跳转前等 pending。**以后再有新 app
present 后再跳转，注意这条。**

## 2026-09-15 第十二轮（本次追加，优先于下面的 09-15 交付记录）

**状态**：位流 `board/outflow/riscv_hdmi.hex`（840874 行）+ 应用 `firmware/build/game.bin`
（513308 B，build 走 `firmware/build_game.sh`＝`tools/build_game.py --opt Os`）**已固化进 Flash**
（0x0 位流 / 0x380000 app，两条 `FLASH WRITE PASS`），冷启动/掉电回到的就是这一版。

**改动**
1. **BG3 线判定**：`bg3_engine.v` 新增端口 `u_half/v_half`（`blit_dma_v2.v` 接 `cfg_m00/cfg_m11`，
   即 op8 的 word10/word13；**op8 描述符格式与校验都没变**）。判定从 `u[21:16]==0`（1 texel 宽）
   改成"到线的距离 < 半个像素"，线恒为 1 像素宽、按整像素步进 —— 修掉背景细线滚动时的抖动。
   阈值语义：`u_half = 0.5·kx/s_` texel（Q16.16），`v_half = 0.5·ky/s_`；软件在
   `draw2_sim.c:d2_bg_plane_tile` 里按 tile 的 kx/ky/s_ 算好（`g_bg_uhalf/g_bg_vhalf`），
   `d2_bg3_submit` 写进 word10/13。**op8 的 word10/13 从此有语义，不要再当空闲字用。**
2. **碎片生成整数化**（`sim/frag_sim.c`）：`qf_ratio/fix_div256/dist_oct` 取代 double 与 128 位长除；
   boss 死亡帧的 84 ms 级卡顿来自这里（DESTROIED 的 16×addBossTreeFrag + 逐边 2 次长除 + 软双精度）。
   逐位对拍工具 `tools/test_frag_int.py`（速度/宽度完全一致；位置 ≤1 个 2^-48 单位）。
   **涉及碎片的帧 hash 与旧版不同，重放/审计要重取基线。**
3. **boss 翼板**用 `boss.r/g/b`（受击闪绿），不再写死 240,240,120。
4. **标题最炫关卡**：每模式前三关放大 1.7 倍 + 金色（表在 `sim/frame_sim.c:g_hot_stages`，
   密度实测工具 `tools/sweep_density.py`：NORMAL 18/16/15，PSY 33/17/30，IKA 26/33/35，GW 24/28/20）。
5. **构建**：`firmware/link_app.ld` 区域 0xA0000 → **0xA4000**（应用约 660 KB，栈仍留 44 KB）；
   `firmware/build_game.sh` 默认 **-Os**。

**验证**：ModelSim 套件未跑（BG3 判定改动不在现有 TB 的断言范围内，编译通过）；
板上 JTAG 实测 `uf 0`、无 engine error、59 fps、帧内 ~16.8 ms；标题金色标记按坐标核对通过。
**待用户肉眼确认**：背景细线是否还抖；爆炸帧的卡顿是否消失。
**已知未做**：boss 绘制段 5.7 ms/帧整数化、`desc_problem` 生产路径剥离、HUD 0.53 ms；
提频上限实测 111.6 MHz（setup slack +1.037 ns @100 MHz）。

## 2026-09-15 最终交付（优先于下面历史记录）

用户批准的BG3、透明采样并行、8小槽+1大槽已实现并默认启用ext=7；保留640×480、全部效果、三层背景、最近邻像素风格。
继续复用官方Sapphire/FPU、100MHz、I$32KiB、D$16KiB、OCR4KiB、官方DDR适配；未重生成CPU IP、未写Flash。
本轮起点 ../logs/perf_20260915/baseline.zip；上轮回退位流 ../logs/perf_20260914/mux2_128.bit。
最终位流 ../logs/perf_20260915/final.bit（与outflow/riscv_hdmi.bit一致）；41456/60800 XLR、230/256 BRAM、71/160 DSP。
100MHz setup +1.138ns，所有setup/hold为正；时序见final.timing.rpt，构建输入SHA256见hardware_identity.json。
正常应用 ../firmware/build/game.bin，build_id 2c84580c990d8277；同名JSON记录SHA256。已在板端JTAG运行，串口COM11。
Reset/掉电可能回到旧Flash应用，不要混淆测试版本；诊断/回放BIN会停在末尾，不得当游戏交付。

BG3 op8仍用80B描述符：src为96B参数地址，dst/w/h/ds如旧，color清屏色，key战场左边界，sw战场宽度。
每层8word：m00/m01/m10/m11/u0/v0/line_color/enabled(bit0)，共3层；u0/v0对应战场左上角。
三套坐标累加器并行、按原KEY层级选像素，一次输出全屏307200像素，不读目的背景或加载三张网格纹理。
参数内存0x3b0000/0x3b0080随两描述符环管理，DMA完成前不可覆盖；参数/描述符/纹理/目的突发均拆4KiB。
rtl/affine_sparse.v有两个128像素源bank；采样下一块与当前块DDR读取、混合、写回并行。
16像素段分类，透明段不发AR/AW，连续活跃段合并；源bank直到B退休才复用。
ADD/MAX按有效alpha；ALPHA保留原写掩码；MOD只看源alpha、忽略global alpha；KEY比较完整32位颜色。
不能因alpha255省略ADD/MAX/MOD背景读。错误读事务排空到RLAST；错误写响应退休后结束。
tex_cache为8×4KiB；原stage复用16KiB大槽，不另造大缓存。flags[3]承诺批内源不可变。
新start/doorbell/开关修改清标签；任何stage覆盖先清大槽标签，完整无错误加载后才有效；不做跨帧缓存。
纹理读口必须显式同步BRAM；旧路径在握手时预取下一地址，新路径延迟坐标有效位对齐，不可改回异步逻辑RAM。
RRP3保留；0xa0=RRP4，0xa4能力，0xa8闲时扩展开关(bit0 BG3,bit1 sparse,bit2 cache8)，0xac修订号，0xb0重叠周期。

video_scanout修复FRONT_BASE多位CDC风险：present确认与一致APB快照一起退休，pending不提前清零。
Video 0x24已确认present计数，0x28/2c/30完成RGB扫描hash/base/序号，0x34=VID2，0x38渲染写触碰扫描/待切换FB计数。
present返回0已排队/-1超时/-2基址被拒；软件以真实front快照识别显示帧，保护扫描和pending缓冲后才提交渲染。
正常游戏和最新回放均使用三缓冲归属保护。读取扫描签名前要等present确认及后续完整扫描，避免误取初始空签名。
用户在Reset前已看到闪烁；不得用Reset后旧应用解释之前的问题。CDC风险已修，但原闪烁根因仍未唯一归因。
多个120帧背景隔离对照通过；爆炸/持续弹幕各ext0/ext7，共960帧内存hash与TMDS输入RGB签名一致，所有FB覆盖。
960帧优化前后逐帧hash一致，uf/ownership为0；这不等于已替用户确认物理显示器上完全不闪，须用户肉眼验证。

ModelSim完整像素参考、随机背压、32/64/128拍、三FB、CDC确认、混合/透明段、8+1失效/覆盖、页边界、读写错误恢复均通过；断言采样/DDR重叠。
同一replay_config_v2.bin和final.bit，stage16/mode0，爆炸与持续弹幕各ext0/1/3/7×3次，共24次通过；无错误/欠载/归属违规。
爆炸平均25.154→19.818→18.153→17.838ms；持续弹幕32.196→26.212→22.141→16.648ms，三项均有重复收益。
时间折算不是全场FPS；物理扫描59.524Hz。各次均值、P95、最大值及DMA AXI事务/缓存统计见 ../logs/perf_20260915/matrix_final/summary.md。
正常stage0/mode0连续327.936秒，18305帧，实际平均55.82FPS，帧内平均17.786ms、P95 20.620ms、最大150.366ms。
欠载/错误/归属违规/日志丢失均0；131帧>33ms，其中8帧>100ms。标题/游戏/结算和boss状态0–5覆盖，串口开始及左右交互通过。
旧状态切换尖峰仍存在：最慢tick19980更新84.163ms、构建66.178ms、提交20us；后续先量化生成/几何构建及访存等待，再决定卸载点。
正常统计排除采集末尾不完整32帧窗口，完整样本仍超5分钟；末尾只读抽查正常游戏已到stage18（不混入上述统计）。

报告 ../docs/perf-results-20260915.md；机会表 ../docs/perf-opportunities.md；实际工程riscv_hdmi.xml编译board/rtl，根rtl对应文件须同步。
统一构建 ../tools/build_game.py；仿真 ../tools/test_renderer.py；JTAG ../tools/deploy_app.py；性能 ../tools/run_perf_matrix.py；完整扫描 ../tools/run_scene_audits.py。
未来采集建议deploy_app.py --uart-log保存纯UART字节，避免主机input-test注释在stdout中打断半行；analyze_normal.py已处理旧记录这一情况。

## 本副本 rrootage_engine 性能优化（2026-09-14，硬件已上板验证）

此目录是 rRootage v2 工程副本，下文不少 v1/幸存者历史记录不适用于当前编译。
当前实际输入为 riscv_hdmi.xml 的 rtl/blit_dma_v2.v + pixel_operator_v2.v；与上一级
rtl/ 的对应源保持同步。实际 SoC settings 是 100 MHz、FPU、I$ 32 KiB、D$ 16 KiB、OCR 4 KiB。
用户要求完整保留分辨率/特效/游戏行为，尽力接近重载 60 fps；授权 JTAG 临时测试。
原始源码、位流、应用保存于 ../logs/perf_20260914/baseline/snapshot.zip。
新增四个 4 KiB BRAM 纹理槽：descriptor flags[3] 显式承诺源在整个批次内不可变；
每次 start/doorbell 清标签，CPU 更新纹理须在批次间完成并 flush D-cache。
0x80/84/88/8c/90 为累计命中/加载/裁掉像素/AR/AW，0x94 为 idle-only 优化开关
（bit0 裁剪、bit1 缓存、bit2 affine预读，默认7），0x98=0x52525033（RRP3）；
0x9c可写32/64/128拍，reset32，当前固件设128。修复 affine 跨块重置坐标。
目的背景用256字同步BRAM，两个128字bank；写当前块时预读下一块，等待各自事务退休才复用。
axi_read_mux由单笔串行改为两笔未完成：锁存AR，owner FIFO按RLAST分发；固定ARID=0要求响应有序。
根目录/本目录 blit_dma_v2.v、axi_read_mux.v 必须同步。顶层仍复用官方Sapphire DDR端口/32→128适配。
ModelSim三个套件通过，含半透明非均匀纹理、多bank/页边界、缓存失效、背压、读写重叠、双客户端有序响应。
固定stage16爆炸回放37.975→25.134ms，26.33→39.79FPS渲染吞吐，uf=0/err=0；
119/160/220帧hash=3d619b80/2f62b6fa/6d3ca4a1，与修正坐标的基线一致。
早期prefetch128.bit的hash失败，不可交付。最终正确位流../logs/perf_20260914/mux2_128.bit。
最终100MHz setup slack +2.148ns，报告setup/hold均正；XLR35552/60800，BRAM210/256，DSP54/160。
未提频、未重生成CPU IP、未写Flash；正常game.bin已恢复JTAG运行并连续测65秒，串口开始/左右控制通过。
实际stage3窗口有27–28FPS重载，状态切换附近出现一次更新80.748ms/构建64.575ms慢帧，尚未消除；
不可把stage16回放39.79FPS说成实战全场保证。详见 ../docs/perf-results-20260914.md。
以后性能优先alpha块判定/稀疏块长度/DDR读解耦；用户不允许降分辨率或删效果。自定义指令等需热点证据。
统一应用构建入口 ../tools/build_game.py，RR_PERF_REPLAY 仅为固定爆炸回放测试，不能当正式游戏。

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
