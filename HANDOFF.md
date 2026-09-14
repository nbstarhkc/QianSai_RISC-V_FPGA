# 当前交接：九技能特效、柔边阴影与 AFF1 FPGA 引擎

更新：2026-09-14。以本文件的最终日志与 `firmware/build/layout.json` 为准。旧版本已保存在 `docs/history/`，不能再用 1.25 MB、182 RAM 或“旋转未实现”等旧结论描述当前工程。

## 用户目标与操作约定

用户要求尽可能优化 FPGA、还原 Survivors Roguelike Kit 1.7；保留中文、大程序 Flash→DDR、64 KiB OCR 热点和电脑直接下载 DDR 的快速验证。本轮新增技能完整旋转/范围缩放、敌人动画/Shader，最后反馈“地面阴影不真实”，已据此改善阴影。普通修复、上板与固化已有授权；不擅自提交、推送或覆盖用户原有修改。

OCR 已由用户官方 Generate 成 65536 B，不扩大、不手改厂商 netlist。只有 RTL/IP/启动器/时钟改变才综合布线；本轮新增硬件已完成 FPGA flow，随后柔边阴影仅编 C/导出素材、下载 DDR，未重跑 FPGA。

## 最终代码与内存

- Sapphire RV32IM 100 MHz，I/D cache 各 4 KiB，CPU OCR 64 KiB。HDMI 1280×720@60，内部640×360 ARGB8888双缓冲。
- 应用 **4,429,212 B**，CRC32 **2751058228**（十进制）；启动器1584 B。新增特效素材3,152,244 B，角色动画786432 B，中文216字/6912 B，均留DDR。
- DDR应用 `[0x800000,0xd00000)`；`__ddr_bss_end=0x00c555c0`。热点 `f9002000..cfff`，`__hot_end=f90088b4`、`__bss_end=f900c7c4`，44 KiB 热点/状态区余 **2108 B**。栈顶 `f900fdc0`、邮箱 `f900fe00`、reload `f9001000`。
- OCR只装固定热点和热状态，不是MMU缺页方案；普通DDR代码由硬件I-cache处理未命中。链接器同时检查OCR与DDR容量。
- FB0=`0x100000`、FB1=`0x200000`，stride2560、每帧0xe1000 B。基础图集与必要镜像 `0x300000..0x38deff`。角色动画/新增特效直接从DDR应用区采样，不再逐帧复制角色16 KiB。
- Flash8 MiB，JEDEC EF6017：配置0、应用头32 B+bin在0x200000、存档最后8 KiB `0x7fe000..0x7fffff`。最后实测保存值见启动日志，不用历史4500金币替代当前存档。

## 已实现视觉与游戏调整

- 九技能从原prefab层级、SpriteRenderer rect/pivot/颜色导出；BothSide恢复六层。旋转覆盖360°，C使用128方向查表；硬件逆矩阵不限这个方向数量。
- 释放时记录Area与进化状态，升级不会改变已经发出的投射物。原Random/Chain释放不缩放Area，保留该语义。原TrailRenderer时长0.1/0.5秒，渐细、渐色、进化染色、Random淡出均接入。
- 敌人正弦摆动由四边形端点→上下位移/剪切近似；受击0.1秒渐入+0.1秒渐出加白，Burn红色乘色，Slow/Freeze改变/停止摆动，显示原光圈。
- 原噪声纹理18帧溶解与青色边缘；512个独立死亡状态，不占活敌人槽、不参与碰撞。敌人阴影9帧淡出，物件18帧溶解+21帧阴影淡出。
- 根据用户阴影反馈，移除硬边深黑凸包：使用真实透明轮廓向右下投影，锚定缩小后精灵脚底，离线烘焙柔边与较深的接触阴影；补玩家、物件阴影。全部地面阴影先于实体绘制，不再覆盖前面的角色。每张纹理≤1024像素，接触与投影合成一次绘制，无新增FPGA资源或实时模糊。
- 地图恢复原材质3倍亮度。场景仍有原权重的稀疏地面细节。
- 暂停菜单“继续游戏/返回主菜单”，结束二次确认并保存本局金币。升级/宝箱Q不会丢奖励。102条中文。

## FPGA 优化和修复

- 新增 AFF1/op4：Q16.16逆矩阵、旋转/镜像/缩放/剪切、RGBA乘色/255 floor、RGB饱和加亮。连续ARGB纹理宽高1..64。
- **48 KiB纹理缓存**：8×1024像素小槽+1×4096像素大槽，全相联地址/形状匹配。与CPU/JTAG非一致，第一条op4强制失效；动态改写必须先排空队列、写回D-cache，再清纹理缓存。
- 二值alpha块免读背景，全透明块免读写；透明包围盒保守裁剪目的区并保持原采样坐标。驱动仅写变化APB寄存器，16项640bit命令队列保留完整配置快照。
- 敌人/尸体改稳定基数排序。热点敌人状态保留OCR，其余大数组DDR。扫描输出优先仲裁与32→128 AXI桥保留。
- 修复宽度桥未对齐长读在第32个宽字回绕卡死：`rf_head`比较改用`r_off[10:4]`。修复前`logs/affine_bridge_before_fix.log`可重复超时，修复后1024组桥读和整链黄金通过。
- 合并前景FIFO两路输入为一个物理RAM写口，避免Efinity推断成大寄存器阵列超资源。
- 最终map/interface/pnr/pgm全PASS，**RAM244/256**，最小setup **+0.300 ns**、hold **+0.026 ns**，CPU100MHz setup **+2.579 ns**。日志 `logs/affine_fpga_build4.log`，时序 `outflow/riscv_hdmi.timing.rpt`。
- Efinity GUI曾重新保存旧XML源列表，因此 `blit_dma.v` include两个带guard的新RTL文件；不能单独移除include而遗漏工程列表。

## 验证结果

- `logs/shadow_host_tests.log`：最终应用 ASan/UBSan，通过矩阵/裁剪/方向/颜色、视觉生命周期/冻结/槽复用/释放尺寸/拖尾/返回保存、9技能逐一伤害、全部31波模拟。seed123：frame44699、spawned7724、kills7666、pending0。主机全波次不等于实机通关。
- `tests/test_memory_image.py`：大镜像/损坏/截断与空镜像3项PASS。
- RTL：独立affine44黄金、包含宽度桥48黄金、4lane×1..256拍共1024组读、旧Fill/Copy/Blend与队列顺序/回绕/反压通过。旧独立tb_mux问题未在本轮解决，不能说所有历史测试全部通过。
- `logs/shadow_board.log`：最终应用编译5.2秒，4,429,212 B DDR下载+完整读回111.4秒；8项启动自检全0、AFF1/queue=1。新版阴影首个技能展示4报告60FPS、fdrop0、underflow0、AXI0；完整像素审计0差异。
- `logs/frames/shadow_00_bothside`到`shadow_08_to_nearest`：九技能完整32位像素审计全部0差异；硬件截图核验方向、大小、颜色、受击、光圈、溶解和地面层次。
- 最初18秒/模式的无缓存组只有3个稳定报告，严格检查拒绝；记录保存在 `shadow_final_benchmark*_short.*`，随后延长为24秒/模式。分析明确剔除B/U切换后的首条混合报告，不掺入抓帧阻塞。

固定384敌人、相同画面与材质（`logs/shadow_final_benchmark.json`）：

| 模式 | 稳定报告数 | 实际FPS | 工作峰值均值/周期 | 绘图引擎均值/周期 |
| --- | ---: | ---: | ---: | ---: |
| 正常纹理缓存 | 14 | 20.00 | 4,290,848 | 3,172,682 |
| 每命令强制重读纹理 | 5 | 15.00 | 5,148,229 | 4,384,792 |

缓存使这个场景FPS提高33.3%、工作峰值减少16.7%、引擎周期减少27.6%；两个模式underflow/AXI均0。3条模式过渡报告已排除，原始UART仍完整保存。以上是新柔边阴影版本内的缓存对比；旧敌人状态DDR→OCR的15.34→20FPS不是本轮收益。

全色深板端前帧：`logs/frames/shadow_rgb.png`，JTAG读取实际显示FB、RGB888，无颜色重绘；柔边阴影在此图中比RGB332串口图准确。九技能总览 `logs/frames/shadow_all_skills.png` 为RGB332回传，不是显示器实拍。

`logs/shadow_game_uart.log/.json`：180秒真实板端战斗（G/O测试无敌与自动移动），133个完整统计报告，首条过渡报告另行排除且保留原文。max300敌人、max325可见；累计真实丢帧2749次vsync，最慢统计周期131次vsync/60帧，underflow/AXI均0。结束frame7280、level25、kills368、11组刷怪已开始、pending0；`won=false`，未通关。低负载60FPS、高负载主要30FPS，不能外推为全程60FPS。

`logs/frames/shadow_game_pause.bmp/.audit.log`：实战暂停画面完整像素审计0差异。

暂停返回路径实测：从暂停`DFDF`选择返回、进入确认、选择确认，最终scene0。`logs/shadow_menu_uart.log`、`logs/frames/shadow_main.bmp/.audit.log`，像素审计0差异；本局金币已保存。

**最终固化（2026-09-14）已完成**：4,429,212 B应用（含头4,429,244 B）在0x200000、806,900 B FPGA配置在0，两者备份后写入并独立读回完全一致。恢复游戏配置后，Flash→DDR→OCR启动通过，8项自检全0、至少10报告无欠载/AXI错误。日志 `logs/flash_20260914_183844/`、`logs/shadow_flash_boot_uart.log`；保留现有存档。物理断电启动仍未验证。

最终Flash启动 `save_load=1`、gold=3607、characters=3，包含本局新增100金币；开机scene0，测试无敌/自动移动/诊断默认关闭，板子留在正式中文主菜单，COM22已释放。该验证是JTAG恢复配置后从Flash加载应用，不能代替物理断电测试。

## 使用与继续维护

Windows环境 `E:\Efinity`、`E:\RISCV\toolchain\bin`，COM22@230400独占。先`call E:\Efinity\bin\setup.bat`；WSL用cmd包装器，避免裸PATHEXT缺失导致工具错误。

- `scripts/dev.py --boot --observe 25`：编C→DDR→全量读回→清缓存→启动。不综合、不写Flash。`--no-build`仍重载，只有`--attach`才不重载。
- `scripts/verify_effects_board.py --prefix shadow`：新加载后先V并保存`shadow_00_bothside`，再顺序九技能抓帧+固定384敌人缓存对比。`--benchmark-only`保留已有九图，只补对比。
- `scripts/verify_kit_board.py --restart --seconds 180 --out logs/shadow_game_uart.log`：R退出诊断重开，G/O用于测试，自动领取奖励。第一条混合报告保留原日志并单独标记排除；不是无敌模式全程60FPS承诺。
- `scripts/capture_frame_jtag.py --out logs/frames/current_rgb.bmp`：短暂停CPU读取显示中的DDR前帧，保留RGB888，避免UART RGB332预览的颜色量化。性能测试之外运行；不编译/烧录，不代替像素审计或显示器实拍。
- `scripts/verify_flash_boot.py --configuration`：本轮硬件与应用都更新。备份、写入、独立读回、恢复JTAG配置，自动核验Flash→DDR→OCR、8项自检与10报告。
- 双击`Play.bat`进入中文键盘窗口。WASD/方向键移动、菜单选择，F/空格确认，Q暂停/返回，R重开。V/B/U仅诊断；正常启动G/O与诊断关闭。

## 仍有边界

不是Unity tight mesh/HDR/滤波逐像素一致：RGBA8饱和、最近邻、四边形变形、定帧拖尾和离线动画存在近似。柔边地面阴影是用户要求的视觉改善，不声称原Shader完全等价。原敌人没有Animator；未引用的DistortedSprite/Skill.shader不强套到技能。

原ZIP缺失经验宝石/物件阴影共用GUID `a86470a33a6bf42c4b3595704624658b`，宝石使用临时图，物件阴影由本体生成。音频未接；三角色骨骼帧未与Unity逐帧校准。原两选关同为Stage1/Map1。

完整实机通关、高人口全程60FPS、存档断电中断/扇区回绕、物理断电启动仍未验证。FTDI没有连接CRESET，JTAG恢复后的Flash启动不能冒称物理冷启动。


## 云端归档

用户已明确要求上传云端，本次提交与推送获得授权。当前源码上传 `origin/main`；经过板测的镜像、截图和测试证据放到同一私有仓库的 `v2026.09.14-affine` 发布附件。烧录镜像沿用本文件验证过的最终文件，不重新编译。纯换行差异与仿真工作文件保留本地，官方64KiB IP、游戏代码、素材、测试和文档一起归档。
