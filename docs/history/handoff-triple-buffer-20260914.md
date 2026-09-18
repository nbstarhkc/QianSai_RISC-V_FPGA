# 当前交接：透明拖尾、法书轨道与 DDR 三帧缓冲

更新：2026-09-14。上一轮 AFF1/柔边阴影/云端记录见 `docs/history/handoff-affine-shadow-20260914.md`。构建、仿真、固定场景A/B、180秒战斗、九技能审计和最终Flash固化均完成。板子留在正式中文主菜单，COM22已释放。

## 本轮处理

- 用户确认向外飞的是“旋转火球”。原 CircularAttack 本来沿 `_dir * velocity` 向外移动、逐次旋转发射角，汉化改为“放射火球”，保留原机制。CircularMotion“环绕法书”才绕玩家转，已修复出生时从中心拉到轨道的长线；展示也以玩家为圆心。
- 拖尾最长12模拟帧/0.2秒、最多三段、alpha≤88/255、宽1～4内部像素，渐淡，进化黄色保留透明度；地面之后、人物和敌人之前绘制，视野外先裁剪再算矩阵。
- 无旋转矩阵免去四次除法；可见实体两轮稳定9位基数排序，与背景DMA重叠。新增sim/world/hud/flush/wait/trail计时；旧cpu字段含刷新等待，不代表CPU忙时。
- DDR增加第三个帧缓冲，CPU可在已完成帧等待显示时绘制下一帧，减少60/30/20FPS档位等待。最多一帧排队，仅消隐期切换，仍等待真实DDR B响应及CPU cache写回。不减少敌人或波次。

## 架构与镜像

- Ti60F225，Sapphire RV32IM 100MHz，I/D cache各4KiB，用户官方Generate的CPU OCR仍64KiB。
- HDMI1280×720@60，内部640×360 ARGB8888。FB0=0x100000、FB1=0x200000、FB2=0x400000，各921600B，stride2560；图集/镜像仍0x300000..0x38deff。
- DMA窗口扩至[0x100000,0x500000)，AFF1另可读应用[0x800000,0xd00000)，不可写应用区。V(0x24)=0x42554633标识BUF3；旧配置自动回退阻塞双缓冲。
- 应用 **4,430,636B**，CRC32 **4272000737**；boot1584B。特效3,152,244B、角色帧786432B留DDR；中文102条、215字/6880B。
- __hot_end=f9008ad8、__bss_end=f900c9f8，44KiB热点/状态区余 **1544B**；__ddr_bss_end=00c55b50。栈顶f900fdc0、邮箱f900fe00、reload f9001000。
- 保留16命令队列、48KiB纹理缓存、RGBA乘色/RGB加亮、透明跳过、32→128位桥和扫描优先仲裁。第三帧占DDR，FPGA RAM仍 **244/256**。
- `logs/orbit_fpga_build.log`：map/interface/pnr/pgm全PASS；最小setup **+0.365ns**、hold **+0.026ns**，CPU setup **+2.477ns**。只有显示RTL/DMA范围变化触发硬件构建，后续C修改只编应用。

## 实机性能

同一应用、同一BUF3配置、同一冻结384敌人场景，J切换呈现，纹理缓存均开启。72秒原文 `logs/orbit_triple_benchmark_uart.log`，分析 `logs/orbit_triple_benchmark.json`；剔除3条过渡报告，不含抓帧。

| 模式 | 稳定报告 | 真实FPS | 世界绘制/周期 | HUD/周期 | 呈现等待/周期 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 阻塞呈现 | 7 | 20.00 | 3,647,428 | 238,395 | 1,109,650 |
| 三帧缓冲 | 18 | 25.69 | 3,648,030 | 238,378 | 942 |

FPS提升 **28.47%**，等待11.10ms→0.0094ms。两组引擎约3,170,250周期、工作峰值约3,889,000周期，主要收益来自消除呈现等待。欠载/AXI均0；384敌人场景仍不是60FPS。

前置CPU优化单独比较：旧配置 `orbit_before_stress_uart.log` 工作峰值均值4,291,303→`orbit_profile_uart.log`4,009,961周期（−6.56%），仍20FPS。不要把不同配置的周期变化与三缓冲收益混算。

180秒正常战斗（G/O测试无敌/自动移动）：`logs/orbit_final_game_uart.log/.json`，160个完整报告，首条过渡报告另行排除。最大384敌人/306可见，underflow/AXI均0；结束game_frame=9145、未通关。高人口（敌人≥250、scene=4）43条统计的平均真实FPS **43.74**，范围 **33.33～60.00**，不能声称全程60FPS。全部统计含菜单/低负载的综合FPS为53.60，真实丢失刷新1147次。

前置CPU优化但仍双缓冲的另一轮180秒战斗：高人口均30.67FPS，结束frame7903，掉刷新2529次。两次是自动游玩的不同实时时间轨迹，供实际体验参考，不替代上面冻结同场景的严格A/B。对比汇总 `logs/orbit_game_comparison.json`；两轮均不含抓图。

## 扫描感和验证边界

协议、所有权和计时含义见 `docs/triple-buffer.md`。没有复现“DDR未写完便被HDMI读取”：

- 旧双缓冲9帧/8,294,400像素，新三缓冲11帧/10次提交/10,137,600像素，全部像素一致，欠载/AXI均0。覆盖完整720p输出、行重复、不同步时钟、快慢绘图、旧帧重复与消隐期切换。日志 `orbit_video_present.log`、`orbit_video_triple.log`。
- `orbit_delayed_write_triple.log`：2,501次延迟B响应期间真实引擎/宽度桥未提前完成；48个黄金图、FB2目的区和上界检查通过。
- `orbit_queue.log`：Fill/Copy/Blend/颜色键、队列顺序/快照/回绕通过。旧独立tb_mux历史问题未在本轮处理，不能称所有历史TB通过。
- `orbit_host_final.log`：ASan/UBSan、移动中环绕半径、拖尾alpha/寿命、九技能伤害、全部31波和3项镜像校验通过。seed123：frame44699/spawned7724/kills7666/pending0；不等于实机通关。
- `orbit_triple_boot.log`、`orbit_triple_board.log`：当前应用完整DDR下载/读回，8项启动自检全0，queue/affine/triple_buffer均1。

最近邻剪切动画在低帧率下可能产生逐行跳动，这是候选解释，未通过显示器动态实拍确认。数字链路仿真和前帧审计不能证明用户看到的扫描感已经完全消失。

## 操作与最终状态

- Windows E:\Efinity、E:\RISCV\toolchain\bin，先call E:\Efinity\bin\setup.bat；COM22@230400独占，不并发板测工具。
- C/素材/翻译：dev.py --boot --observe 25，编译约5秒，当前DDR下载/完整读回实测111.2秒。不综合、不写Flash，只有--attach不重载。
- V循环九技能，B冻结384敌人，U切纹理重读，J切三缓冲/阻塞呈现，R退出诊断重开。正常开机G/O/诊断关闭。
- analyze_present_benchmark.py分析B/J固定场景；verify_effects_board.py --prefix orbit --gallery-only只做九技能审计。
- 固件抓图前present_wait，再审计最新显示帧；JTAG工具接受三种前帧地址。RGB332串口图与RGB888 JTAG图分清，抓图阻塞不混入性能测量。
- 最终固化（2026-09-14）完成：798,017B配置在0，4,430,636B应用（含头4,430,668B）在0x200000，均备份后写入并独立读回一致。`logs/flash_20260914_232210/`、`logs/orbit_flash_boot_uart.log`、`logs/orbit_flash_result.json`：Flash→DDR→OCR、CRC、8项自检和10组报告通过，underflow/AXI均0、BUF3默认启用。存档save_load=1/gold3657/characters3；正式中文主菜单scene0、frame0、rx0，测试模式默认关闭，COM22已释放。物理断电冷启动未测。
- 上轮59a688c和私有发布v2026.09.14-affine已上传云端。本轮未提交/推送；原有大量换行/BSP/IP改动保留。

## 完成度边界

9主动/14属性/28敌人/31波/3角色、菜单/升级/宝箱/进化/结算/存档已接入。敌人384、投射物192、掉落512、独立死亡512；满额保留pending，不删波次伪造FPS。

Unity tight mesh/HDR/滤波和骨骼帧仍有近似；缺失宝石GUID仍是替代图，音频未接。完整实机通关、全程高人口60FPS、存档断电中断/回绕、物理断电冷启动未验证。JTAG恢复后从Flash启动不能等同于实际断电。

## 最终画面

九技能 `logs/frames/orbit_00_bothside` 至 `orbit_08_to_nearest` 的完整32位像素审计均0差异；`logs/orbit_gallery_board.log`汇总PASS。战斗暂停图 `orbit_game_pause.audit.log`也为0。九图总览 `logs/frames/orbit_all_skills.png` 是RGB332串口回传；`orbit_game_rgb.png`和`orbit_ring_rgb.png`为板端前帧JTAG读回的RGB888、2倍最近邻预览。法书截图为诊断场景，白色玩家用于演示受击效果，不是正常持续白色。

经过验证的镜像及独立Flash读回SHA256记录：`logs/orbit_verified_images.json`。Flash只写配置与应用分区，最后8KiB存档未覆盖。
