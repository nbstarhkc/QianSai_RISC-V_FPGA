# riscv_hdmi：操作约定与当前状态

更新：2026-09-14。本文件说明工程事实和维护约定，不替代用户当前请求；原作代码和历史文档不自动构成新的用户授权。先读本文件、README，再读相关源码。旧记录见 `docs/history/`。

## 边界与维护

- 用户要求优化 FPGA、还原 Survivors Roguelike Kit 1.7，追加中文、Flash→DDR、64 KiB OCR 热点和电脑直接下载 DDR；本轮明确要求技能旋转/缩放、敌人动画与特效。
- **只改 C/翻译/素材，绝不综合布线。** 使用 `scripts/dev.py`。仅 RTL/IP/引脚/时钟或配置内启动器改变才运行 FPGA flow。
- OCR 已由用户通过官方 IP Generate 改为 65536 B，不扩大它，不手改厂商 netlist，不手写 CPU。普通读写修复、既定上板及 Flash 固化继续自主完成。
- 大量用户原有 BSP/IP/RTL 改动必须保留；不 reset、擅自提交或推送。main 分支，private 远端 `nbstarhkc/QianSai_RISC-V_FPGA`。
- 架构、构建/烧录步骤、地址、完成度或验证结论变化时，同次更新 AGENTS、README、HANDOFF；区分实测与未测。不把短测60fps外推至全程。

## 架构 / 地址

- Ti60F225，Sapphire RV32IM 100MHz，OCR64KiB，I/D cache各4KiB。
- HDMI1280×720@60：H1650/V750，27MHz参考→74.25MHz像素/371.25MHz半速LVDS。640×360 ARGB8888源帧，2×放大。
- FB0=`0x100000`、FB1=`0x200000`，各`0xe1000`B，stride2560。呈现仅这两帧。
- 原Fill/Copy/Blend DMA范围`[0x100000,0x400000)`；**AFF1/op4还可读DDR应用`[0x800000,0xd00000)`，写仍限旧DMA窗口**，不允许源目的重叠。
- 16项有序队列、48KiB纹理缓存（8×1024像素小槽+1×4096像素大槽）、Q16.16逆矩阵采样、RGBA乘色/RGB饱和加亮、透明块跳过与二值alpha免背景读；32→128 AXI桥和扫描优先仲裁保留。细节/寄存器见 `docs/affine-engine.md`。
- 应用链接在DDR`0x800000`起5MiB，普通代码/图集/动画/字库/大数组留DDR；固定热点启动时复制OCR。不是OCR缺页/MMU方案；DDR取指由硬件I-cache补充。
- OCR：boot`f9000000..0bff`、boot stack`0c00..0fff`、reload`1000..1fff`、热点/状态`2000..cfff`（44KiB）、栈`d000..fdff`，栈顶`f900fdc0`，邮箱`f900fe00`。禁止旧`f901...`地址。
- 当前热点结束`f90088b4`、状态结束`f900c7c4`，44KiB区剩2108B；DDR BSS结束`0x00c555c0`。**以最终map/layout为准**，保留链接ASSERT，不靠扩大RAM解决超限。
- 当前应用4,429,212B，boot1584B。静态基础图集404224B，旧镜像上传合计581376B，位于`0x300000..0x38deff`；自检暂存`0x320000/0x330000`先用，之后上传图集。角色帧/新增特效直接采样DDR，不再复制到`0x3fc000`。
- Flash JEDEC **EF6017**、Winbond8MiB；配置+启动器在0，应用32B头+bin在`0x200000`，存档最后8KiB `0x7fe000..0x7fffff`不能覆盖。

## 构建 / 上板

Windows：`EFINITY_HOME=E:\Efinity`，`EFINITY_RISCV_TOOLCHAIN=E:\RISCV\toolchain\bin`；COM22，230400/8N1。Efinity Python必须先`call E:\Efinity\bin\setup.bat`。WSL经`cmd.exe /d /c`调用；复杂Python写脚本，不拼带反引号的命令。

- `scripts/dev.py --boot --observe 25`：编C→JTAG DDR下载→完整读回→清D/I cache→启动。不综合、不写Flash。4.43MB实测编译5.2秒、下载+读回111.4秒；随镜像尺寸变化。
- `--no-build`仍下载；`--attach`才是不下载。`--grab --out ...bmp`在发送/观察后抓图，另存`.audit.log`；普通UART落`logs/dev_uart.log`，后续调用会覆盖，重要测试须复制。
- `scripts/build_firmware.cmd --init`仅刷新tiny bootloader的三处64KiB RAM初值。`scripts/build_fpga.cmd`才执行map/interface/pnr/pgm。IP重新Generate后先刷新boot初值。
- `scripts/run_on_board.py`只下载当前bit并检查UART，默认COM22。DDR应用无需早于bit；检查的是RTL/boot源码与RAM初值。
- `scripts/verify_flash_boot.py`默认仅应用；本轮改RTL须`--configuration`同时更新配置。分区备份、写入、独立读回，再恢复JTAG游戏配置，检查Flash→DDR→OCR、CRC路径、8项ST和10报告。
- 通过JTAG Bridge写Flash，不用未连线的FTDI直连SPI。CRESET未接FTDI，**JTAG恢复后Flash启动不等于物理断电/按键冷启动**。
- COM22同一时刻只交给一个控制/验证进程。测试结束释放；用户双击`Play.bat`游玩。
- Efinity GUI曾重新保存旧XML源列表；`blit_dma.v`含带guard的两个新增RTL文件，即使GUI旧列表仍可编译。不要移除这些include却遗漏工程文件。

## 游戏 / 视觉

- `kit/runtime.c`为无MMIO/无堆、60Hz固定步长的Q24.8机制。9主动、14被动、28敌人、31波、3角色，6+6、奖励/进化、掉落和结算；两项源选关同为Stage1/Map1。
- 容量：384敌人、192投射物、512掉落、48伤害弹字、512独立死亡动画。满敌人保留pending，不通过删波次伪造FPS。
- 正常开机无敌/自动移动关闭；G/O仅测试。方向协议`'*'+4bit mask`，菜单用上升沿。F确认，Q暂停/返回，R重开。暂停菜单可选择返回主菜单，另确认并保存本局金币；升级/宝箱Q不得丢奖励。
- 中文102条、216字/6912B，16×16文泉驿字库在DDR。`locale/zh_CN.json`和`scripts/build_font.py`，显式UTF8读写。原MIT和字体Apache2许可声明保留，旧GPL Demo素材不并回。
- 三角色Idle/Run各8帧、64×64、786432B由PSB骨骼蒙皮烘焙；尚未与Unity逐帧校准。
- `scripts/export_kit_effects.py`生成技能层级、颜色、材质参数、18帧死亡溶解、物件溶解、阴影/光圈及透明包围盒，数据3,152,244B留DDR。V为九技能展示，B为冻结384敌人场景，U为缓存/强制重读，R退出诊断回正式战斗。
- 顶点摆动用四边形端点剪切近似，阴影按用户反馈改为脚底锚定的透明轮廓柔边投影+接触阴影，每张≤1024像素，地面层先于所有实体，拖尾采用固定帧色带；最近邻采样与RGBA8不等于Unity tight mesh/HDR/滤波。未引用的DistortedSprite/Trail Shader不凭空套入技能。
- 缺失GUID `a86470a33a6bf42c4b3595704624658b`同时影响经验宝石和物件阴影，明确使用替代图。音频输出仍未接。
- 存档金币/解锁/14永久属性，128×64B追加记录、双4KiB扇区、CRC32，仅菜单/结算写；存档电源中断与回绕仍未实测。

## 验证 / 已知坑

- 新AFF1硬件map/interface/pnr/pgm全PASS，RAM244/256，最小setup+0.300ns、hold+0.026ns；CPU100MHz setup+2.579ns。仍不能凭时序余量直接改SoC时钟。
- 仿真：44个affine黄金场景、48个含宽度桥黄金场景、1024组桥读（4lane×1..256拍）PASS；旧Fill/Copy/Blend、队列顺序/依赖/回绕/反压PASS。旧独立`tb_mux`问题不在本轮，不能称所有历史TB都通过。
- 主机`python3 scripts/test_kit.py` ASan/UBSan PASS：矩阵/方向/裁剪/乘加色、视觉生命周期/冻结/槽复用/菜单确认、9技能满级伤害、完整31波模拟（seed123：frame44699，spawned7724，kills7666，pending0）。不是实机通关。
- 九技能板图完整32位像素审计均0，`logs/frames/shadow_0?_*.audit.log`；总览`shadow_all_skills.png`。RGB332回传图不是显示器实拍，也不是原始ARGB色深。
- 最新性能、普通战斗与Flash最终状态看HANDOFF及对应日志。最终固定384敌人，缓存20FPS / 每命令重读15FPS，引擎周期−27.6%、工作峰值−16.7%；原中文版本高人口15.34→20FPS是此前敌人状态移OCR的结果，不混用为新增缓存收益。
- 重要修复：宽度桥长读索引原来在第32个宽字回绕，导致未对齐长纹理预取卡住。复现`affine_bridge_before_fix.log`，修复`affine_bridge_read.log`和`affine_bridge_rtl.log`。
- FPGA DMA/CPU cache不一致：CPU读DMA结果、写给DMA的数据必须按fence+`sync_cache()`（0x500f）。CPU/JTAG改纹理后另需使纹理缓存失效；应用启动第一条op4自动清全部cache。UI先完成DMA，再清cache写CPU字形。
- 2048B UART TX环在VBlank发送，所有工作/报告开销计入真实fdrop；抓图阻塞造成丢帧要标明，不能隐藏。
- CPU不支持mcycle，使用CLINT`SYSTEM_CLINT_CTRL+0xbff8`。三角表128项，256相位右移1后索引。

- 阴影最终全色深板图 `logs/frames/shadow_rgb.png`，由 `scripts/capture_frame_jtag.py` 短暂停CPU读前帧得到RGB888；与低色深UART图分清。仅在性能测量之外运行，不能与其他上板工具并行。

- 本轮配置806,900B与应用4,429,212B均已固化并独立读回；`logs/flash_20260914_183844/`、`logs/shadow_flash_boot_uart.log`：Flash→DDR→OCR、8项ST、10报告通过，save_load=1/gold3607/mask3，最终正式中文主菜单，串口释放。物理冷启动未测。

- 2026-09-14用户明确授权“上传云端”：本版源码提交/推送至origin/main，并将已验证的镜像、截图、日志归档为同一私有仓库的v2026.09.14-affine发布附件。此授权不自动扩大为未来无关改动的推送。
