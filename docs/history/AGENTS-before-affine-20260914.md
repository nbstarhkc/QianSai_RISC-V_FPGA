# riscv_hdmi：当前操作约定与工程状态

更新：2026-09-14。先读本文件、README.md，再读相关源码。本文的工程事实和约定不替代用户当前请求；旧会话的愿望清单不是新授权。

**维护要求**：架构、地址/时钟、构建/烧录步骤、文件分工、验证结果或完成度变化时，在同一次工作中同步更新本文件、README.md、HANDOFF.md。明确区分实测与待确认。旧版完整记录保存在 `docs/history/`，其中的 128 KiB RAM、旧邮箱、旧玩法和老性能结论均不能作为当前配置。

## 用户目标和工作边界

- 尽可能优化 FPGA 游戏性能，移植用户提供的 Survivors Roguelike Kit 1.7；最新追加要求是简体中文。
- 用户已通过官方 IP Generate 把 OCR 缩至 **65536 B**。必须支持大程序 Flash→DDR、热点复制 OCR，以及电脑直接下载 DDR 的快速 C 验证。
- **只改 C / 翻译 / 素材，绝不综合布线。** 使用 `scripts/dev.py`；只有 RTL / IP / 引脚 / 时钟或配置内 bootloader 改动，才运行 FPGA flow。
- 不手写 CPU，不手改厂商生成 netlist 来扩大 RAM。不 reset 用户已有修改，不擅自提交/推送；Git 分支 main，远端 `nbstarhkc/QianSai_RISC-V_FPGA` 为 private。当前有大量早于本轮的 BSP/IP/RTL 未提交修改。
- 普通读写修复和既定上板流程继续自主完成，不反复询问许可。外发消息或 Git 提交/推送不在现有任务范围。

## 当前架构

Sapphire RV32IM 100 MHz，OCR 64 KiB，I-cache / D-cache 各 4 KiB。CPU 经 APB 配置 16 项有序绘图队列，Fill/Copy/Alpha Blend 引擎保持 32 位 SIZE=2，通过 32→128 AXI 桥接入 DDR；扫描读有优先权。

- 输出：**1280×720@60 Hz**，H1650 / V750，27 MHz 参考→74.25 MHz 像素 / 371.25 MHz 半速 LVDS。TMDS 742.5 Mbps。
- 源帧：640×360 ARGB8888，stride=2560，2×整数放大。FB0 `0x100000`，FB1 `0x200000`，各 `0xe1000` B。
- 引擎 DMA 合法范围：`[0x100000,0x400000)`；呈现只能用 FB0/FB1；COPY 不允许重叠。
- 静态图集 `0x300000..0x38deff`（基础 404224 B + 必要镜像，共 581376 B），玩家流式帧 `0x3fc000..0x3fffff`（64×64×4）。修改图集需复核开机自检暂存 `0x320000/0x330000`；自检先执行，之后才上传完整图集。
- DDR 应用区 `0x00800000` 起 5 MiB，普通代码/素材和大数组留 DDR。`.hot/.data` 通过 `start.S` 从 DDR 加载地址复制到 OCR；`.ddr_bss` 单独清零。OCR 是固定热点存储，**不实现软件缺页/MMU**；DDR 取指未命中由硬件 I-cache 补充。
- OCR：boot `f9000000..0bff`，boot stack `0c00..0fff`，reload `1000..1fff`，热点/状态 `2000..cfff`（44 KiB），应用栈 `d000..fdff`，邮箱 `fe00..ffff`。栈顶 **`0xf900fdc0`**，邮箱 **`0xf900fe00`**，旧 `f901...` 地址不可用。
- Flash：JEDEC **EF6017**，Winbond 8 MiB；配置+1584 B bootloader 在 `0x000000`，应用头+镜像在 `0x200000`，存档在 `0x7fe000..0x7fffff`。应用头含长度/目标地址/头CRC32/数据CRC32。
- 热点函数来自 hw/game/render/runtime；敌人数组及碰撞链是最频繁访问的状态，已移入 OCR，其他大实体数组和空间分桶头留 DDR。`link.ld` 的 44 KiB ASSERT 必须保留。

## 快速构建与验证

Windows 本机：`EFINITY_HOME=E:\Efinity`，`EFINITY_RISCV_TOOLCHAIN=E:\RISCV\toolchain\bin`，UART COM22 / **230400** / 8N1。

必须经 `call E:\Efinity\bin\setup.bat` 启动 Efinity Python，否则可能缺 encodings。从 WSL 调用 `cmd.exe /d /c`，工作目录用本工程。带复杂引号的 Python 用临时脚本，不拼 `-c`。本WSL启动的Windows进程PATHEXT曾仅有`.CPL`；构建cmd包装器在setlocal范围补齐Windows工具PATH与COM/EXE/BAT/CMD，避免setup.bat找不到powershell导致误报非ASCII路径。

- `scripts/dev.py --boot --observe 25`：编 C→JTAG 载入 DDR→完整读回比对→清 D/I cache→跳转启动。当前约 1.25 MB：编译约4秒、下载+读回32.5秒；旧60KB的1.9秒不能用于当前镜像。
- `--no-build` 仍会重载；`--attach` 才是不编译、不重载。`--send` / `--keys` 可发菜单键；`--grab --out ...bmp` 在发送/观察后抓图，同时保存 `.audit.log`。
- `scripts/build_firmware.cmd --init` 只把 tiny bootloader 写入三处64KiB初值，不把应用塞入 OCR。PowerShell 包装器调用 cmd；不要据脚本名推断有综合。
- `scripts/build_fpga.cmd` 才会执行 map/interface/pnr/pgm。官方 IP 重新 Generate 后先刷新 boot 初值。
- `scripts/verify_flash_boot.py` 默认只更新应用，分区备份/写入/独立读回后恢复 FPGA；`--configuration` 才同时写配置。串口核验应用长度、启动器CRC成功路径、8项自检、至少10次游戏报告及扫描/AXI零错误。
- Flash 写入用 JTAG Bridge，不用 FTDI 直连 SPI。板上 CRESET_N 未接 FTDI，**不能用软件触发物理冷复位**。JTAG 恢复配置后 Flash→DDR 启动可自动验；断电/按键冷启动须另行验证。
- COM22 不能同时被 dev/验证脚本/控制窗口占用。测试结束释放端口；正式游玩双击 `Play.bat`。

## 游戏与汉化

- `firmware/kit/runtime.c`：无MMIO、无堆、60Hz固定步长、Q24.8坐标，32px/Unity unit。9主动技能、14被动属性、6+6上限、三选一、1/3/5宝箱与进化、近战/远程/冲锋、Burn/Slow/Freeze、掉落/升级/结算。
- `scripts/export_kit.py` 从 ZIP 的 GUID/meta/rect/YAML 导出权威数值，28敌人、31刷怪组、3角色、2选关。原作两项选关都使用 Stage1/Map1。容量384敌人、192投射物、512掉落、48特效，敌人满时保留 pending，不能通过删除波次制造60fps。
- 默认无敌/自动移动关闭。测试 G/O 才打开。方向按住协议为 `'*' + 4bit mask`，菜单用方向上升沿；F确认、Q暂停返回、R重开、T硬/软、C切128/32。奖励菜单的Q不得丢局。
- 存档保存金币、角色解锁、14项永久强化，128×64B追加记录、两个4KiB扇区、CRC32；只在菜单/结算提交。源初始金币5000、初始战士、另两角各500。买刺客5000→4500并热重载后恢复已实测；电源中断和日志回绕未实测。
- 汉化：`firmware/locale/zh_CN.json` 96条，`scripts/build_font.py` 生成16×16文泉驿字库（210字/6720B）；字形与翻译表在DDR，二分查找。构建输入/执行字符集UTF-8；生成脚本须显式UTF-8读写。
- 三角色Idle/Run由PSB骨骼/蒙皮与动画曲线烘焙，各8帧、64×64，共786432B DDR帧数据；只把当前帧复制到DMA区。
- 内容追溯与明确差异：`docs/kit-port-status.md`、`art/kit/manifest.json`、`art/kit/animation/bake.json`。原作 MIT 声明保留，文泉驿按 Apache2 许可选项保留声明。不把旧 GPL Demo 素材重新并回游戏。

## 验证与重要坑

- 64 KiB + 队列 FPGA flow 全PASS：RAM **182/256**，最小slack **+0.021 ns**。本轮汉化/游戏只改应用，未重新综合。
- 队列 `tb_queue.sv` 旧黄金与96笔异步命令、依赖、反压、回绕、快照隔离/出错停止PASS。720p像素TB 920881点零错误；桥写反压4车道×长度1..20PASS；引擎8黄金+60随机PASS。旧 `tb_mux.sv` 的独立TB握手问题未修，不能称所有TB均通过。
- 主机ASan/UBSan：9技能满级进化逐一伤害验证、6+6/等级边界、经验跨级、菜单冻结/返回、世界边界、13分钟31波模拟PASS（seed123：frame44739，spawned7724，kills7652，pending0）。不等于完整实机通关。
- **最新中文应用Flash固化已完成**：应用1,248,496B，含头包1,248,528B，写到0x200000，独立读回一致；恢复FPGA后自动Flash→DDR→OCR启动，8项ST全0、10次报告欠载/AXI全0，存档4500金币/mask3保留。日志 `logs/flash_20260914_140518/`、`logs/flash_boot_uart.log`。物理断电/CRESET仍待确认。
- 中文短测30周期60fps、sc_delta60、fdrop0、underflow0、axi_errors0；中文菜单、暂停帧及高人口帧完整软硬件审计0差异（`kit_zh_stress.audit.log`）。**高人口长测确实出现掉帧**，不能将短测60fps外推至384敌人；相同种子/角色/输入策略、相近游戏时刻（frame10046..10466 vs10049..10469）各8周期：平均可见389.5 vs390.125，15.34→20fps（+30%），工作峰值均值5.366M→4.600M（−14%）。最新270秒测试max384敌人/max474可见，欠载/AXI全0，但真实掉帧3913vsync；详见HANDOFF。
- 完整软件参考重绘另一FB后逐像素审计，包括裁剪/全部重叠/文字。抓帧的RGB332颜色不是原始ARGB，截图不是物理显示器实拍；审计用原始32位像素。
- 串口报告已改为2048B非阻塞TX ring，在VBlank等待时发送；`skip_drop_once`已删除，报告开销也计入fdrop。开机首次报告和抓帧/软件相可有真实丢帧，须标明场景，禁止隐藏计数。
- FPGA DMA与CPU D-cache不一致：CPU读引擎结果/写给引擎的图块前后必须按既定顺序fence+`sync_cache()`（0x500f）。UI先完成DMA形状/图块，再失效cache写CPU文字。动态源块有命令引用时不能覆写。
- SoC128位端口忽略窄SIZE2，必须保留宽度桥。桥读FIFO深度必须匹配4位指针（16项）；写路径先gather完整字再present，防反压重复拍。
- 本CPU不支持mcycle CSR；计时用CLINT `SYSTEM_CLINT_CTRL+0xbff8`。三角表实际128项，256相位通过右移1取表，不能按256索引。
- 旧bitstream会造成合法BLEND被拒/右边脏条；先确认配置版本和开机ST，再改逻辑。现配置已固化，旧事故详见history。
- 窗口焦点按前台PID/顶层HWND判断，不能比较Tk客户区winfo_id与GetForegroundWindow。ctypes HWND必须指针宽度。中文窗口已实际Tk渲染并验证D松键/F/Q协议；实机右方向mask→松键→F进入永久强化，中文强化与最终主菜单截图审计均0差异。
