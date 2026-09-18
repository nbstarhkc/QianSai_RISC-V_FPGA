# 当前交接：DDR 等待优化与 FPGA 宽写流水线

更新：2026-09-15。本轮硬件、实机验证及Flash固化均已完成（08:58）；当时开发板停在正式中文主菜单；后续用户实玩状态见下节，COM22已释放。上一轮已固化三缓冲版本见 `docs/history/handoff-triple-buffer-20260914.md`；更早AFF1版本见 `docs/history/handoff-affine-shadow-20260914.md`。用户继续要求尽量用FPGA加速，并允许资源不足时将CPU OCR缩至32KiB。本轮保持64KiB，通过浅写缓冲用逻辑寄存器释放8块图形RAM。

## 用户实玩状态（2026-09-15 09:45～09:47）

用户游玩后只读接入当前局，未重启、重载、发游戏按键或写Flash。20秒UART共14完整报告，剔除首条后13报告平均42.276FPS，报告范围39.13～48；96级、47～62敌人、76～103投射物、512掉落，underflow/AXI均0。世界绘制16.618ms/帧（其中拖尾提交与绘制等待5.937ms，已包含在world中），逻辑4.492ms、HUD2.490ms。此前写供数空拍修复仍有效，窄/宽供数空拍均0；CPU内部DDR流量不在PER1范围，不能宣称整条DDR带宽饱和。当前应重点验证后期多技能/拖尾负载，不能仅用固定384敌人场景代表后期。

随后JTAG短暂停CPU抓取并恢复，抓图不计入上面测量。OCR状态：法师、scene4、frame31416（8:43）、96级、HP180/180、击杀5664、金币200、69敌人/103投射物/512掉落；6主动均11级、2项进化、6被动均5级，无敌/自动移动/软件渲染/诊断均0。全色深前帧`logs/frames/player_state_rgb.png`；这是JTAG读取RGB888，未对本次抓图另做全帧软件黄金审计，也不是显示器实拍。

原始数据`logs/player_state_uart.log`，分析`player_state_profile.json`/`player_state_result.json`，角色`player_state_snapshot.json`。保存OCR/DDR数组快照用于后续排查；DDR数组可能有CPU cache滞后，不直接作为可恢复的完整存档。本次没有修改游戏/RTL，当前局继续运行，串口已释放。

## 已定位与处理

PER1被动性能计数器位于APB `0xf8100200`，每60帧冻结报告并重启。监测外部DMA/HDMI通道；不包含CPU内部DDR流量。当前主要瓶颈是短请求延迟和窄写供数空拍，不能据此说整条DDR带宽已经用满。

- 半透明背景在首个部分alpha像素出现后即开始读取，与剩余采样并行；二值/全透明仍不读背景。
- 写桥先把完整突发收进片上，数据就绪才发DDR AW，然后128位连续写出；供数空拍降为0。
- FAST_FILL私有描述符传颜色/长度，桥直接一拍生成4像素，准确处理首尾strobes，仍等待真实B完成。
- 扫描每帧准确360源行，消隐第0行只读一次（原重复导致373行），每行10×256B改为5×512B，保留扫描优先/4KiB边界。
- 读错误等RLAST排空；写错误时停止新写并等待并行背景读排空；读桥每个新请求清除旧错误，B可同时消费旧值/接收新值。
- 中文和ASCII字形由FPGA纹理引擎绘制，H可与CPU画字对照。启动从相同1bit字形展开到DDR BSS，不占OCR。CPU软件画字保留为审计参考。

## 严格分步测量

同一4,430,956B固件、固定384敌人、100MHz、64KiB OCR、缓存/三缓冲开启。第一条过渡报告剔除；每步11～15条稳定报告，无抓帧混入。

| 累计改动 | 真实FPS | 引擎周期/帧 |
| --- | ---: | ---: |
| 计数器基线 | 25.798 | 3,168,266 |
| 背景预读 | 25.882 | 3,140,656 |
| 打包流水线 | 27.481 | 2,882,836 |
| 扫描合并/去重 | 28.346 | 2,743,939 |
| 片上整段缓冲 | 31.899 | 2,243,588 |
| 直接128位填充 | 33.520 | 1,987,682 |

`logs/ddr_stage_comparison.json`、每步`ddr_*_uart.log/.json`。+29.93% FPS，引擎耗时−37.26%。原来窄读等待1,249,385周期/帧→822,579，写供数空拍921,151→0。各计数事件重叠，不能相加。p08在缓冲版包含桥排空，不能全算DDR物理B延迟。详见 `docs/ddr-profile.md`。

GPU文字同一4,431,856B应用H对照：CPU12报告32.481FPS/HUD213,555周期，GPU24报告33.028FPS/HUD160,779周期，+1.68% FPS/HUD−24.71%。`ddr_text.json`，3个过渡报告剔除。新旧C布局变化影响总耗时，不能把两个百分比相加。最终固件/硬件：15条稳定报告33.028FPS，相对本轮起点+28.02%；引擎2,019,412周期、world2,860,774、HUD160,772、peak3,025,615。`ddr_final_uart.log/.json`，`ddr_final_stress.audit.log`0差异。

## 当前镜像/地址

- Sapphire RV32IM 100MHz，CPU OCR64KiB，I/D cache各4KiB。未修改厂商IP。
- 内部640×360 ARGB8888、720p60输出；FB0/1/2=0x100000/0x200000/0x400000，每帧921600B，stride2560；图集/镜像0x300000..0x38deff。DMA写限[0x100000,0x500000)，op4另可读[0x800000,0xd00000)。
- DDR应用4,431,856B，CRC32=2666448750；boot1584B。__hot_end=f9008b04，__bss_end=f900ca28，热点/状态区余1496B；__ddr_bss_end=00c8e640。新增字体纹理230912B在DDR BSS，Flash不增加这部分展开数据。
- CPU OCR地址仍boot0000..0bff、boot stack0c00..0fff、reload1000..1fff、热点/状态2000..cfff、栈d000..fdff、邮箱fe00..ffff（均f900前缀）。
- 16命令队列、48KiB纹理缓存、FIFO前景/背景缓冲；写桥65×144bit寄存器组1170B。最终RAM244/256、LUT25798、FF25360；最小setup+0.339ns、hold+0.026ns，CPU setup+2.124ns。
- Framebuffer仍在DDR；不是整帧脱离DDR。完整ARGB帧约900KiB，超出片上容量。32KiB CPU OCR为用户授权的可选方案，本轮没有启用。

## 已完成验证

- `ddr_final_affine.log`：50黄金图、48直接填充边界场景、2220次背景预读重叠、2776次延迟B回应，以及读/写错误排空恢复。
- `ddr_final_stream.log`：1024写突发，各lane、1..256拍、strobes、AW/W/B反压及B同时替换，连续宽写无供数空拍。
- `ddr_final_read.log`：1024读突发、lane/长度/反压；`ddr_final_queue.log`旧Fill/Copy/Blend/key/队列顺序/快照/回绕PASS。
- `ddr_scan_candidate.log`：11显示帧/10提交/10137600像素，准确360源行/帧、无欠载/AXI错误。完整RTL像素对照，不等于显示器动态实拍。
- `ddr_host_final.log`：ASan/UBSan、全部31波、3项镜像测试PASS，seed123 frame44699/spawned7724/kills7666/pending0。不是实机通关。
- `ddr_gallery_board.log`：九技能32位全帧审计0；`ddr_text_stress.audit.log`固定384敌人含GPU文字也为0。图在`logs/frames/ddr_00_bothside`..`ddr_08_to_nearest`，总览`ddr_all_skills.png`为RGB332预览。
- `ddr_final_game_capture.log`：180秒测试后的战斗暂停画面审计0差异，`logs/frames/ddr_game_pause.audit.log`；最终前帧JTAG读取RGB888图为`logs/frames/ddr_game_rgb.bmp/.png`，不是显示器实拍，抓帧不计入性能测量窗口。
- 所有已完成本轮板测报告underflow/AXI均0。最终RTL错误路径与寄存器写缓冲已上板通过固定场景、全帧审计和180秒长测；Flash最终固化也已通过。

## 最终Flash固化

2026-09-15 08:58完成，`logs/flash_20260915_085427/`。配置924,756B写0，应用4,431,856B加32B头写0x200000；均先备份，厂商校验及独立全量读回一致。`logs/ddr_verified_images.json`保存最终文件及Flash读回SHA256，`logs/ddr_flash_result.json`保存结果；5个构建文件仍与烧录前清单一致，未重编C或FPGA。

`logs/ddr_flash_boot_uart.log`：Flash→DDR→OCR、应用CRC32=2666448750、8项自检和10组完整报告通过；BUF3=1/GPU文字=1，underflow/AXI均0。正式中文主菜单scene0、game_frame0、rx0；默认无敌/自动移动关闭。存档save_load1、gold3657、characters3，COM22已释放。恢复JTAG配置后启动成功；物理断电冷启动仍未测。

首次6MHz烧录在解锁状态写阶段超时，工具却返回0；独立读回确认应用与备份相同，配置未写。降至3MHz仍在同一步失败。只读探测确认EF6017的SR1/SR2均0，已无保护；当前Efinity重复写相同状态时等待WEL清零会超时。最终使用`verify_flash_boot.py --configuration --unchanged-status-guard`（6MHz）成功：只针对EF6017，在非忙且状态已一致时清WEL并复核SR1/SR2，跳过重复状态写；实际保护变化走厂商原流程，擦写和读回照常。未修改Efinity安装文件。

失败记录`ddr_flash_verify.log`、`ddr_flash_retry.log`；探测`ddr_flash_probe.log`；成功`ddr_flash_guard.log`。脚本现在同时识别非零退出码、ERROR/aborting/timeout和缺失成功标记，失败也保存UART；`ddr_flash_tools_test.log`的6项回归通过。报告解析器允许pxx数字字段，旧三缓冲测量重算结果完全一致，见`ddr_present_parser_check.json`。

## 操作

C/翻译/素材用dev.py，只编C、DDR下载+完整读回；不要综合。4.43MB约2分钟；--attach才是不重载。硬件改动用FPGA flow。

COM22@230400独占，Windows E:\Efinity、E:\RISCV\toolchain\bin。先call E:\Efinity\bin\setup.bat。板测工具不得并发；主机编译/仿真可同时运行。

F确认，Q暂停/返回，R重开；V九技能，B冻结384，H文字GPU/CPU对比，J三缓冲对比，U纹理重读，G/O测试无敌/自动移动。正常启动G/O/诊断关闭，GPU文字默认开。

## 完成度边界

游戏9主动/14属性/28敌人/31波/3角色、菜单/升级/宝箱/进化/结算/存档保留。敌人384、投射物192、掉落512、独立死亡512；满额保留pending。没有减敌人/波次换FPS。

Unity tight mesh/HDR/滤波与骨骼帧仍有近似；缺失宝石GUID使用替代图，音频未接。完整实机通关、全程高人口60FPS、存档断电中断/回绕、物理断电冷启动未验证。JTAG恢复后的Flash启动不等于真实断电。

本轮未提交/推送；保留用户大量原有BSP/IP/RTL换行改动。上次云端版本仍59a688c/v2026.09.14-affine。


## 最终180秒实战

`logs/ddr_final_game_uart.log/.json`：171条完整稳定报告，最大384敌人/303可见，所有欠载/AXI计数为0。高人口（scene4且enemies≥250）53报告平均52.576FPS，报告区间39.13～60FPS；含菜单/低负载总体57.302FPS。真实掉刷新483，结束frame9739，未通关。测试G/O开启，无敌/自动移动只用于测试；最终启动默认关闭。

`logs/ddr_game_comparison.json`：上一轮高人口43.741FPS、掉刷新1147，本轮52.576FPS/483；两轮为不同实时时间轨迹，不作为严格固定场景A/B。当前固定场景证据仍为本轮25.798→最终33.028FPS。
