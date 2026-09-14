# 当前交接：中文 Kit + 64 KiB OCR / DDR

更新：2026-09-14。本文件描述目前实际工程状态；操作约定见 AGENTS.md，命令见 README.md。此前庞大交接记录已保留到 `docs/history/HANDOFF-before-kit-zh-20260914.md`，旧地址和老游戏性能不可照搬。

## 用户需求

原目标是尽可能优化FPGA性能、完整移植Survivors Roguelike Kit 1.7；追加Flash→DDR启动、固定热点进OCR、电脑直接下载DDR的快速C回路，OCR已由用户Generate为64KiB；最新是游戏汉化。不要反复询问已获授权的上板/应用固化步骤，也不要把当前移植版称为Unity完全1:1。

## 当前代码与内存

- DDR应用链接于 `0x00800000`，5MiB窗口；应用约1.25MB，远大于OCR。
- Flash配置在0，应用包在 `0x200000`，32B头带头CRC和数据CRC；CPU SPI启动器1584B，JEDEC EF6017。
- 热点区 `f9002000..cfff`；栈顶 `f900fdc0`；邮箱 `f900fe00`；reload跳板 `f9001000`。
- `link.ld`：hw/game/render/runtime函数进入OCR，`.data/.bss`小状态及最热的384×32B敌人、768B碰撞链在OCR；投射物/掉落/特效/分桶头留 `.ddr_bss`。当前 `__hot_end=f90081f8`、`__bss_end=f900c054`，热点+状态**41044 B / 45056 B**，余4012B；DDR使用截至 `0x00938110`。
- 应用实际bin **1,248,496 B**；boot1584B。必须以最终 `firmware/build/layout.json` / map 为准，别沿用旧60KB尺寸。
- 图集基础404224B，共71图；只镜像敌人/技能，上传共581376B，到 `0x38df00`；当前玩家64×64帧在 `0x3fc000..0x400000`。不要越过DMA上界。
- 16项硬件有序命令队列、32→128桥、720p60仍为已构建版本，本轮汉化与游戏**没有重新综合布线**。

## 已完成内容

1. Kit数据导出：9技能、14属性、28敌人、31刷怪组、3角色、2选关、永久强化价格/属性表，来源和原文保存在manifest。原两选关共用Stage1/Map1。
2. C机制：主菜单、买角色、永久强化、自动攻击、近战/远程/冲锋、三种Buff、经验/磁吸、6+6技能、三选一、1/3/5宝箱、进化、道具、暂停、死亡/胜利结算。384敌人满额保留pending，不通过删波次伪造高帧率。
3. 动画：从PSB图层、蒙皮、骨骼与动画曲线离线烘焙，战士/刺客/法师Idle/Run各8帧、64×64，786432B放DDR。只有当前帧流入图集DMA窗口。
4. 汉化：96条简体中文，文泉驿16×16字库210字/6720B放DDR；UTF8混排，中英数字绘制有裁剪，字形/翻译二分查找。游戏菜单、提示、HUD、角色/技能/属性/敌人名称及电脑控制窗口已汉化。源和字体声明分别在 `art/kit/LICENSE` 和 `art/fonts/`。
5. 按键：方向mask上升沿用于菜单；Q暂停/返回；**升级/宝箱时Q保留奖励，不再丢掉本局**。PC窗口D、松键、F、Q协议在真实Tk窗口内验证。正式游戏默认无敌/自动移动关闭；G/O仅测试。
6. Flash存档：末尾8KiB，128×64B追加记录，CRC32，双4KiB扇区；菜单/结算才写。购买刺客5000→4500，mask3，读回+DDR热重载恢复（save_load=1）实测成功。断电中断和扇区回绕仍未实测。
7. 性能：非阻塞2048B UART TX ring，在VBlank等待中排空，删除skip_drop_once，所有报告开销计入真实fdrop；热点敌人状态从DDR迁入OCR。大数组不全挤入OCR。

## 验证证据

- FPGA此前flow map/interface/pnr/pgm全PASS，RAM182/256、最小slack+0.021ns。队列、桥反压、引擎黄金随机、720p像素仿真通过，细项见AGENTS。
- 本机改C→DDR流程：编译3.7～4.1秒，1,248,496B下载+完整读回32.5秒，八项开机ST全0，queue=1。不是只检查OpenOCD返回码。
- 中文短测30个周期60fps、sc_delta60、fdrop0、underflow0、axi_errors0，最高16敌人；`logs/kit_zh_game_uart.log`。
- 板端中文主菜单/暂停截图：`logs/frames/kit_zh_main.png`、`kit_zh_game.png`，对应 `.audit.log` 全32位像素软硬件比对0差异。RGB332帧回传不是显示器实拍。
- 真实Tk中文窗口：`logs/frames/control_zh.png`；测试脚本在 `logs/check_control_window.py`，使用模拟Link隔离串口、实际创建Tk及轮询控件。屏幕截图须先SetProcessDPIAware避免DPI坐标裁掉画面。
- 主机GCC ASan+UBSan：`tests/test_kit_runtime.c` PASS。9技能满级进化逐一伤害、6+6和等级边界、升级经验保留、菜单冻结/Q行为、边界/死亡，以及13分钟31刷怪组模拟，seed123结果frame44739、spawned7724、kills7652、pending0。
- `python3 -m unittest discover -s tests -p 'test_memory_image.py' -v`：大镜像、损坏、截断/空镜像3项PASS。
- 新游戏长测发现高人口会掉帧，**短测60fps不能外推**。旧DDR敌人状态基线在 `logs/kit_ddr_enemy_baseline_uart.log`，最差60帧用了240次vsync（15fps），384敌人、约390可见元素。OCR状态版本270秒结果在 `logs/kit_full_stage_uart.log` / `.json`：204报告、max384敌人/max474可见，fdrop累计3913次vsync，underflow/AXI全0；结束于游戏frame12029、15波已开始，未通关（won=false）。配对比较见 `logs/kit_memory_comparison.json`：同seed/角色/输入策略、相近frame10046..10466 vs10049..10469、各8报告、平均可见389.5 vs390.125，15.3436→20fps（+30.35%），工作峰值均值5,366,384→4,599,535周期（−14.29%），引擎忙周期基本相同。不是冻结同一帧的严格基准。

- **最终中文Flash已固化并板测启动**：1,248,496B应用，含头1,248,528B，默认仅应用分区写入，独立读回完全一致；日志 `logs/flash_20260914_140518/`。恢复JTAG游戏配置后UART `FLASH TO DDR bytes=00130cf0`，8项ST全0，10次游戏报告欠载/AXI全0；save_load=1，gold4500，mask3保留。该日志已覆盖旧60KB的 `logs/flash_boot_uart.log`。物理断电启动尚未验证。
- 高人口暂停帧 `logs/frames/kit_zh_stress.png`，图中373可见计数，**完整软硬件像素审计0差异**。

- 末次菜单实机检查：`*\x02`→松键→F确实进入永久强化（scene3），`logs/menu_mask_uart.log`。`kit_zh_power.png`、`kit_zh_final.png`两帧审计均0差异；板子已回到中文主菜单。抓帧后统计出现632次vsync丢失是11秒阻塞回传，如实计入，不作为正常游玩性能。

## 最新脚本变化

- `verify_flash_boot.py` 默认仅应用区；`--configuration`才写配置。自动抓串口、核验应用字节数、八项ST全0、至少10报告、欠载/AXI全0。恢复JTAG配置后Flash→DDR→OCR可验证，物理断电需另做。
- `verify_kit_board.py` 从新加载的主菜单开始：F/D/F/F选刺客，G/O开测试，检测升级/宝箱才发F；完整记录UART和JSON。`--seconds N`限时观察；`--require-victory`要求实际到达K_WIN。结束未通关会发Q冻结当前游戏。
- `dev.py --attach`不编译/重载；`--no-build`仍重载；抓帧在发送/观察之后，`.audit.log`单独保存。一次抓帧约11秒，会造成真实fdrop，性能段在抓帧前。
- PowerShell构建包装器已实编成功（未综合）。本WSL启动的Windows进程PATHEXT仅为`.CPL`，使Efinity的裸`powershell`调用找不到程序并误报非ASCII路径；cmd包装器现在仅在setlocal范围补入Windows PATH及COM/EXE/BAT/CMD扩展，不改系统环境。
- `Play.bat` 和 `board_window.py` 中文化。Play启动中文Tk控制窗口、仅输入，画面看HDMI。不要同时开game_shell/dev占COM22。

## 尚未完成 / 限制

权威清单在 `docs/kit-port-status.md`：技能视觉缩放/旋转尚不完整；Unity Shader/部分敌人动画未还原；音频输出未接；离线骨骼帧未和Unity逐帧校准；原ZIP缺少经验宝石GUID，只能使用明确标记的临时图。原作Greed/Coin/Purse路径本身未完整使用金币加成，本版同样钱袋50。

高人口全程60fps、完整实机通关、严格冻结同一帧的queue开关收益、存档电源中断/回绕、物理冷启动仍不能标记已完成。不要把主机13分钟模拟等同于实机通关。

## 继续工作注意

- 不运行综合来验证翻译或C；使用dev.py和完整DDR读回。
- 任何DMA动态素材修改先排空队列再CPU写，再sync_cache。UI先DMA再CPU字形；软件参考必须画相同场景。
- CPU无mcycle，用CLINT；trig.h128项，256相位右移1后取表。
- Flash自动写入工具恢复FPGA后，从Flash启动最新应用即可；本板CRESET没有FTDI接线，不要反复试软件冷复位。
- 大量早于本轮的用户改动保留，尚未提交/推送。
