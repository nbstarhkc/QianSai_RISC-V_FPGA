# 当前交接：投射物槽位分区修正（2026-09-18 接续）

## 2026-09-21：手柄按键补全 + 板载按键移除 + 操作说明（最新）

**收尾：Flash 已写、已推送。** 应用 4 854 508 B @0x200000、配置 899 585 B @0
（含 32 KiB OCR 启动器与 USB/64 槽环 RTL），两者写入后独立读回完全一致；
Flash→DDR→OCR 启动、8 项自检、35 份大厅/游戏报告全过，欠载/AXI 零
（`logs/flash_20260921_133324/`、`logs/flash_boot_uart.log`）。提交 `c53d16d`
已推送 `origin/main` 与 `origin/feature/game-center`。注意 GitHub 的
20.205.243.166 在本地网络不可达，本次用
`git -c http.curloptResolve=github.com:443:140.82.112.3` 走可达的 US 端点推送。
物理断电冷启动仍建议现场按一次复位验证。

### 同日追加：全工程复查（bug + 大优化）

复查记录 `game_center/docs/review-20260921.md`。同板同关战斗 FPS 中位
**43 → 46 → 49 → 54**（三处修复：64 槽命令环、弹幕池影子标志、精确 32 位 /3），
分节合计 21.07 → 17.75 ms；五款回归 `logs/gc_controls_review.json` 全 PASS。

- **弹幕池扫描**（最大单项）：`foes[]` 1024×224 B，模拟/渲染/Boss 判定/遥测
  每帧各扫一遍 = 每槽一次 D-cache miss。新增 1 KiB 影子 `foe_live_flag`，
  写入统一走 `foe_mark()`；foe 分节 1718→876 µs、bullet 2317→1334 µs。
- **坐标适配 /3**：每条仿射命令 6 次 `__divdi3`（GCC 未降为乘法），实测
  2311 tick/命令；换成精确 32 位魔数除法（20 万随机值核对 + 64 位回退）后
  1098 tick，boss 9672 µs、engine 9500、ringwait 4054（17.75 ms 帧）。
- **测试缺口**：`tests/test_rrootage.py` 自加 `ring_flush_ticks` 起链接失败、
  一直没跑；已修并重新通过 160 组合 ×600 帧（26 570 775 条 DMA 变换）。
- 顺带修：`hub.c` 本会话早前脚本替换写坏的两处、手柄断链后 `ax/ay` 未清零、
  Kit 方向掩码累积、Kit 主菜单 START 退不回大厅、ECS 中文提示仍写 KEY1。
- 诊断键新增 rRootage `v`：提交路径微基准（map 适配 / +描述符 / 真实环）。
- 复查过但未动（有测量）：`emit_line_c` 4 次可变除数 64 位除法/线（~0.2–0.5 ms）、
  `emit_tri_i` 1 次/三角（~0.3 ms）、提交链内联或搬 OCR、引擎减负、
  2 KiB 环步长换 128 槽深度。未改 RTL、未写 Flash、未提交。

用户反馈有些游戏手柄按键没加（想退出按什么都没用），界面只写键盘键位，
板载 KEY0-3 过时。本轮按此改造输入层与全部界面文本。

- 映射定稿：左摇杆/十字键=方向；**A=主键**（F/空格）；**B 或 X=副键**（K/X）；
  **START 或 BACK=Q**（返回/暂停，边沿触发不连发）。新增 `GcPad gc_gamepad(void)`
  （每帧读 `0x80` 状态 + `0x8C` 原始按键位图），`gc_poll()` 与 Kit 的
  `handle_input()` 共用同一套语义。
- **板载 KEY0-3 从输入路径移除**：`gc_poll()` 不读 GPIO；Kit 的 `board_mask`、
  `input_prev_buttons`、板载菜单/暂停键删除；rRootage 标题板载选关步进删除；
  ECS 的 KEY 诊断字段删除。今后只支持电脑键盘/Play.bat 控制器 + 手柄。
- 界面：大厅三行（含 `手柄: 摇杆 移动 A 主键 B 副键 START 返回`）、每款游戏一行
  手柄键位、Kit 菜单/暂停/宝箱/结算、雷霆、地牢、量子标题、rRootage 标题全部更新；
  新增 摇杆手柄副键 6 个汉字并重跑 `build_font.py`（293 字）。
- 验证：`test_game_center.py`（含手柄 A/B/X/START/BACK、断链重连、板载 GPIO 不再影响
  输入）与 `test_kit.py`（含 Kit 手柄进关/暂停/摇杆移动）全 PASS；
  `logs/gc_controls_pad_buttons.json` 五款板测 PASS、欠载/AXI 全零；
  抓图 `logs/frames/pad_buttons/{hub,kit_menu,rr_title}.bmp`。
- **手柄当前不在线**：重载前累计 501 541 报告/18 错误（用户此前确实能操作），
  之后计数冻结、`pst=00001000`（DELAY/ATTACH 重试）；重新配置 FPGA 后仍 0 报告，
  即总线上无设备，需要现场检查接收器供电/黄灯与 J28 接线。细节见
  `game_center/docs/input-gamepad-20260921.md`。本轮未改 RTL、未写 Flash、未提交。
- 追加（同日）：接收器随后恢复在线（报告数持续增长、错误 0、状态机 POLL）。
  用户"移动不了"的根因是 **Kit 的方向掩码累积**：Kit 的 `mask` 跨帧保持，
  早期实现把柄方向 OR 进去后永不清理，先右后左会两位同时置位（dx=0 走不动），
  四方向碰完彻底钉死且松手不停。现改为 `pad_mask`（PC 包）与柄方向每帧重建。
  板测 `logs/kit_move_check.uart.log`：按住右 1683→2259，松手后恒 2383。
  同时大厅常驻 `PAD LIVE` + `L R U D A` 指示灯，Kit 报告新增 `pad=/pad_err=/pad_st=`。
  五款回归 `logs/gc_controls_pad_fix.json` 全 PASS，主机两套 ASan/UBSan 全 PASS。
- 再追加：用户"怎么返回游戏大厅，按了都没用"。根因是 **Kit 主菜单**里交还大厅
  只挂在 Q 键字符路径，`kit_input('q')` 在 K_MAIN 是空操作，所以手柄 START/BACK
  永远没反应（其余四款用 `in.back`，正常）。现在 back 边沿在 K_MAIN 直接置
  `kit_return_hub`。板测场景 4→7→10→0→`GC hub`（`logs/kit_exit_check.uart.log`），
  暂停菜单新增指路行（`logs/frames/pad_buttons/kit_pause.bmp`），大厅指示灯扩为
  `L R U D A` + `B X S T`。五款回归 `logs/gc_controls_hubexit.json` 全 PASS。
  接收器在线时报告已过 100 万条、错误停在 18、A 计数 109，说明手柄本身工作正常。
- 再追加：用户要求**摇杆 360 度**而不是 8 向。输入层新增 `ax/ay`
  （Q8 屏幕坐标，x 右 y 下，模长≤256，死区 6000，读 0x90）：Kit 用
  `kit_set_analog()` 圆形限幅后按向量移动；地牢用模拟向量做速度插值；
  雷霆横向按比例；量子给 Genesis 加 `JOY_readAnalog()`，摇杆离中时模拟量
  接管（避免与方向位叠加翻倍）。rRootage 故意保持原版街机 8 向。
  键盘/十字键数字路径不变；报告新增 `ax=/ay=`。主机回归新增
  Kit 斜推/半推/回中与 ECS 斜向行走断言，五款板测
  `logs/gc_controls_analog.json` 全 PASS。
- 大厅底部右下角新增实时 `X +nnn Y +nnn`（Q8 摇杆向量，抓图
  `logs/frames/pad_buttons/hub_axis.bmp`），配合 `PAD LIVE` 与
  `L R U D A B X S T` 指示，可当场区分"手柄没上报"和"固件没吃"。
  五款回归 `logs/gc_controls_axis.json` 全 PASS。

## 2026-09-20 第二段：USB 手柄接入 + rRootage 64 深命令环（最新）

已按用户要求接入协作者分支 `origin/feature/usb-gamepad`（d37fbb1），并用
交替帧 A/B 测量定位 rRootage 剩余卡顿后加深命令环。**已改 RTL，重新综合并
JTAG 上板**，五款回归通过。

- **命令环 16→64**：`rtl/blit_queue.v` + `firmware/hw.c` 同步；`.ddr_bss` 到
  `0x00cfbc40`（5 MiB 窗口余约 17 KB）。同关 35 秒战斗 FPS 中位 **43→46**
  （40..58），ring 等待 4.98→3.63 ms，每帧 cache 发布 18→4，boss 段
  12.8→10.6 ms；main/Kit 固定 384 敌人 58..59 FPS（改前 54..58）。
  证据 `logs/rr_ring64_profile.json` / `.uart.log`、`logs/kit384_ring64.uart.log`。
- 测量结论（交替 A/B，非猜测）：描述符写入 ≈ 免费、整 cache 发布约 23 µs/帧、
  合并分割线（nosplit）无变化、ring 轮询减负无变化 ⇒ 那 5 ms 是真实引擎反压；
  高 DDR/应用 DDR/OCR 的 64 B 工作集都是 13 tick/次，没有未缓存 DDR 惩罚。
  方法论与全部对照见 `game_center/docs/rrootage-ring64-20260920.md`。
- 诊断键（进 rRootage 后）：`n` 丢描述符、`j` 代价阶梯、`b` 交替 A/B、
  `m` 每命令 CLINT 计时（扰动大，勿常开）、`o` 合并分割线、`c` 内存微基准。
- **USB 手柄**：APB 页改为 **8'h04**（8'h02 是 PER1、8'h03 是 math），blit 片选
  排除 usb/math；peri 新增 GPIOL_11/09 与 PLL_BL0 48 MHz；SDC 新增 usb_clk48。
  `gc_poll()` 每帧读快照，A 用硬件上升沿计数，断链清位、重连不产生幻影确认；
  报告新增 `pad=`/`pst=`，启动打印 `usb_pad=`。细节
  `game_center/docs/usb-gamepad-20260920.md`。
- 综合：map/interface/pnr/pgm 全 PASS，XLR 44186/60800（72.67%）、RAM **240/256**、
  DSP 36/160，core setup +2.286 ns / hold +0.026 ns，usb_clk48 setup +11.070 ns；
  bit SHA-256 `89a91752f1fcaa0c04231fcbd8ac33cd04bbe00779b5bb1bc956221f7bda907a`。
- 板端：启动自检通过、`usb_pad=00000001`（PAD2 应答）、大厅与游戏报告带
  `pad=00000000/00000000 pst=00001000` ⇒ USB 状态机停在 DELAY/ATTACH 重试，
  **D+/D- 上没有设备上拉，接收器当前未在线**；需要现场确认 J28 接线后复测，
  物理摇杆/按键操作也要人工确认。五款回归 `logs/gc_controls_rr_ring64.json`
  全 PASS，欠载/AXI 全零；栈 `logs/rr_ring64_stack.json`；抓图
  `logs/frames/rr_ring64/rrootage.bmp`。
- 许可提醒：`vendor/core_usb_host` = GPL-3.0，`vendor/core_usb_fs_phy` = LGPL-2.1，
  对外发布前必须确认。应用/配置 Flash 未写，未提交/推送。

## 2026-09-20 FPU 与 32 KiB OCR（前一段）

已按用户要求接入硬件单/双精度 FPU，并把 OCR 从 64 KiB 改为 32 KiB，
同步启动栈、邮箱、八通道 RAM 初始化、ABI=2、BSP、调试配置和下载工具。
CPU 100 MHz，I-cache 16 KiB/4 路，D-cache 4 KiB/1 路；RAM 240/256，setup +2.510 ns。
新 FPGA 与 4,846,900 B 应用已 JTAG 下载并完整校验，浮点及图形启动自检全零。

同关持续开火 35 秒：rRootage 战斗帧率中位数 15→43 FPS，新范围 36..59，仍非全程 60。
五款完整操作回归 `logs/gc_controls_rr_fpu32.json` 全 PASS，欠载/AXI 全零。
Kit 固定 384 敌人稳态 58 FPS；实测栈最高占用 5,368 B，剩余 6,344 B。
实际 rRootage 截图 `logs/frames/rr_fpu32/rrootage.bmp`；最终回大厅，COM22 已释放。
地址、内存迁移、栈检查、哈希与验证见 `game_center/docs/rrootage-fpu-20260920.md`。
本节优先于以下旧地址/配置记录；未更新应用/配置 Flash，未提交或推送。

## 2026-09-20 rRootage 与五款最终回归（前一轮）

已按用户“开始接”加入 `game/rrootage@96c5f77` 的原板端游戏，保留 40 关、四模式、
85 个图集单元及 68 个弹幕程序。继续审查移植代码，修复 Q48 运算/碰撞/碎片、
Boss 换阶段负血量及字形越界，并处理跨游戏资源恢复。详细记录：
`game_center/docs/rrootage-integration.md`，本节优先于下面历史四款状态。

- 大厅五款，原 `Play.bat` 可用，已有控制窗口需重开；5 进 rRootage，WASD 选关/移动，
  F/空格/J 主键，标题 K/X 模式，R 重开、T 选关、Q 回大厅。
- 共享 RTL 加入新混合/网格，并把显示缓冲从四行增至八行，修掉实际建关时的欠载。
  新 FPGA 已综合/布线并 JTAG 加载，应用 DDR 下载与完整读回通过；仍 RV32IM 100 MHz。
- 最终应用 `firmware/build/blit.bin`：4,880,936 B，SHA-256
  `f83551e41ef505762df9981c2d19921112403f17bc9e618030872630421bfed2`。
  配置 `outflow/riscv_hdmi.bit`：SHA-256
  `087cf2ea7ed67bb0f059059177ce08e85e471179a8d717e560712c8eff0cc9e0`。
- `logs/gc_controls_rr_layout_final.json` / `.uart.log` 五款 PASS，欠载/AXI 全零；
  包括 rRootage 四模式、长按及松键、重进，最后测试 Kit 持续移动和暂停/恢复。
- `test_rrootage.py` 的 160 种组合各 600 帧及 ASan/UBSan 通过；四款适配、Kit、控制器、
  五预览通过；新混合/网格逐像素仿真及八行显示 200 µs 停顿仿真通过。
- 字形现在位于 `0x005A0000..0x005FB5FF`，rRootage 状态独立在高 DDR；
  不要删掉 Kit 每次进入的图集上传及纹理 cache 失效。
- 最后修正 rRootage 大厅字号溢出；热重载遇到 FTDI/JTAG bulk 超时，经通道复位恢复。
  `dev.py` 现先用 `GC hold` 停稳游戏，`jtag_reload.py` 保留超时日志。
- rRootage 本次短测非零帧率采样 15..49 FPS，仍有软浮点及复杂弹幕的性能限制。
  原支线未完成的音效/NORMAL 炸弹/PSY graze 扩展见接入记录；未做全部人工通关。
- 未更新应用/配置 Flash，未提交/推送。断电仍回旧版本。

## 2026-09-20 游戏中心适配修复（前一轮）

本轮用户要求详细解决三款支线和 main 接入后的问题，明确反馈旧 BAT 长按不能连续移动。
已修复统一输入跨帧状态、持续主/副键、Kit 重入复位，以及三款支线的实际地图/精灵/
三缓冲/菜单/重开缺陷。完整清单与验收见
`game_center/docs/adaptation-fixes-20260920.md`，优先于后文旧版“适配完成”表述。

- 控制仍用 `Play.bat`，退出旧窗口再打开即可加载新脚本。低四位方向协议向后兼容，
  高两位 A/B，100ms 心跳；F/空格/J 持续主键，K/X 副键，菜单只响应上升沿。
- 新 `scripts/test_game_center.py` 直接测试实际适配 C，ASan/UBSan 与像素黄金对照全过；
  原 `scripts/test_kit.py` 全过，新增 Kit 输入覆盖；控制窗口真实 tick 单测通过。
- 四张板上 RGB888 抓帧在 `logs/frames/gc_fix_20260920/`，已更新大厅预览。
- `logs/gc_controls_20260920.json` / `.uart.log`：四款持续操作、Kit/量子暂停恢复、
  返回大厅及二次进入全 PASS，欠载/AXI 全零。详见修复文档的板测数值。
- 构建自动补齐游戏资源；仅固件/脚本/素材变化，未综合，未更新应用/配置 Flash。
  本轮不宣称完成物理冷启动、音频或四款长时间通关验证。

## 2026-09-19 续修

- 敌人渲染：`enemy_identity()` 现在会在软件/不适用时退回通用变换；保留 64x64
  源纹理上限。host 四个世界模式与 tile 回退逐字节一致。
- 模拟：按成长阶段缓存敌人伤害/血量，缓存波次 side 与敌人速度；敌人空槽用游标
  加回扫查找，容量与玩法不变。
- 验证：ASan/UBSan 全套 PASS；RTL 18 项含 `tb_math_accel` PASS。
- 板上：应用 4,520,004 B；B@384 稳定约 53 FPS，键 9 围攻 90 秒极端压力下
  15 个稳态报告中位 cpf≈6.348M cycles，欠载/AXI 0。commit f8eaea5 已推送并经复核加固。用户授权后已完成 Flash 固化（app 与 configuration 读回完全一致），支持冷启动。

**最新修复（已完成测试，未做像素审计）：** 后期多个主动技能停摆的根因是玩家
技能和敌方魔法共用192个投射物槽；敌方弹幕占满后 `shot_new()` 失败，而 `cast()`
已重置冷却。现玩家技能用前192槽，敌方魔法用后64槽（合计256），敌方魔法无拖尾。
围攻诊断（键9）的永久强化改用真实满级数值，避免旧的属性200把Amount错误放大。

- 主机：`scripts/test_kit.py` ASan/UBSan全套PASS；新增敌方法术池满不阻塞玩家技能回归。
- 板上：应用4517824B JTAG DDR完整下载/读回；主菜单26阶段60FPS，欠载/AXI/丢帧0。
  键9围攻90秒平均29FPS，真实FPS 11.58~60.00，300敌人、512掉落、欠载/AXI0。
  这是极端压力，不代表正常后期全程；证据 `logs/fix_slots_boot.log`、
  `logs/fix_slots_siege90.log`，细节 `docs/projectile-slot-fix-20260918.md`。
- 大型远程怪停在攻击距离外缘是数据表行为；它看起来贴在环绕法书外圈是攻击距离、
  轨道半径和精灵范围叠加的观感，不是AI卡死。
- 未写Flash、未提交/推送；COM22已释放。以下性能结论未被本轮重新A/B，不因本次修复自动外推。

---

# 前一交接：读通路串行化修复、资源回收与验证纠错（2026-09-18）

**收尾完成：** 最终应用已完整DDR下载/读回，正常主菜单10条完整报告均60FPS，
scene/frame/rx=0，欠载/AXI/丢帧0，rdp2=wrp2=1、tile=0；COM22已释放。
证据汇总`logs/audit_20260918/verified_result.json`校验通过。未写Flash、未提交/推送。

当前结论详见 [本轮审计](docs/performance-audit-20260918.md)，本节取代下面历史记录的当前状态。
找到实际瓶颈：DMA 与宽度桥之间的 `axi_render_target` 在禁用 tile 时仍逐笔等 RLAST/B。
增加可综合消除的旁路后，同一固件冻结 B@384 **44.37→51.72FPS（+16.6%）**，
cpf **22.537→19.337ms**，读地址等待 p05 **40.00%→0.01%**。
新硬件内读流水线开关另测 **43.7247→51.7100FPS（+18.26%）**，18/21 个稳态报告，错误为零。
最终固件写流水线开关另测 **47.4645→52.4360FPS（+10.47%）**，13/29个稳态报告，
读流水线保持开启，最终B全帧审计零差异。三种收益不可相加。

## 正确性与资源

- 修复 PER1 RAM/APB 读取错拍、待进位快照；共享读在途计数改3bit；mux AR 反压保持；4bit 常量16截断。
- 禁用 tile 包装器释放20 RAM；桥读/写存储用同步 RAM；PER1 高位成功推断 RAM。
  综合 **FF33209→16203、LUT32351→19060、RAM241→235/256**，布局 **XLR29408/60800（48.37%）**。
  map/interface/pnr/pgm全PASS，setup +0.460ns / hold +0.026ns；OCR64KiB与100MHz不变。
- 原15项 RTL 闸门、长延迟/扫描竞争及 mux 深度检查通过；修复历史测试驱动错误，桥及完整集成仿真
  在原始/新版均通过，默认回归扩为17项。
- 完整帧审计发现软件参考快路径误发DMA，修复后主机ASan/UBSan通过，B全帧零差异。
  跨硬件原始BGRA世界区202240像素零差异；HUD44像素仅FPS数字变化。B/L/I与九技能12张审计均零差异。
- 修复诊断分支吞掉F确认键：identity开关移到 `!`，F/f恢复菜单及奖励确认。
  主机输入回归及板上scene0→1→2→4→7→4通过，idf始终1、欠载/AXI0。

## 版本与证据

`build_fpga.cmd` 的 pgm 只生成bit，必须再运行 `run_on_board.py`。旧队列深度实验存在板上版本
未经核验的问题，不能保留“深度完全无效/DDR物理墙/资源耗尽”的结论。
本轮实际 JTAG 配置并读回 **0x26091801**；`logs/audit_20260918/program.log` 及
`logs/board_20260918_131324/` 记录下载、哈希与启动。

- bit SHA256 `0735b0dfc381c774310911cc225295f94d7310277b01da00f743971c514e7f95`。
- 同固件硬件对照用4516108B应用；12张审计用软件参考修复版4516156B；最终确认键修复版应用
  **4516188B**，CRC32=836766132，SHA256
  `6872515248f6d3234aec32c37ed62b3a555ac110d588c6e0a02599693a42d672`，已完整DDR读回验证。
  hot_end=f90093e0、bss_end=f900cc58、ddr_bss_end=00cfd4c0，热点/状态余936B。
- 原始工作树归档 `logs/audit_20260918/baseline/current.tar.gz`；实测、综合、测试、抓图证据统一在
  `logs/audit_20260918/` 和 `logs/frames/audit20260918_*`。
- 软件参考修复版复测B：cpf19.097ms、52.36FPS；这包含固件布局变化，主要硬件收益仍引用上面的同固件A/B。
- 本轮未写Flash、未提交/推送。最终场景覆盖和板子收尾状态见审计文档末尾。

剩余约5.6ms引擎空闲和约13.7ms引擎忙时要重新拆解，不能继续套用旧18.4ms下限。
CPU提交阶段包含ring反压，PER1不计CPU内部DDR流量；计数百分比不相加，尚非全程60FPS。

180秒N压力已完成：109条有效报告、37个相邻连续战斗区间，绘制28.7938FPS（22.36～54.55），
逻辑59.987Hz，欠载/AXI/logic_clamps全0，最多310敌人/512掉落。逻辑13.30ms、世界17.20ms、
HUD4.16ms，最长取行34.11us；动态负载不能与旧N直接算严格A/B。证据 `stress_N_{uart,profile,realtime}`。

---

# 历史交接：命令提交热路径搬到片上 + 几何缓存命中路径（2026-09-17 深夜，纯固件）

更新 2026-09-17 深夜（接续本轮 sort_kc）。**把「每条命令都读改写、又被 ring 每 16 条命令一次的全 cache 冲刷反复写回 DDR」的簿记与计数搬到片上 `.bss`，并让 `visual_identity` 的几何缓存命中不再回读 `kit_visual_sprites`（DDR rodata）**。同板同固件冻结 demo B@384：cpf 24.102→**22.703ms（−5.8%）**、fps 41.49→**44.05（+6.2%）**；其中「搬片上＋命中不回读」占 **−1.238ms**（wshad −0.593、wbody −0.648），去掉每命令计时探针再占 −0.161ms。

**本轮第二步（同一目标，继续压暴露的 CPU）**：①`kit_enemy_defs/kit_sprites/kit_enemy_visuals` 三张 DDR rodata 表被每个敌人读 2~3 行，做成片上按类型索引的记录 `EnemyHot ehot[32]`（24B/条，`.bss` 片上）→ cpf 22.703→22.668ms（−0.035，几乎为零：这几张小表本来就在 D-cache 里待得住，说明按「每次 DDR 触 200~400 周期」估算是高估）。②**世界→HUD 不再排空**：HUD 的文字由引擎画时，把 `draw_world` 与 `draw_hud` 几何段的 `blit_batch_end()` 去掉（`no_midfence&&gpu_text&&!software`），HUD 的字形命令直接排在世界的尾巴后面，HUD 的 CPU 时间就被引擎的世界尾巴盖住 → **cpf 22.668→22.418ms、fps 44.11→44.61（+1.1%）**。像素：`noMidFence` 开/关同帧 `.bgra` **total 0 差异**（HUD 与 WORLD 全 0），与改动前版本比 WORLD 0、仅 HUD 帧率数字 24 像素。

**本轮合计**：cpf **24.102→22.418ms（−7.0%）**、fps **41.49→44.61（+7.5%）**。

**修正后的瓶颈模型（重要）**：世界渲染的 CPU 提交其实**被引擎盖住了**（CPU 净提交 ~16.8ms < 引擎 18.38ms，wshad/wbody 里含 ring 反压时更明显），所以继续压 wshad/wbody 不直接见效；**真正暴露在关键路径上的只有三块：排序空等 ~1.2ms（引擎无活可干）、HUD/阶段边界的排空 ~1.4ms（本轮压掉一半）、其余 ~0.3ms**。而引擎 18.74ms/帧（82.6% 占空）由 p05 AR 等待 39.6% + p15 读缺口 34.4% 主导，属 RTL 读通道在途深度问题。**结论：C 侧最多再挤出 ~1.5ms（≈47fps），60fps 必须动引擎读通道。****WORLD 与跨版本逐像素 0 差异。未写 Flash、未 commit/push；bit 未动，固件仅 DDR。**

## 做法（仅 C，不综合）

- `hw.c`：`r_submitted/r_reclaimed/r_cleaned/r_base/blit_cmds`（以及 `ring_present/ring_on`）由 `.ddr_bss` 改到片上 `.bss`（共约 28B）。理由：这些量**每条命令读改写**，而 ring 每 16 条命令要发一次**整 cache 冲刷**（本核只译出整 cache 的 `0x500f`），dirty 的 DDR 行每轮都被写回、失效后又被重取——纯 DDR 往返。
- `render.c`：`make_ticks/submit_ticks` 同样搬到 `.bss`（同理，每命令读改写）。
- `render.c` `visual_identity`：把 `cx/cy/offset` 一并存进 `VidGeom`（entry 44→56B），并把 `kit_visual_sprites` 的读取与合法性校验**整体挪进「未命中」分支**——命中时只碰 vidcache 那一行，不再每实例读 DDR rodata。`kit_visual_sprites` 是 `const`，同一 id 的校验结果恒定，故等价；host 世界渲染回归的 `commands/read_rows/write_rows/read_pixels/write_pixels` 计数与改动前**逐项相同**（`logs/host_tests2.log`）。
- `prof_cmd`（`~` 键，**默认 0＝不测**）：per-command 的 `tick()` 对只在打开时才走，报告新增 `prof=`。**注意 wmake/wsub 因此默认报 0**，要这两项先按一次 `~`。

## 实测（同板同固件，冻结 demo B@384，各 8 个稳态报告块，@100MHz）

| 版本 / 状态 | cpf | wshad | wbody | wsort | fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| 上一版（探针常开） | 24.102 ms | 7.643 | 12.269 | 1.515 | 41.49 |
| 本版 `prof=1` | 22.864 ms | 7.050 | 11.621 | 1.515 | 43.74 |
| 本版 `prof=0`（默认） | **22.703 ms** | **6.924** | **11.586** | 1.515 | **44.05** |

- 拆解：**搬片上＋命中不回读 = −1.238ms**（同探针状态下与上一版对比：wshad −0.593、wbody −0.648）；**计时探针 = −0.161ms**（同版内 `~` A/B）。日志 `logs/ab4_prof_{on,off}.log`、对比基线 `logs/ab3_skc_on.log`。wsort 三档都 1.515ms（未动排序）。
- 像素：`prof` 开/关（`logs/audit/ocr_on.bgra` vs `ocr_off.bgra`）**WORLD 0 差异**；**跨版本**（上一版 `skc3_on2.bgra` vs 本版 `ocr_on.bgra`）世界区 y≥44 共 230,400 像素**逐像素 0 差异**，仅 HUD 帧率数字 24 像素（读数 43/44）。
- 板上：8 项自检全 0、`save_load=1`、主菜单 14/14 阶段 60FPS、欠载/AXI/丢帧 0；demo B 各段 `underflow=0 axi_errors=0`。

## 本版之后的瓶颈与下一步候选（都有测量支持）

- **提交路径仍是最大 CPU 块**：wshad 6.92 / wbody 11.59ms，主体是每条命令写 ~20 个描述符字 + 每 16 条一次整 cache 冲刷。`vidcache` 现为 3584B 仍在 DDR（`0x00c61cdc`），**片上 bss 只余 1224B**；可行方向：entry 瘦身（`dv/ru` 在两个几何分支里恒为 0，44→56B 的新结构仍有压缩空间）后搬片上，或按敌人类型（28 类）做密集索引的紧凑表放进片上。
- 排序键/剔除：`wsort` 1.515ms（引擎仅 0.28ms）；`skey0/skey1` 在 DDR，7KiB 放不进片上。
- **引擎硬底 `se1+se2+se4+se5 ≈ 18.4ms（≈54fps）**；本帧 cpf 22.70ms → 暴露 CPU 约 4.3ms，比上一轮的 5.7ms 收窄。

## 真正的瓶颈（PER1 硬数据，本版固件、冻结 B@384、窗口 60 帧=1360.6ms）

`p00 engine_busy 82.6%`：引擎非空转占帧 82.6%，但其中 **`p05 narrow_ar_wait 39.6%`（读地址都发不出去）+ `p15 shared_read_gap 34.4%`／`p03 narrow_read_wait 34.5%`（等读数据）**；而读+写总量仅 ~9MB/帧 ≈ 600MB/s，**是延迟/在途受限，不是带宽受限**（详见 `docs/ddr-profile.md` 本轮节）。CPU 侧上界 = 引擎空转 17.4% ≈ 3.9ms（即 ~53fps 天花板）。

**第三条被否的路（本轮实测）**：把每条命令都调的 `ring_slot`/`ring_commit` 从 `.text.ddr` 搬到片上 `.hot` → cpf 22.703→22.853ms、wshad +0.167ms，**无收益（噪声内偏负）**，已回退（源码回到 CRC32=2177112646 的已验证二进制）。**结论：指令取指不是瓶颈**（I-cache 能保住热行），**增大 I-cache 也不会有收益**。

**对「OCR 64→32KiB 换更大 cache」的判断**：现在片上用了 hot 代码 ~29KB + hot 数据/bss ~13KB + 栈 ~11.7KB ≈ 54KB；缩到 32KiB 要把 ~24KB 热代码/数据搬回 DDR，正好放大已被证明最贵的那一项（每个命中都要过 DDR）；而 D-cache 再大也挡不住 ring 每 16 条命令一次**整 cache** `0x500f` 冲刷带来的冷启动（本核只译出整 cache 版）。**该 IP 交易在当前架构下净负**；要动 IP 应动**引擎读通道的在途深度/读缓冲**，不是 CPU cache。

## 板子 / 文件状态

- 板子现运行**本版固件**（回退后的已验证二进制）：demo B 冻结态、`skc=1 vid=1 idf=1 prof=0 rdp2=1 noMidFence=1`，欠载/AXI 0，COM22 已释放。
- 应用 **4,516,108B**、CRC32=2177112646、sha256=2850f34f36a1e52914bb396668780bd034ca56faf960dc6477bbeee34c2d2c5d；`hot_end=f9009398`、`bss_end=f900cf10`（片上 bss 余 **240B**）、`ddr_bss_end=00cfd1c0`。boot 1584B 未改。
- 本轮改动文件：`firmware/hw.c`、`firmware/render.c`、`firmware/main.c`、`firmware/game.c`、`firmware/game.h`；审计帧 `logs/audit/ocr_*.bgra`、日志 `logs/ab4_prof_*.log`、`logs/host_tests2.log`。
- **未做**：L/I 场景 A/B、九技能 12 板完整 32 位矩阵、180s 压力；未写 Flash、未提交/推送。

---

# 上一交接：排序键缓存 sort_kc + 主机回归恢复（2026-09-17 晚，纯固件）

更新 2026-09-17 晚。接续阴影几何缓存（visual_identity）。本轮把世界渲染基数排序的 18 位深度键在**剔除阶段算一次**、随 id 一起在两个 pass 间搬运，消掉每元素重复的 `entity_y()` 大跨步读；另修掉剔除循环里 `keys[n]` 的「存后回读」。**同板逐像素 0 差异**，B@384 目标态 wsort 2.017→**1.515ms（−24.9%）**、cpf 24.539→**24.102ms**、fps 40.75→**41.49（+1.8%）**，其余阶段计数逐项不变（纯 CPU 收益，硬件命令/访问完全不变）。

同轮还修掉两处**真 UB**（负数左移）并**恢复了自 noMidFence 轮起就链不上的主机回归**（`test_world_render` 是唯一覆盖 `render.c` 的主机测试），WSL 下 ASan+UBSan 严格模式**全套 PASS**。**未写 Flash、未 commit/push；bit 未动（仍是 2026/9/17 11:49 稀疏 16 槽 DMA 的 JTAG SRAM 配置），固件仅 DDR，掉电回 09-15 15:23 旧 Flash。**

## 做法（仅 C，不综合）

- `render.c` 剔除循环：键先落局部变量再写 `keys[n]`，并用该局部变量索引直方图，去掉对 `.ddr_bss` 全局的存后回读（编译器无法跨全局存储做 CSE，原来每元素多一次重载）。键的「剔除时算一次、随 pass 搬运」结构沿用上一轮 `skey0/skey1` 乒乓数组。
- `main.c`：阶段报告新增 `skc=`（与 `idf=`/`vid=` 并列），使 A/B 自证状态；`sort_kc=1` 仍在启动处显式使能（`.ddr_bss` 是 NOLOAD，不能靠段初值）。
- `game.c`：诊断键 `]` 切 `sort_kc`（**空闲键，确认未被占用**；勿用 `,`，会被 dev.py `--keys` 的逗号分隔吞掉）。

## 同轮附带产出：恢复主机回归 + 两处 UB 修复

- **主机回归此前已经链不上**（不是本轮引入）：`scripts/test_kit.py` 的 `test_world_render` 环节引用 `no_midfence`/`blit_sample`/`blit_cmds`（hw.c 为纯 MMIO，不进主机）与 `localize`/`zh_glyph`/`zh_texture`/`zh_texture_init`（`firmware/locale/font_zh.c` 未在源列表里），自 noMidFence 轮起 undefined reference。修法：`tests/test_world_render.c` 补三个 hw.c 桩，`test_kit.py` 的 world_render 源列表加 `firmware/locale/font_zh.c`。**注意此前「主机 test_kit.py PASS」的结论对该测试不成立**，且它失败会中断后面的 kit_math/affine/visual/runtime/balance/orbit/gem_render，等于整轮都没跑。
- **两处真 UB（负数左移）**，被恢复后的 UBSan（`-fno-sanitize-recover=all`）当场抓出：`render.c` 视觉缓存快路径的 `dx<<8`/`dy<<8`，`affine.c` identity 分支的 `dx<<8`/`-(dx<<8)`/`dy<<8`——精灵墨迹在中心左侧/上方时 dx/dy 为负，左移负值是未定义行为（板上 GCC 编成移位指令恰好正确，但标准上是 UB）。改为等值 `*256`（边界内与移位逐位相同，见 affine.c 原注释的取值界）。一次枚举全部 UB 用 `scripts/_ubsan_scan.sh`（可恢复 UBSan，不等第一个就停）。
- 验证：WSL Ubuntu-24.04 + gcc 13.3 跑 `scripts/test_kit.py` **EXIT=0 全过**（memory、realtime、world_render 四模式+tile 容量回退逐像素、affine 几何/RGBA 黄金、visual 生命周期、runtime、balance、orbit、gem_render 1248 例）。`logs/host_tests.log`。
- 板上复核 UB 修复**逐像素无影响**：改前 `logs/audit/skc2_on.bgra` vs 改后 `skc3_on2.bgra`（同为 demo B 冻结态、`skc=1`）世界区 y≥44 共 230,400 像素 **0 差异**，仅 HUD 的 HW 帧率数字字形 25 像素（读数本身 41/40）。

## 实测（同板同固件，冻结 demo B@384，`]` 开关，8 个稳态报告块平均）

| 指标（每帧@100MHz） | `sort_kc=0` | `sort_kc=1` | 变化 |
| --- | ---: | ---: | ---: |
| wsort | 2.017 ms | 1.515 ms | −0.502 ms（−24.9%） |
| cpf | 24.539 ms | 24.102 ms | −0.437 ms |
| fps | 40.75 | 41.49 | +1.8% |
| wshad | 7.579 | 7.643 | 噪声 |
| wbody | 12.268 | 12.269 | 0 |
| wmake / wsub | 3.119 / 9.002 | 3.119 / 9.067 | 噪声 |
| wproj | 0.183 | 0.183 | 0 |

最终固件日志 `logs/ab3_skc_{off,on}.log`。此前两版固件同法测得 wsort 差 −0.510 ms（2.025→1.515，`logs/ab2_skc_*.log`）与 −0.510 ms（`logs/ab_skc_*.log`）——**三版固件 wsort 差三次一致**，cpf 差 −0.44 ms 同量级。

- **A/B 以报告为准**：切到板上的第一版中间固件开机后报告 `skc=0`，而 ELF 里 `main` 确实写了 1（`0x80ad70: sw a5,-812(a4) # sort_kc`），即一个**杂散 UART RX 字节命中了 `]` 处理分支**（`handle_input` 逐字节读 RX，见 AGENTS 的 UART RX 注意）。所以本轮 A/B 不再假设默认态，而是**先读报告里的 `skc=` 再分段采样**：OFF 段 18 个报告全 `skc=0`，ON 段末 13 个报告全 `skc=1`。诊断开关的 A/B 一律要这样做。
- **像素审计**：暂停冻结态 `logs/audit/skc3_on2.bgra` vs `skc3_off.bgra` → **WORLD(y≥44) 0 差异**，仅 HUD 25 像素、全在 x∈[443,448]、y∈[10,15]（HW 帧率数字字形本身 41/40）；同状态连续两帧 `skc3_on2` vs `skc3_on3` **total 0** 作对照，证明场景静止。方法同上一轮：`capture_frame_jtag.py` 出 `.bgra`，`_cmpframe.py` **只能喂 `.bgra`**（喂 `.bmp` 会因文件头/行序报假差异）。
- 计数注意：两段 A/B 里 `nen`（calls_enemy/帧）会读出 329/337/384 等不同值，但 wbody/wshad/wmake/wsub 逐项相同、且跨版本抓帧世界区逐像素相同——**判断场景是否一致请看阶段计数和抓帧，别看 nen**。

## 本轮否掉的两条路（有硬证据，别再走）

1. **「黑色阴影提前提交填排序空隙」不是逐位等价**：`rtl/pixel_operator.v` 的混合是 `floor((fg*a+bg*(255-a))/255)`（`div255` 精确、**无四舍五入**），两个**不同 alpha**的黑阴影叠加时中间那层 floor 会丢精度，交换顺序结果可差 ±1。敌人阴影若全同 alpha 才安全，但死亡阴影 alpha=`196*(9-age)/9` 逐帧变化、slow/freeze 敌人画的是**彩色光环**而非阴影，故通用提前提交无法保证零差异。**未实现。**
2. **不存在「重复的 CPU 字形 pass」可删**：`draw_text` 开头就是 `if(!ui_text)return;`（render.c:85），而 `rect/sprite_data/transformed` 是 `if(ui_text)return;`（105/118/137）。所以 `draw_hud` = pass1（ui_text=0，全部 DMA 几何：面板/矩形/图标）+ pass2（ui_text=1，**只有文字**，GPU 文字开启时走字形 blit，否则走 CPU 像素）+ 伤害弹字。板上已验证：`@`（hud_skiptext）跳过 GPU 字形后 HUD 文字整体消失（2371 像素变面板底色 `18100bff`），说明 pass2 的字来自引擎。**别据此「优化」删 pass2。**

## 快路径之后的瓶颈与下一步候选

- `wsort` 1.515ms 里引擎仅 0.28ms，**约 1.2ms 引擎空等**；但候选①已否（见上），只剩排序本体：剔除（`ce` 约 0.53ms/384 敌人 ≈ 138 周期/个，读 OCR 里 32B 步长的 `kenemies`）与 DDR 上的 `skey0/skey1`（热 bss 仅余 1416B，放不下 7KiB，故不能简单搬到 OCR）。
- 更大的 CPU 块仍是 `wbody` 12.42 / `wshad` 7.53（提交路径成本；16 项稀疏环每 16 条命令要发一次**全 D-cache 冲刷**，因为本核只译出整 cache 的 `0x500f`）。
- 引擎硬底 `se1+se2+se4+se5 ≈ 18.4ms ≈ 54fps`（约 9/17 快路径后同口径）；本帧 cpf 24.1ms，仍有约 5.7ms CPU 暴露。

## 板子 / 文件状态

- 板子现运行**最终固件**：demo B 冻结态、`skc=1 vid=1 idf=1 rdp2=1 noMidFence=1`，underflow/axi=0，COM22 已释放。
- 启动自检全过：`ST copy24/copy20u/fill24/edge/bledge/blend32` 全 0，`cache_before=stale=fresh` 正常，`save_load=1`、`gold=20957`、解锁 7；主菜单 14/14 与 25/25 个阶段 60FPS、欠载/AXI/丢帧全 0。
- 应用 4,515,692B、CRC32=2700300438、sha256=9e8f6e5fc1d805b7c63b9c484d2816ad2dcc0d173f2af5a80744a1a6d9ef1b95；`hot_end=f9009248`、`bss_end=f900ca98`、`ddr_bss_end=00cfdec0`（热点仍 44KiB OCR）。boot 1584B 未改。
- 本轮改动文件：`firmware/render.c`、`firmware/affine.c`、`firmware/main.c`、`tests/test_world_render.c`、`scripts/test_kit.py`，新增 `scripts/_ubsan_scan.sh`；审计帧 `logs/audit/skc{2,3}_*`、主机日志 `logs/host_tests.log`。运行主机回归：`wsl -e bash -lc "cd /mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi && python3 scripts/test_kit.py"`（Windows 本机 MinGW 缺 asan/ubsan 运行库且无 `sys/mman.h`，跑不了）。
- **未做**：L/I 场景 sort_kc A/B、九技能 12 板完整 32 位矩阵、180s 压力、确定性 3600 步回放哈希；未写 Flash、未提交/推送。

---

# 上一交接：阴影几何缓存快路径 visual_identity（2026-09-17，纯固件）

更新 2026-09-17。接续持续环形 DMA（稀疏 16 槽 bit，11:49）。本轮用阶段饥饿探针定位到**阴影阶段 CPU 生产慢（引擎仅约 51% 忙）**，实现 angle-0 单位贴图几何缓存快路径，**B@384 33.1→40.0 FPS（+20.8%），WORLD 逐像素 0 差异**。**未写 Flash、未 commit/push；bit 仅 JTAG SRAM、固件仅 DDR，掉电回 09-15 15:23 旧 Flash。**

## 两个关键 bug（影响 warm-reboot 与所有 .ddr_bss 默认开关）

1. **持续 DMA 的 f_tail/f_got 是 FPGA 上电以来只增不清的绝对计数，CPU reset（`dev.py --boot`）不清**；旧 `blit_queue_init` 写 tail=0 被硬件「tail 只能单调增大」逻辑拒绝，fetch 永不启动 → 首次烧录正常、之后每次 warm reboot FAIL=9 死锁。已修 ring 分支：写 f_base → 等 `(B(0xb4)&0xff)==0` drain → `g=B(0xb8)`(f_got) → `r_submitted=r_cleaned=r_reclaimed=g`、`r_base=B(0x64)-g` → `B(0xb4)=g`。ring_toggle OFF→ON 早有同样对齐逻辑。
2. **`.ddr_bss` 是 NOLOAD：启动只清零、从不加载 `=初值`**。上电实测报告 `idf=0 vid=0`，即 `identity_fast` 此前从未真正默认开启。已在 `main.c` `blit_queue_init()` 后显式 `vid_fast=1; identity_fast=1;`。**任何 .ddr_bss 开关的「=1 默认」都必须在启动代码显式赋值，不能靠段初值。**

## visual_identity 快路径（render.c，.text.ddr）

- 阴影 / slow 光环 / player 阴影 / props 阴影 / props 本体全是 angle0、scale256、无 flip/shear。除屏幕平移外几何量每贴图 id 恒定，缓存一次：`VidGeom vidcache[64]`（.ddr_bss，直接映射，magic key=`(id+1)^0x56495649` 防 NOLOAD 残留碰撞），每实例只做平移 + clamp + 填 Affine。
- 公式严格镜像 `affine_make_cropped` 的 angle0 分支。**易错点（实测踩中）：中心偏移 `bx=cx+(a*ox+b*oy)/2` 是除以 2，不是 256**——`ox=(sx*2+cw)-tw` 天然 2× 尺度，a(Q8)·ox(Q1)=Q9，/2 回 Q8。曾臆写成 /256；整贴图阴影 ox=oy=0 不受影响，只有裁剪阴影（如 id29 oy=-1）中心偏半像素。
- `?` 键切 `vid_fast`（运行时 A/B，回退 visual_sprite）；**不能用 `,`**（dev.py `--keys` 逗号分隔）。main.c 报告加 `vid=`。
- 同板三档 A/B（B@384，wbody 三档 11.67/11.67/11.72 证场景一致）：vid1 idf1 cpf25.02/fps40.0；vid0 idf1 cpf30.16/33.2；vid0 idf0 cpf30.21/33.1。**几何缓存净收益 cpf −5.14ms(−17%)、wshad 13.86→8.73(−37%)、wmake 7.23→3.06(−58%)、wsub 约 −0.6**；identity_fast 净≈0（保留仅为修复默认值，数学恒等精确移位）。
- **像素审计方法（重要纠正）**：`capture_frame_jtag.py` 同时输出 `.bgra`（921600B 原生 top-left BGRA）与 `.bmp`；`scripts/_cmpframe.py` 按 4 字节原始 BGRA 步进，**必须喂 `.bgra`**。喂 `.bmp` 会因 54 字节头 + RGB24 三字节 + 底上行序报出假差异（本轮曾被误导报 18 像素）。流程：进 demoB(`0:b`)→暂停(`7:q`)→抓 A→切开关重绘→抓 B→`_cmpframe.py A.bgra B.bgra`；暂停下同状态两帧对比=0 证静止。最终目标态 vs 全旧 **WORLD=0**，仅 HUD 右上 fps 数字 12 像素（40 vs 33，预期）。

## 快路径之后的瓶颈（B@384 目标态，cpf25.02/fps40，logs/audit/t_both.log，脚本 _stage.py）

- 引擎硬底 eng ≈ se1 0.39 + se2 6.35（阴影）+ se4 11.17（主体）+ se5 0.47 = **18.38ms（约 54fps 上限）**；se0 ring 反压 5.21ms 是 CPU 喂饱重命令后等引擎（健康）。
- body：wbody11.67 / 引擎11.17，95% 满载，健康。shadow：wshad8.73 / 引擎6.35，CPU 缝隙已从 5.9 降到 2.4ms。
- **关键路径 CPU 缺口**：`wsort` 2.01ms（基数排序，期间引擎空等 se1 仅 0.39，饥饿约 1.6ms；阴影/主体都等排序结果）。候选：①敌人阴影全是同色纯黑 alpha196，同色 source-over 叠加可交换，可在排序期间/之前按数组顺序提前提交填满引擎（死亡阴影 alpha 衰减、props/player 阴影异 alpha 不提前），须 .bgra 零像素验证重叠阴影；②`wsub` 9.4ms（80B 描述符 write-allocate RFO/回写），连续 ring 布局历史省约 1ms，需改 RTL 重综合；③sort 本体 2ms 算法/布局优化。
- 理论底 eng + hud(~1.9) + 逻辑 ≈ 22–23ms（约 43–45fps），当前 25ms，gap 约 2–3ms。

## 板子 / 文件状态

- bit=`outflow/riscv_hdmi.bit` 稀疏 16 槽持续 DMA（2026/9/17 11:49，LUT28117/FF25621/RAM252 slack+0.026）JTAG SRAM；固件 `build/blit.bin` 4514684B 在 DDR；运行 vid1 idf1、ring1、mid-fence ON，underflow/axi=0，空场景 8/8 60fps。
- 改 C：`render.c`（visual_identity + vidcache + vid_fast + stage 探针）、`main.c`（vid 报告 + 显式使能）、`game.c`（`?` 键）、`game.h`（extern vid_fast）、`hw.c`（warm-reboot 对齐、fail9 现场 dump、se0 反压计时）；新脚本 `scripts/_abparse.py`、`scripts/_stage.py`；审计帧 `logs/audit/*.bgra`（tgt/leg 为最终 A/B）、三档报告 t_both/t_vidoff/t_alloff.log。
- 未做：B/L/I + 九技能 12 板逐像素矩阵、180s 压力、确定性 3600 步回放哈希；诊断探针 stage_eng/se/fail9 dump 定稿后精简；连续 ring / 阴影提前提交 / sort 优化为下一批候选（均须同板 A/B + .bgra 零像素，不得删敌人/阴影/透明度或改混色顺序）。

---

# 上一交接：世界渲染去除中途 fence（noMidFence，2026-09-16，纯固件）

更新：2026-09-16 晚。接续 RDP2，本轮去掉世界渲染两个阶段边界的强制 fence，零像素差异、B@384 +约2.7%（36.0→37.0 FPS）。**未写 Flash、未提交/推送；新 bit 仅 JTAG SRAM、新固件仅 DDR，掉电回 15:23 旧 Flash。**

现场注意：本轮用户拔插过板子，FPGA 一度从 Flash 启动回落成无 RDP2 的旧 bit（阶段报告 `rdp2=0`）；已用 `scripts/run_on_board.py` 重新 JTAG 配置 `outflow/riscv_hdmi.bit`（RDP2，run_on_board 末尾的帧率自检因 --seconds 太短报 phases=0 失败，但 “finished with JTAG programming” 成功，可忽略），再 `dev.py --boot` 下载新固件，现 `rdp2=1`。

## 改动（仅 C，不综合）

- `firmware/render.c`：`draw_world` 地形后、实体后两处 `blit_fence()` 改为 `if(no_midfence)blit_sample();else blit_fence();`。队列严格串行保序（仅 Q_IDLE 才 pop 下一条），跨命令 WAR 由命令顺序保证，中途 fence 非必需。
- `firmware/hw.c`：新增全局 `no_midfence=1` 与非阻塞 `blit_sample()`（只按 0x60 累计 eng_cycles 做阶段记账，不排空；tile_recording/无队列时直接返回）。
- `firmware/game.h`：extern 与 `blit_sample()` 声明；`firmware/game.c`：诊断键 `.` 切换（**不能用 `,`，会被 dev.py `--keys` 的逗号分隔吞掉**；`--keys` 调度只在 `--observe` 窗口内生效，`--run-seconds` 只是自治等待）；`firmware/main.c`：阶段报告新增 `noMidFence=`。
- 新脚本：`scripts/_alpha_probe.py`（纯 zlib PNG alpha 分布）、`scripts/_ab_mf.py`（按 noMidFence 分段统计 PER1/帧率中位数）、`scripts/_cmpframe.py`（两张 .bgra 逐像素/分区比较）；上轮 `_perf_breakdown.py` 保留。

## 实测与审计（详见 docs/ddr-profile.md 2026-09-16 noMidFence 段）

- 同板同固件三段 A/B（RDP2 ON、demo B 384 敌人，`logs/ab_mf3.log`）：FPS 中位 36.03→37.00，cpf 27.08→26.49 ms，world 24.98→24.39，cpu 9.07→8.47；p00/p05/p15/p03/p0a 等引擎硬件计数全部不变（纯 CPU 调度收益）。
- 像素：暂停态 `logs/audit/mf_on.bgra` vs `mf_off.bgra`，世界区 y≥44 共 230,400 像素 0 差异；仅 HUD 帧率数字字形 15 像素（“36/37”读数）。
- alpha 复核：demo B 的 kit 32×32/48×48 敌人每行真半透明，阈值化不减背景读行；仅 PSB 高清角色（zombie/manold）受益但非主力。零差异+立即模式+不做 tile 下，背景读/写请求数是几何硬下限，p15 短读往返延迟为物理墙。

## 板子当前状态 / 下一步

- 停在暂停 scene7、384 敌人、rdp2=1、noMidFence=1、underflow/axi=0、COM22 已释放。blit.bin 4,510,156 B。
- 零差异小修小补边际已 <2~3%；要再向 60FPS 突破只剩架构级：硬件自动 tile/band 合成（历史 CPU 回放 tile 四连测否决 34→10FPS，但片上合成本身外部读 -70%/写 -87%，若改为硬件内重放可避开 CPU 开销，RAM 252/256 紧张、工程量大，**需用户授权**），或接受亚级视觉差异（对 kit 主力敌人基本无效，不建议）。
- RDP2 遗留形式化缺口仍在：L 场景 `-` A/B、B/L/I+九技能 12 板完整 32 位矩阵、完整 180s N。固化（verify_flash_boot / git）须先获用户明确授权。

---

# 上一交接：两在途读流水线 RDP2（2026-09-16）

更新：2026-09-16。接续 DDR 行流水线，本轮把读通道从「单在途突发」改为最多两笔在途，并修复了新硬件首次上板的固件挂死。源码和 JTAG/DDR 已更新；**未写 Flash、未提交/推送，掉电回 15:23 旧 Flash**。

## 本轮做了什么

- 三层读并发：`axi_read_mux DEPTH=2`、`axi_bridge_128 NCTX=2`（修复第二上下文选择器：`ctx2=qh^1`，不能用分配尾指针 qt）、`blit_dma` 仿射背景读 2 槽 FIFO（bg_at/bg_ac/bg_rc 三游标锁步，同 ID 保序）。门控 cfg_flags bit11=2048 正向使能；能力寄存器 **0xa8='RDP2'=0x52445032**，`read_pipe2` 探测、`-` 键切换、报告 `rdp2=`。
- **挂死根因与修复**：能力位最初放在非对齐地址 0xa5，APB 回 SLVERROR，CPU 在 `blit_queue_init()` 总线级卡死（UART 停在 ST blend32、JTAG halt/mdw 无输出）。C 面包屑定位到就是 `B(0xa5)` 这一读；改到 4 对齐的 0xa8（blit_dma + blit_queue 包裹层各放一份签名，hw.c/game.c 同步），挂死消失。教训：新增 APB 能力寄存器只能取 4 对齐地址。
- PER1 共享读 pending 单比特改 2 位在途计数 `perf_read_out`，p15 口径随之更新（docs/ddr-profile.md）。

## 实测（同板同固件 `-` A/B，bit 2026/9/16 01:55）

- B 固定 384 敌人：ON 稳定 36 / OFF 稳定 35 FPS（+2.9%），两段 ON/OFF 重复一致；I 固定 256：ON=OFF=37（无收益）。机理：`p0a producer_buffer_wait` -约22%，但 `p15 shared_read_gap` 不变——共享 DDR 通道串行饱和，两在途只平滑引擎内部填充，消不掉 DRAM 延迟。收益温和、场景相关，不相加。
- 120 秒持续 B（rdp2 ON）：73 报告、fps 35..36、underflow/axi_errors/FAIL/logic_clamps 全 0。
- 像素：B（ON/OFF/ON 三帧）、I（ON/OFF）暂停冻结态各 921600B 逐字节 0 差异（`logs/audit/{on,off,on2}_b.bgra`、`{on,off}_i.bgra`）。仿真 tb_mux2/tb_bridge2/tb_affine_bridge（PIPE=0 cycles=470467/inflight1；PIPE=1 cycles=470735/inflight2/wide_early_wait512）全绿、50 黄金帧零差异。
- 资源：Memory 252/256、XLR 46129/60800(75.87%)、DSP23，最差 setup +0.338ns/hold +0.026ns，CPU 100MHz；综合 `logs/synth_rdp2b.log`，bit `outflow/riscv_hdmi.bit`（2,701,287B，01:55）。应用 4,509,928B。

## 未做 / 下一步

- L 场景 A/B、九技能完整 12 板形式化像素矩阵未跑（读路径与模式无关，已由 B/I+仿真覆盖，但不得宣称 12 板全过）。
- 真正剩余瓶颈是 `p15 shared_read_gap`（共享 DDR 读延迟/带宽，物理串行），DEPTH=2 消不掉；后续方向应是减少共享读请求数/读字节或改善突发效率，而非继续加在途数。
- 临时脚本 `scripts/_halt_pc.py`（失败的 JTAG 探针，可删）、`scripts/_ab_parse.py`（A/B 解析，可留）；临时 vvp `tests\_*.vvp` 可删。
- C-only 改动用 dev.py 不综合；RTL 改动先 iverilog 再 build_fpga.cmd。不要提交/推送/写 Flash。

---

# 上一交接：DDR 行流水线与逻辑时间解耦（2026-09-15）

更新：2026-09-15。用户要求逐项优化DDR访问效率，并解除逻辑速度与绘制帧率绑定。源码和JTAG/DDR已更新；此前宝石缓存/紧凑队列记录已存 `docs/history/handoff-before-latency-realtime-20260915.md`。

## 实现

- `firmware/realtime.c/.h`：CLINT固定60Hz累加器，每绘制迭代0..8逻辑步，余数保留；133ms追赶窗口限幅计入`logic_clamps`。开始/恢复/重开重新计时，内部进入暂停/升级/宝箱/死亡即停止追赶；抓图是主动冻结诊断。方向状态保持，单字符脉冲只消费一次，零步时不丢输入。菜单提示计时仍运行，游戏frame冻结。
- `rtl/blit_dma.v`：四组现有行块独立记录采样完成、背景请求和读取完成。采样后续行与DDR读取前行并行；原顺序写出、半透明混色、透明/二值alpha免读规则保留。出错停止发布/新写，已assert的AR保持到握手并排空RLAST，最终仍等待真实B。
- `0xa0=BGP1`，flags[10]串行对照；Z同板开关，`bg_pipe`遥测。Y两/四行开关独立保留。`axi_bridge_128`/`axi_read_mux`没有增加outstanding请求或改响应顺序。纹理小缓存撤回12槽实验，正式仍8槽+1大槽，共48KiB。

## 已验证结果

同一硬件、同一4503960B固件，冻结画面后开启/关闭/开启各20秒，排除过渡报告：

| 场景 | 关闭FPS | 开启FPS | 提升 | 关闭/开启报告 |
| --- | ---: | ---: | ---: | ---: |
| 384敌人B | 33.2717 | 34.6471 | 4.1338% | 10/21 |
| 256敌人+12雷击L | 37.5000 | 38.7097 | 3.2258% | 12/24 |
| 256敌人+512宝石I | 32.7571 | 33.6449 | 2.7103% | 10/21 |

B世界绘制28.1945→27.0017ms，读等待9.1098→8.9615ms。读请求仍约17204次/帧；主要收益来自阶段重叠，不是请求合并。原始UART、JSON和汇总：`logs/latency_[BLI]_uart.*`、`logs/latency_performance.json`。旧硬件同一新固件B另测33.4286FPS（13报告），口径与Z对照分开。

实时调度器在旧队列硬件的90秒N测试中：47报告，11个相邻RUN区间24.0833秒显示时间/24.0333秒游戏时间，绘制27.4048FPS、逻辑59.8754Hz，全部报告限幅0、欠载/AXI0。`logs/latency_realtime8_uart.log`、`logs/latency_realtime8_timing.json`。4步试验已替换为8步，不采用4步日志作为最终结论。

最终新硬件/新固件180秒N组合压力测试通过：83个完整报告（排除首个过渡报告后82个），28个相邻RUN区间共72.7333秒显示时间/72.7000秒游戏时间，绘制23.0981FPS（区间17.0616～43.9024）、逻辑59.9725Hz。全部83报告追赶限幅0、欠载/AXI0，背景流水线开启；最多334敌人、512掉落、106投射物。每绘制帧逻辑16.533ms、世界22.949ms、HUD3.740ms，拖尾3.564ms包含于世界。慢绘制帧现在执行多个逻辑步，不能与旧版每绘制帧一步的动态N记录计算严格A/B。`logs/latency_final_N_retry_uart.log/.json`、`logs/latency_final_N_retry_timing.json`、`logs/latency_final_N_retry_summary.json`。

B/L/I及九技能共12张完整ARGB板图审计全部0差异：`logs/latency_audits.json`、`logs/frames/latency_*.audit.log`。UART BMP仅RGB332预览，审计比较完整32位。主机ASan/UBSan、120/60/30/20/10绘制频率状态一致性、暂停/奖励、计时边界通过：`logs/latency_host_final.log`。

RTL两/四行、串行/并行、共享读争用均通过50黄金帧、48填充边界、延迟B和读/写错误排空恢复。最终长延迟/反压/所有权断言`logs/latency_drain.log`：2565扫描突发逐拍正确，108844次跨行并行采样、2776个延迟写回应。旧Fill/Copy/Blend/key/队列回绕/快照/重启通过`logs/latency_queue.log`。命令与限制见`docs/ddr-latency-realtime.md`。

## 镜像与资源

- map/interface/pnr/pgm全PASS；RAM225/256、LUT26495、FF25204，DSP23。setup最小+0.286ns，hold+0.026ns，core_clk100MHz setup+2.186ns。`logs/latency_fpga_build.log`、`logs/latency_riscv_hdmi.timing.rpt`。CPU OCR仍64KiB，HDMI参数不变。
- 应用4503960B，CRC32=3180441557；hot_end=f9008a28、bss_end=f900c988、ddr_bss_end=00c9b080，热点/状态余1656B。boot1584B未改。
- `logs/latency_images.json`：最终应用/ELF/bit/hex哈希。完整DDR读回SHA256与应用一致：`logs/latency_readback.json`；SHA256=9c71cc160f2c6dac952e7ed21bc264d8aa4cef9cc6c480ee05ffe215906572f0。
- 当前Flash仍为15:23旧配置/应用（4502532B），本轮没有写入。掉电不会保留本轮JTAG/DDR修改。旧Flash验证、镜像、存档信息在前一交接归档中，不把JTAG运行误写为Flash固化。

## 最终运行状态

首次180秒N尝试因Windows串口`ClearCommError`拒绝访问中断，原因未确定；原始失败日志保留为`logs/latency_final_N_board.log`和`logs/latency_final_N_uart.log`，不能计为180秒通过。串口恢复后只读探测确认新版本仍在运行，随后独立重测完整180秒通过，采用上面的retry结果。

已运行`logs/latency_restart.py`，通过cache清理跳板重启已完整读回校验的DDR应用，没有重配旧配置。8项启动自检通过，14个完整主菜单报告，稳定60FPS、scene0/frame0/rx0，追赶限幅/欠载/AXI0，背景流水线及其他默认优化开启。日志`logs/latency_restored_menu_uart.log`、`logs/latency_restored_menu.json`、`logs/latency_restart_result.log`。COM22已释放，无残留Python/OpenOCD验证进程。

不要提交、推送或写Flash。C-only改动用dev.py，不综合；RTL改动先仿真再build_fpga.cmd。尚未承诺全程60FPS，短读往返延迟仍是后续优化空间。

---

# 本轮补充（RTL 评估 + 一次已回退的 C 实验，2026-09-17 深夜）

## RTL 读通道：拓扑、真正卡点与改动清单（**未落地**，下轮执行）

拓扑：`blit_dma`（窄 4B 读，bg 2 槽 FIFO：`bg_at/bg_ac/bg_rc` 三游标 1 位翻转锁步）→ `axi_bridge_128`（窄→宽，**NCTX=2 硬编码上下文**，选择逻辑 `ctx2=qh^1`、`is_2`/`rx_2` 用 `qn==2'd2` 判定）→ `axi_read_mux`（`DEPTH=2`，纯 FF 状态）→ DDR。`p05 narrow_ar_wait 39.6%` 就是 DMA 在等 bridge 的 `arready`（第三笔 AR 无处可放），所以**唯一有效改法是三层同时加深**：

1. `axi_bridge_128`：NCTX 2→4，把 `ctx2=qh^1` 换成空闲上下文扫描（这是最容易出错的一段，RDP2 当年就在这里踩过坑）；每上下文 `rf_*` 接收 FIFO 约 0.25KB LUTRAM → NCTX=4 约 +0.25KB（整板 RAM 252/256，尚可）。
2. `axi_read_mux`：`DEPTH 2→4`（纯 FF，`q[OW*DEPTH]`、`cnt` 已参数化）。
3. `blit_dma`：bg 槽 2→4（把 `bg_occ/bg_ar/bg_sbuf/bg_idx` 扩到 4 项、游标改 2 位模 4；**像素存储就是现有 4 个行块，不额外吃 RAM**）。

验证链：`tb_affine_bridge`(PIPE=0/1 inflight 计数) + `tb_mux2`/`tb_bridge2` → `scripts/build_fpga.cmd`（map/interface/pnr/pgm）→ 上板 `-` 键 A/B（照 RDP2 的做法）。**预期量级：参照 RDP2 的 1→2 只有 +2.9%（且 p15 不变），三层加深应是「几个百分点」量级，不是翻倍**——不要按 p05/p15 的 39.6%/34.4% 直接外推。

## 已回退的实验：把敌人阴影提到排序之前填引擎空等（**负结果，勿重试**）

动机：排序 1.53ms 期间引擎只有 0.28ms 活可干（空等约 1.2ms）。阴影全是黑色、alpha 196（`slow/freeze` 光环、死亡衰减阴影、异 alpha 类型都排掉时）⇒ 等 alpha 的黑色 source-over 是同一逐像素算子，叠加次序无关，**理论上可以整段提到排序前**。已实现 guard（`sh_flat`）并**通过 host 世界渲染逐像素回归**（4 个 demo 模式 commands/pixels 计数逐项不变）。

**但板上是负结果**：cpf 22.418→**23.775ms**、wsort 1.532→**9.056ms**、fps 44.61→**42.06**（`logs/ab8_shhoist.log`）。原因：384 条命令的提交被搬到关键路径前端后，**ring 的 16 槽反压把「CPU 生产」与「引擎执行」串行化**了（bg 的引擎时间从 0.36ms 涨到 6.79ms），非但没有盖住排序空等，反而让整帧变长。已完整回退并重测：cpf **22.538ms**、fps **44.37**（`logs/ab9_revert.log`，wbody 11.499≈11.486 证场景一致）。

**结论**：想填排序空等，任何方案都**不能往那个窗口塞 CPU 提交工作**——那窗口缺的是「已排队的引擎活」，而引擎活又必须先由 CPU 产出，形成先后矛盾。这也解释了为什么 C 侧到头了。

## 本轮回退后的最终状态

- 保留：①命令提交热路径搬片上＋几何命中不回读（本轮 −1.238ms 主项）②世界→HUD 不排空（−0.25ms）③`ehot` 片上敌人记录（−0.035ms）。合计 cpf **24.102→22.538ms（−6.5%）**、fps **41.49→44.37（+6.9%）**。
- 腾出片上空间：`next_enemy`(768B) 移到 `.ddr_bss` → `bss_end=f900cd50`、片上 bss 余 **688B**。
- 应用 4,516,108B；板上运行本版、demo B 冻结态、`skc=1 vid=1 idf=1 prof=0 noMidFence=1`，欠载/AXI 0。未写 Flash、未提交。

## RTL 第一步已落地并仿真通过：blit_dma 背景读 2 槽 → 4 槽（**尚未综合/上板**）

改 `rtl/blit_dma.v`：bg FIFO 由「两个固定槽 + 1 位翻转游标」改为 `localparam BG_SLOTS=4` 的数组式（`bg_occ/bg_ar` 4 位、`bg_sbuf[0:3]`、`bg_idx[0:3]`、`bg_at/bg_ac/bg_rc` 改 2 位模 4 自增），分配/AR 接收/R 接收三处逻辑改用索引访问；`cfg_flags[11]=0` 仍退回严格单在途做 A/B。**没有额外吃 RAM**：行块存储就是现有 4 个 256 像素行块，这里只是引用它们的槽位表。

- 为什么是 4：行块恰好 4 个，而槽位只有 2 个 → `p05 narrow_ar_wait 39.6%` 的来源之一就是「第 3 个行块的背景读没地方排队」。4 槽让 4 个行块的背景读都能在首笔返回前全部请求出去。
- 仿真（iverilog，`tests/tb_affine_bridge.sv` + `rtl/blit_queue.v,blit_dma.v,axi_bridge_128.v,axi_read_mux.v,pixel_operator.v,sprite_cache.v,sprite_tint.v`；tb 里 `u.core.bg_sbuf0/1` 已改为 `bg_sbuf[0]/[1]`）：
  - `PIPE_BG=0`（旧串行口径）：**PASS** 50 黄金帧，`max_inflight=4`，cycles=468925。
  - `PIPE_BG=1`（板上口径）：`max_bg_inflight=**4**`（改前为 2），cycles=**374526**，`cross_row_samples=2356`。
  - 同一 tb 口径下 468925→374526 = **−20.1% 命令时长**。**注意**：这是「引擎内部填充」的收益，不是帧率承诺——RDP2 当年 1→2 实测只 +2.9%（p15 不变），上板收益必然远小于 20%。
- 第二步已落地：`axi_read_mux` 模块默认 `DEPTH=2`→**4**（顶层例化未覆盖参数，故默认即生效；纯 FF 状态，无额外 RAM），`tests/tb_mux2.sv` 同步改 DEPTH=4。单元测试 `TB_MUX2_PASS`（从端只收 2 笔在途，正好验证「mux 深、从端浅」）。组合回归（4 槽＋DEPTH=4，PIPE_BG=1）`max_bg_inflight=4`、`cycles=374526`、`cross_row_samples=2356`，读错误排空/恢复与提前读重叠检查通过。
- **重要更正（同日晚些时候测出）**：`tb_affine_bridge` 的 `PIPE_BG=1` 组在**未改动的原始 RTL 上就是 FATAL**（试了 `PIPE_BG=1`、`PIPE_BG=1 PIPE_WR=0`、`PIPE_BG=1 SCAN_TRAFFIC=1` 三种调用，全部 `wide_early_wait=0` + `FATAL: line413 second wide AR never pre-positioned during prior burst`）。也就是说 **`wide_early_wait` 断言是旧口径**（RDP2 轮记录的是 512），此后几轮（WRP2／四行块等）改了宽 AR 的预排时序，断言没跟着更新，**与我这次的 4 槽改动无关**——上一节里「我的改动打破了 bridge 时序契约」的说法作废。
- 4 槽改动实测到的真实效果（同一次 `PIPE_BG=1` 运行，注意该组本来就会在结尾 FATAL）：`max_bg_inflight` 2→**4**、cycles 469304→**374526**。**仍决定不留在树里**：唯一能跑到 4 槽的配置本来就 FATAL，等于没有任何绿色用例覆盖它；且收益被 bridge NCTX=2 卡住。当前树内 RTL 已完全回退干净（`bg_sbuf0/1` 标量槽、mux DEPTH=2、tb 同步回退）。
- **正确的推进顺序（下一步）**：①先把 `tb_affine_bridge` 的 `wide_early_wait` 断言更新到当前 RTL 的真实宽 AR 行为，让 `PIPE_BG=1` 组重新变成可用的闸门；②`axi_bridge_128` NCTX 2→4（`ctx2=qh^1` → 空闲上下文扫描、泛化两处 `qn==2'd2`）；③再重新加 DMA 4 槽 + mux DEPTH=4，用①的闸门复测（判据：`max_bg_inflight=4` 且 50 黄金帧 PASS）；④`build_fpga.cmd`；⑤上板 `-` 键 A/B + 像素审计。
- **其余待做**：①`axi_bridge_128` NCTX 2→4（真正的上限：DMA 现在能排 4 笔，但 bridge 只接受 2 个上下文，所以上板收益会被它吃掉；改法是 `ctx2=qh^1` → 空闲上下文扫描，最易出错处）②`axi_read_mux` DEPTH 2→4 ③`build_fpga.cmd` map/interface/pnr/pgm ④上板 `-` 键 A/B（rdp2 流程）+ 像素审计。**在②完成前不要指望明显收益**。

## 关键发现：第二笔读的 AR 没有提前发出去（这解释了 RDP2 为什么收益小）

`tests/tb_affine_bridge.sv:270` 的原话是判据，我复核了它的语义：

```verilog
// A wide AR waiting while the previous wide burst still drains proves the engine
// pre-positioned the next request; ...
if(sa_arvalid&&!sa_arready&&rstate!=0)wide_early_wait=wide_early_wait+1;
```

即 `wide_early_wait` 数的是「**DDR 从端正在流上一笔突发时，仍有一笔宽 AR 在端口上等着**」的周期数——这是**在从端观察到的**属性，不是 RTL 内部计数。干净树上五组参数（`PIPE_BG=1`、再叠 `PIPE_WR=0`、`SCAN_TRAFFIC=1`、`READ_LATENCY=20/40/80`）**全部为 0**，而 `max_bg_inflight` 已经是 2。两者合起来意思是：

- DMA 的**槽位**确实占了 2 个（`bg_n=2`），
- 但第二笔 AR **根本没走到 DDR 端口**——它被挡在 bridge/DMA 里，等第一笔突发收完才发出去。

**所以 RDP2 那 2 个上下文并没有真正把两笔读的 DRAM 延迟重叠起来**，这正解释了当年实测 `p15 shared_read_gap` 纹丝不动、只拿到 +2.9%（只降了 `p0a`）：在途数上去了，但第二笔的 AR 发得太晚，延迟没有被盖住。

**这把 RTL 任务的重心挪对了**：瓶颈不是「槽位/上下文不够」，而是**第二笔 AR 的发起时机太晚**。要改的是提前发起路径——
- `axi_bridge_128` 的 `is_2 = (qn==2'd2) && r_occ[ctx2] && !r_aw[ctx2]` / `isel`（第一笔的窄请求一进来就应把 ctx2 的宽 AR 发出去，而不是等第一笔服务完）；
- `blit_dma` 的 `bg_ac` 只按「AR 被接受」推进（`bg_ar_active && m_arready`），若上游 `m_arready` 因为别的原因压着，第二笔就永远排不上；需确认第 2 个槽的 AR 是否在同一拍就递到端口。

**验证工具就是这条断言**：改对了 `wide_early_wait` 应该从 0 变成非 0（RDP2 轮记录是 512），并且 `max_bg_inflight` 保持 2/4。所以下一步不是「删掉或放宽断言」，而是**用这条断言当靶子把提前发起做出来**——这也回答了上一节为什么不能简单把断言改绿：它是目前唯一在盯这件事的检查。

## 定论：引擎的 DDR 读在实际运行中是**串行**的（RDP2 的双在途没有被真正用起来）

在 `tb_affine_bridge`（`PIPE_BG=1`）上加了三个从端观察探针（第 265 行附近），结果：

| 探针 | 含义 | 实测 |
| --- | --- | --- |
| `wide_early_wait` | 宽 AR 挂起且从端在流突发（`sa_arvalid&&!sa_arready&&rstate!=0`） | **0** |
| `during` | 宽 AR 出现且从端在流突发（不看 ready） | **0** |
| `mid` | 宽 AR 在流突发期间被接受 | **0** |
| `early` | **从端已有在读突发未完成时又接受了一笔 AR**（与 rstate/ready 无关） | **0** |

`early=0` 是决定性的：**从端从来没有同时存在两笔未完成读**。而 `max_bg_inflight=2` 说明 DMA 的两个 bg 槽确实同时占用。两者并存只有一种解释：**第二笔背景读的 AR 是在第一笔突发全部收完之后才递到 DDR 的**——`bg_ac` 只按「AR 被接受」推进（`bg_ar_active && m_arready`），而真正的门是**第二笔 AR 的递出时机**（`bg_ar[slot]` 何时被置起 / `b_bg_request` 何时被拉高），不在 bridge 也不在 mux。

**这解释了此前所有反直觉的观测**：RDP2 把上下文从 1 加到 2 只拿到 +2.9%，`p15 shared_read_gap` 纹丝不动（因为两笔读根本没重叠，延迟没有被盖住）；`axi_bridge_128` 里 `is_2` 那条提前发起路径虽然写对了，但上游没在重叠窗口里把第二笔递出来，它就没有触发条件。

**下一步探针（很小）**：在 `blit_dma` 里数「槽 A 仍未完成（`bg_occ[a]`）时槽 B 的 AR 已递出（`bg_ar[b]`）」的周期数，以及 `b_bg_request` 被拉高的时刻相对上一笔 RLAST 的间隔。若确认第二笔请求本身就来晚了，改法是在**采样阶段就为后续行块预置 `b_bg_request`**（4 个行块本来就都在跑），而不是继续加槽位/上下文——**加深度不解决「发得太晚」**。

## RTL 已落地（未综合）：`axi_read_mux` 的 AR 锁存策略修好，早发读恢复

**根因**（`rtl/axi_read_mux.v` 原第 67 行）：`wire can_load = !ar_v && room_more && any && m_ready;` —— mux **只在从端 ready 的那一拍才锁存请求**，从端一忙就永不锁存，`assign m_valid = ar_v && sel_valid;` 恒低，AR 卡在客户端到不了端口。这与模块自己头部「a registered pending-request keeps ARVALID independent of ARREADY as AXI requires」的说法自相矛盾；动机写在注释里（怕 blitter 占死槽位饿死扫描输出），但代价是**第二笔背景读永远等第一笔收完才发**——DDR 侧退化成严格串行，RDP2 的双在途形同虚设、`p15` 不动、只拿到 +2.9%，全都是这一行造成的。

**改法**：`can_load` 去掉 `&& m_ready`（槽位一空、有人请求就锁存，然后按 AXI 要求保持 owner/地址稳定直到被接受）；保留防饿死——新增 `upgrade`，在被接受之前允许更高优先级者（扫描 b > 取指 c）接管该挂起槽位：
```verilog
wire can_load = !ar_v && room_more && any;
wire upgrade  = ar_v && !ar_take && (pick != ar_owner) &&
                ((pick==2'd1&&ar_owner!=2'd1)||(pick==2'd2&&ar_owner==2'd0));
... if(can_load) begin ar_v<=1'b1; ar_owner<=pick; end
    else if(upgrade) ar_owner<=pick;
```

**仿真判据（`tb_affine_bridge`，`PIPE_BG=1 READ_LATENCY=80`，带从端/DMA 探针）**：

| 判据 | 改前 | 改后 |
| --- | ---: | ---: |
| `wide_early_wait`（AR 挂着且从端在流突发） | 0 | **20992** |
| `during`（AR 出现在突发期间，不看 ready） | 0 | **20992** |
| 50 黄金帧回归 | **FATAL**（line 413 断言） | **PASS** |
| `TB_MUX2_PASS`（mux 单元测试） | PASS | **PASS** |
| cycles | 493018 | 493271（本 tb 从端是串行模型，只能「挂着等」，故周期不变） |

注意口径：该从端是**串行模型**（忙时不接受 AR），所以它只能证明「提前挂起」这件事成立了（这正是那条断言要的），**不能**证明提速；真实 DDR 能流水接受 AR，收益要到板上才体现。

**待做**：①把其余 RTL 回归跑完（`tb_integration`/`tb_bridge*`/`tb_blit*`/`tb_fetch`/`tb_queue`，重点看扫描优先与不饿死）②`scripts/build_fpga.cmd` 全流程（注意 `blit_dma` 的 4 槽改动**尚未**加回，目前树内只有 mux 这一处改动）③上板 `-` 键 A/B + 像素审计。**未写 Flash、未提交。**

## 过程教训（两次踩同一个坑，务必先读这条再动 RTL）

**归因任何 testbench 失败前，必须先在同一文件集/同一参数下取「干净树基线」。** 本轮我两次把既有失败当成自己改动的后果：

1. `tb_affine_bridge` 的 `PIPE_BG=1` 断言 `wide_early_wait>0`：**原始 RTL 上就 FATAL**（五组参数全试过，`wide_early_wait=0`）。此后的轮次改了宽 AR 时序而断言未更新。
2. `tb_integration` 报 `FAIL: blit timeout` ×2：**回退到原始 mux 后仍然失败**，也是既有失败（这套文件集/参数下该 tb 与当前 RTL 已不匹配，需单独查）。

**当前树内 RTL 改动（唯一一处，已验证）**：`axi_read_mux` 的 AR 锁存策略 —— `can_load` 去掉 `&& m_ready`，让请求一有槽位就锁存并按 AXI 要求保持 owner/地址稳定到被接受；新增 `upgrade`（被接受前允许扫描 b / 取指 c 接管挂起槽位，防饿死）与 `pend_rel`（客户端撤销则释放挂起项，避免 `ar_v` 卡死；注意 `release` 是 Verilog 关键字，不能当标识符）。

**判据（`tb_affine_bridge`，`PIPE_BG=1 READ_LATENCY=80`）**：`wide_early_wait` 0→**20992**、`during` 0→**20992**、`PASS: affine 50 golden frames...`（改前该组是 FATAL）；`tb_mux2` `TB_MUX2_PASS`。**注意口径**：该 tb 从端是串行模型，只能证明「提前挂起」成立（正是断言要的），不能证明提速；真实 DDR 能流水接受 AR，收益须上板量。cycles 493018→493271（模型内几乎不变）。

**待做**：①其余 RTL 回归（`tb_bridge*`/`tb_blit*`/`tb_fetch`/`tb_queue`，重点扫描优先与不饿死；`tb_integration` 需先单独查它既有的失败）②`blit_dma` 的 4 槽改动**尚未加回**（树内只有 mux 这一处）③`scripts/build_fpga.cmd` ④上板 `-` 键 A/B + 暂停态 `.bgra` 像素审计。未写 Flash、未提交。

## mux 改动上板实测定论：**中性（无回归也无收益）**，瓶颈在 bridge NCTX

`scripts/build_fpga.cmd` 全流程 **interface/pnr/pgm 全 PASS**（`logs/rtl_mux_synth.log`，0 error），新 bit 已烧录。上板验证（`dev.py --boot` + 冻结 demo B）：自检 0 错、主菜单 60.00fps、欠载/AXI 0。

| 指标（冻结 B@384，各 8~19 稳态块） | 改前 | 新 bit |
| --- | ---: | ---: |
| cpf | 22.538 ms | **22.538 ms** |
| fps | 44.37 | **44.37** |
| wsort / wshad / wbody | 1.532 / 7.057 / 11.499 | 1.532 / 7.057 / 11.499 |
| p05 narrow_ar_wait | 39.6% | **40.0%** |
| p15 shared_read_gap | 34.4% | **34.6%** |
| p03 narrow_read_wait | 34.5% | 34.8% |
| p0a producer_buffer_wait | 23.6% | 23.7% |
| p00 engine_busy | 82.6% | 83.2% |

即改动**逐项不变**（`logs/ab10_muxfix.log`）。两个结论：

1. **mux 那处修复是必要的但非绑定约束**：`p05 = 40%` 是**引擎在等 bridge 的 `arready`**（`e_accept = (qn<NCTX)`，NCTX=2 一满就拒收），不是等 mux。tb 里之所以看着收益巨大，是因为 tb 的从端是**串行模型**（忙时不接受 AR），mux 的 ready-门控在那才是绑定的；真实 DDR 会立刻接受 AR，所以 mux 这一层的门控不绑定。改动留在树内（它让读请求按 AXI 规范提前挂起，`tb_affine_bridge` 的 `PIPE_BG=1` 闸门从 FATAL 变 PASS，是净好处），但**不要再期待它带来帧率**。
2. **真正绑定 p05 的是 `axi_bridge_128` 的 NCTX=2**。下一步改它：`ctx2=qh^1` → 空闲上下文扫描、泛化两处 `qn==2'd2`，且必须与 `blit_dma` 的 bg 槽同步（先前实验证明「只加 DMA 槽」会破坏 bridge 与 DMA 之间的宽 AR 预排节奏）。判据：`p05` 应从 40% 明显下降，`cpf` 相应下降；仿真侧用 `tb_affine_bridge`(PIPE_BG=1，现已可作闸门) + `tb_mux2`/`tb_bridge2`/`tb_bridge_read/stream/wr`/`tb_blit/blit2`/`tb_queue`/`tb_affine`/`tb_fetch`（当前全 PASS）。**`tb_integration` 与 `tb_bridge` 是既有失败（干净树同样失败，已用基线确认），不要拿它们当闸门，但也不要忽视。**

## bridge NCTX 2→4 尝试：**挂死，已回退**（诊断已缩小）

按计划改 `axi_bridge_128`：`ctx2=qh^1` → FIFO 窗口顺序扫描（`ar_scan`/`rx_scan`，`is_h/is_2` 的通用形式）、`rf_mem0/rf_mem1` 合并为 `rf_mem[NCTX*RF_DEPTH]` 按 `rsel*RF_DEPTH+idx` 索引、`qh/qt` 扩到 2 位、`qn` 到 3 位、`qt<=qt+1`/`qh<=qh+1`。同一改动配 mux `DEPTH=4` 也试过（假设「mux 占位不够」）——**两种组合都在同一处挂死**：

```
FATAL: tests/tb_affine_bridge.sv:218: timeout qn=1 qh=1 core=6
```

挂死现场是 **`qn=1 qh=1`：只剩一个上下文（index 1）占着且永不退役**，说明它的 `head_done` 条件（`r_dl>=r_nb && rf_cnt==0 && r_rr`）有一项不成立。已核对我改后的文件**内部自洽**（`rf_mem0/1`、`ctx2`、`~qt`、`~qh`、`qn==` 均无残留，只剩注释；`rf_mem[` 两处索引一致），所以不是漏改，是**语义**问题（4 上下文下 head 的交付/退役路径，或 `words_for`/`rf_head==d_off[10:4]` 的按上下文基准）。

**下一步诊断（可直接做）**：在 tb 超时点 dump 该上下文的 `r_occ/r_aw/r_rr/r_dl/r_nb/rf_cnt/rf_win/r_wd[1..3]` 与 `d_off/d_hok/d_more`，看是哪一项卡住；重点怀疑 `r_wd`（每上下文应得的宽字数）在 4 上下文下算错、或 `rf_head` 的 word-index 比较在 qh≥2 时不匹配。**当前树内 RTL = 只有 mux 那一处已验证改动**（bridge/blit_dma 均已回退到原状，`tb_affine_bridge(PIPE_BG=1)` 复跑 PASS、`TB_MUX2_PASS`）。

## bridge NCTX=4 的挂死已定位到两处（**改动已回退，修法已知**）

用 tb 超时点 dump（`tb_affine_bridge.sv` 的 timeout 分支已改成打印四个上下文的 `r_occ/r_aw/r_rr/r_dl/r_nb/r_wd/rf_cnt/rf_win/rf_head/rf_rp/rf_wp` + `qn/qh/qt/isel/rsel/dh/d_off/d_hok/d_more/e_rvalid/s_arvalid`，这个 dump 对原始 RTL 也能用，**保留**）：

1. **`ar_scan`/`rx_scan` 返回的是窗口内偏移，我直接当绝对索引用了** —— 现场 `isel=0` 而 `qh=1`、`CTX1 aw=0`：bridge 一直重复发已退役的 CTX0 地址，新上下文的 AR 永远发不出去 ⇒ `qn` 卡在 1。**修法是 `isel = qh + ar_scan[1:0]`、`rsel = qh + rx_scan[1:0]`**（已验证：加上后上下文开始正常流动，CTX0/CTX1 相继 `dl=128 nb=128` 正常退役）。
2. 修完第 1 处后暴露第二处：**`dh` 仍是 1 位**（现场 `qh=2` 而 `dh=0`、`d_off=512` 说明它取的是 CTX0 的 `r_dl`）——`qh` 被我加宽到 2 位，但 `dh`（以及其它 `= qh` 的别名）没跟着加宽，低位截断 ⇒ 交付路径指向错误上下文；同时伴随 `CTX2 win=16 cnt=16`（RF_DEPTH 满）后停住。**修法：把所有 `= qh` 的别名（至少 `dh`，还有 `d_off`/`d_hok`/`d_more` 里用到的那些）都声明成 2 位。**

**结论**：NCTX 2→4 不是设计问题，是**两处位宽/索引的机械错误**，都已定位且修法明确；预算用尽故未完成，当前树内 bridge/blit_dma 均已回退原状，RTL 只剩 mux 那一处已验证改动（`tb_affine_bridge(PIPE_BG=1)` PASS、`TB_MUX2_PASS`）。**下一步：按上面两条改完再跑同一个 tb——判据是 `PASS: affine 50 golden frames` 且 `wide_early_wait`/`early` 非 0。**

## RTL 读通道：两个旋钮都拧过了，结论是**共享 DDR 读服务本身是墙**（本线到此收束）

已在仿真全绿并**综合烧录上板**的两处 RTL 改动（`map/interface/pnr/pgm` 全 PASS，`logs/rtl_nctx4_synth.log`；板上自检 0 错、主菜单 60.00fps、欠载/AXI 0）：

1. `axi_read_mux`：`can_load` 去掉 `&& m_ready`（原来只在从端 ready 那拍才锁存，从端一忙就永不锁存、`m_valid` 恒低、AR 到不了端口）；补 `upgrade`（防饿死）与 `pend_rel`（客户端撤销释放）。
2. `axi_bridge_128`：`NCTX 2→4`，`ctx2=qh^1` 换成 FIFO 窗口扫描 `ar_scan`/`rx_scan`，`rf_mem0/1` 合并为 `rf_mem[NCTX*RF_DEPTH]`。**两处坑**：扫描返回值是**窗口内偏移**，必须 `isel/rsel = qh + scan`（漏了会让 bridge 重发已退役 head 的地址，`qn` 卡 1）；`wire dh = qh;` 是 1 位声明，`qh` 加宽后要同步加宽（否则交付指向错误上下文）。修完 `tb_affine_bridge(PIPE_BG=1) PASS`、11 个 tb 全绿、上下文 dump 正常流转。

**上板实测两次都是逐项中性**（冻结 B@384）：

| 指标 | 原始 | +mux 修复 | +bridge NCTX=4 |
| --- | ---: | ---: | ---: |
| cpf / fps | 22.538 ms / 44.37 | 22.538 / 44.37 | **22.536 / 44.37** |
| p05 narrow_ar_wait | 39.6% | 40.0% | **40.1%** |
| p15 shared_read_gap | 34.4% | 34.6% | **34.6%** |
| p00 engine_busy | 82.6% | 83.2% | 83.3% |

**这两次零结果合起来是结论性的**：`p05` = 「引擎的 AR 有效而端口不 ready」。而 `blit_dma` 仿射路径的 `assign m_arvalid = bg_ar_active` 是**组合驱动**的（不与读 FSM 串行，AR 本来就一笔接一笔递），所以 p05 不是「引擎自己发得慢」；把 mux 的呈现策略修正、把 bridge 的上下文从 2 提到 4 之后 p05/p15 都不动，说明**瓶颈在共享 DDR 读服务（含扫描优先仲裁与 DRAM 服务率）**，客户端排队深度不是约束——这与 RDP2 轮「p15 不变」的结论一致，现在两个上位旋钮都已用实测排除。

**C 侧仍是唯一还在产出的方向**（本会话累计 cpf 24.102→22.538、fps 41.49→44.37，**+6.9%**，逐像素 0 差异）；引擎读*数量*的削减（tile/band 合成、减少背景读）会动到像素或受整板 RAM 限制，属需授权的架构级改动。**未写 Flash、未提交。**

## 真正的瓶颈：**整板逻辑资源已耗尽**（不是 RAM，也不是算法/策略）

`axi_read_mux` 的 `DEPTH 2→4`（纯 FF 状态，我以为无代价）**综合到了 pnr 就失败**：

```
ERROR : Not enough physical locations for Logic blocks : capacity=60800 usage=60987   (+187)
ERROR : Not enough physical locations for FF cells     : capacity=60800 usage=60987   (+187)
ERROR : Not enough physical locations for EFT blocks   : capacity=60059 usage=60246   (+187)
```

Ti60F225 的 XLR 只有 60800，RDP2 轮还是 46129/60800(75.87%)，此后几轮（四行块、WRP2、稀疏环、bridge NCTX=4 的 `rf_mem`）把它吃到了 60987 —— **超 187 个逻辑单元**。`DEPTH` 已回退到 2（闸门复跑 `tb_affine_bridge(PIPE_BG=1)` PASS），当前树内 RTL = mux 锁存策略修复 + bridge NCTX=4，两者都已综合烧录上板、上板实测中性。

**这条结论把整个 RTL 读通道的探索收束了**：mux 呈现策略（改好，中性）、bridge 上下文数（2→4，中性）、mux 占位深度（**装不下**）三个旋钮全部试过，`p05`(40%)/`p15`(34.6%) 不动 ⇒ 它们是**共享 DDR 读服务本身**（扫描优先仲裁 + DRAM 服务率）的占用，客户端加深队列无效——与 RDP2 轮「p15 不变」一致。

**关于把 OCR 64KiB 缩到 32KiB**：那放出的是 **M9K 块（RAM）**，而本次失败卡的是 **LUT/FF（逻辑）**，两者不是同一种资源，**缩 OCR 修不了这个失败**。缩 OCR 只在「要新增读缓冲/行块这类 RAM」时才有意义，而当前连逻辑都装不下，所以**现在做 IP 重生成没有收益**。

**要再往前走必须先腾逻辑**（各约 200~500 个单元量级），可选但都有代价、需用户拍板：
1. `perf_monitor` 32×32bit 计数器 ≈ 1024 FF；但 `p15`(index 21) 在高端，砍半会丢关键计数；缩位宽会在 1.35s 测量窗内回绕，不可行。
2. `tile` 记录器（当前运行期禁用，`tile=0`）：其控制逻辑可整体移除，但那是用户原有 BSP/RTL 特性，AGENTS 要求保留，不擅自删。
3. 其余 BSP/IP 外设（I2C/SPI 等）需经官方 IP 配置关闭——属 IP 重生成范畴。

**当前状态**：C 侧 cpf 22.538ms / fps 44.37（本会话 +6.9%，逐像素 0 差异）；RTL 两处改动已验证并在板上；DEPTH=2 与板载 bit 一致；未写 Flash、未提交。

## 砍逻辑的实测结论（用户授权后已试，未能腾出足够余量）

按「砍没用的」逐个试：

1. **`blit_queue #(.FAST_FILL(1),.TILE_BUFFER(1))` → `TILE_BUFFER(0)`**：tile 渲染路径运行期一直是禁用（报告 `tile=0`），但它的地址范围检查与私有 render-target 逻辑仍在综合。**实测只省 47 个逻辑单元**（60987→60940）——该特性的足迹主要在软件与 DDR 的 list/references，不在 LUT/FF。**已改回 1**（见下）。
2. **mux `DEPTH=2→4`**：约需 190 个单元；`DEPTH=4 + TILE_BUFFER=0` = 60940，仍超 140。
3. `DEPTH=2 + TILE_BUFFER=0` 反而报到 **61178**（比 DEPTH=4 那次还高）——这是 100% 满器件下 pnr 的拥塞/复制行为，**说明器件已无余量、综合结果在通过/失败边缘摆动**（10:48 那次同源配置能过）。

**结论**：可安全砍掉的死逻辑只有 ~47 个单元，**离读队列加深所需的 ~190 还差 ~140**；剩下的来源都超出「安全自主改动」的范围：
- `perf_monitor` 32×32bit ≈ 1024 FF —— 但 `p05`/`p15` 正是本次排查的关键计数，砍它等于自断诊断（且缩位宽会在 1.35s 测量窗内回绕，不可行）；
- 厂商 SoC 里未用的外设（I2C/SPI 等）—— **只有这一条能一次腾出几百个单元**，但它必须走官方 IP Generate + 同步启动/链接/邮箱/JTAG 地址。

**当前源码已恢复到与板载 bit 严格一致的配置**：`blit_queue #(.FAST_FILL(1),.TILE_BUFFER(1))`、`axi_read_mux DEPTH=2`、`bridge NCTX=4`、mux 锁存策略修复；`tb_affine_bridge(PIPE_BG=1)` 复跑 PASS（`/tmp/rtl/fin2.vvp`）。板上 bit = 10:48 那次 map/interface/pnr/pgm 全 PASS 的产物，未受影响（后续两次 pnr 失败都发生在 pgm 之前，没有烧录）。未写 Flash、未提交。

## 用户指示：能用 RAM 就不要堆 FF —— 大 FF 消耗点清单与执行顺序（下轮照此做）

**这是当前唯一能解开「器件满、读队列加深装不下」的正路**（RTL 读通道的客户端旋钮已全部排除，见上节）。核心思路：把**宽/深但访问率低**的大数组从 FF 改成 M9K，把 FF 让给真正的流水线逻辑。

实测到的三大 FF 消耗点（按量级）：

| 位置 | 现状 | 折算 | 改 RAM 需要 | 可否立刻做 |
| --- | --- | ---: | --- | --- |
| `axi_bridge_128.v:92` `reg [143:0] write_words[0:64]` | 65×144 FF | **≈9360 FF** | **8 个 M9K**（144bit/18bit=8 片宽；源码注释也写了「BRAM would consume eight blocks」） | ✗ 现在只剩 4 个空块 → 必须先做 IP 层腾 RAM |
| `perf_monitor.v` `reg [31:0] count[0:31]` | 32×32 FF | **≈1024 FF** | 2~3 个 M9K | ✓ **可直接做**（见下） |
| bridge `rf_mem`（NCTX=4 后） | 4×16×128bit | RAM 已是 | — | 已完成 |

**第一步（不需 IP 重生成，建议先做）：把 perf_monitor 计数改成「FF 低位 + RAM 高位」**
- 现在：每拍 `for i: if(events[i]) count[i]<=count[i]+1`（32 个 32 位计数器全并行）。
- 改法：`reg [7:0] pre[0:31]`（256 FF，低 8 位）+ `hi_ram[0:31][23:0]`（768 bit，2 个 M9K）。每拍照样并行加 `pre`；`pre` 溢出（==255）时置位一个 32 位 pending 位图，由小 FSM 串行做 RAM 读改写（每个计数器每 256 拍才溢出一次，32 个合计平均 8 拍一次，单口 RAM 两拍一次读改写绰绰有余）。APB 读回 `hi_ram[i]<<8 | pre[i]`（固件每 60 帧先停表再读，故一致）。
- 收益：**1024 FF → ~290 FF**（省 ~740），代价 2 个 M9K（当前余 4 ✓）。
- 注意：`events` 可同拍多个触发（文档已注明各计数不可相加），此改法**逐拍并行累加在 `pre` 里，精确性不变**；只有进位串行化。

**第二步：用省下的 ~740 FF 把 `axi_read_mux` 的 `DEPTH` 开到 4**（需要 ~190 单元），综合 + 上板复测判据仍是 **`p05 narrow_ar_wait` 是否从 40% 下降**（这是读队列加深唯一还没测成的实验）。

**第三步（需要 IP 层）：`write_words` 改 RAM**（省 ~9360 FF，占 8 M9K）——8 个 M9K 必须先腾出来，唯一现实来源就是**把 OCR 从 64KiB 缩到 32KiB（放出 ~32 个 M9K）**。这必须走**官方 IP Generate**，并同步修改启动初值（`ip/soc/*ramA*.bin` 四处）、链接脚本、邮箱与 JTAG 地址（`build_firmware.py --init` 刷新），不得手改厂商 netlist。做完这一步器件会有近万 FF 余量，才谈得上任何「加读缓冲/加行块」的架构级改动。

**当前状态**：源码 = 板载 bit（`TILE_BUFFER(1)`、mux `DEPTH=2`、bridge `NCTX=4`、mux 锁存策略修复；`tb_affine_bridge(PIPE_BG=1)` PASS）；未写 Flash、未提交。

## IP 重生成（OCR 64KiB→32KiB）的代价核算与我的建议：**先做 perf_monitor 改 RAM，再决定是否动 IP**

侦察结果：IP 配置在 `ip/soc/settings.json`，关键项是 **`"OCRSize": "65536"`**（还有 `ICacheSize/DCacheSize: 4096`、`APBSlave0_Size`）；生成产物在 `ip/soc/source/hardware/netlist`，生成器是 Efinity 的 IP manager（`ipm/component.pickle`），**没有现成的脚本化重生成入口**——`ip/soc/` 下无生成脚本，需走官方 IP Generate。

**代价核算（用本会话实测数据）**：缩小 OCR 放出的是 M9K，但当前片上**已用掉 ~54KB**（hot 代码 ~29KB + hot 数据/bss ~13KB + 栈 ~11.7KB），缩到 32KiB 必须把 ~22~24KB 搬回 DDR。其中：

- **搬 hot 数据（kenemies 12KB、各类计数/开关）代价高**：本会话实测「把每命令读改写的状态从 DDR 搬到片上」值 **−1.238ms**，反向搬回等于把这笔收益还回去。
- **搬 hot 代码代价低**：本会话实测把每命令都调的 `ring_slot`/`ring_commit`（356B）从 DDR 搬到片上 **σ 内零收益**（说明 I-cache 能保住热代码，DDR 代码可接受）。

**所以 OCR 缩容的正确做法是：只把 ~22KB 的「较冷热代码」搬回 DDR，片上数据一律不动**；这样对 CPU 近乎中性，却能放出 ~32 个 M9K。

**但我建议的顺序仍然是：先做不需要 IP 的第一步**——
1. `perf_monitor` 32×32bit（1024 FF）改「FF 低位 8bit(256 FF) + RAM 高位 24bit(2 个 M9K，当前余 4 ✓)」：省 ~740 FF，诊断全保留（`p05/p15` 不丢）。
2. 用这 740 FF 把 `axi_read_mux DEPTH` 开到 4（需 ~190），综合 + 上板测 `p05`。
   - **这一步才是决策点**：mux 呈现策略、bridge 上下文两个旋钮上板都是**中性**；若 DEPTH=4 也中性，说明读队列加深确实无效（与 RDP2「p15 不变」一致），**那么 OCR 缩容换 RAM/FF 就没有收益，IP 重生成不值得做**；反之若 `p05` 真降下来，才轮到第 3 步。
3. （待第 2 步确认有效后再做）IP 重生成缩 OCR + `write_words`(9360 FF, 需 8 M9K) 改 RAM；同步启动初值/链接/邮箱/JTAG。

**当前状态**：源码 = 板载 bit（`TILE_BUFFER(1)`、mux `DEPTH=2`、bridge `NCTX=4`、mux 锁存修复；`tb_affine_bridge(PIPE_BG=1)` PASS）。未写 Flash、未提交。

---

## 开机游戏中心（四合一，2026-09-19，本轮）

**目标**：把三条支线的游戏合到一套 RTL 上，做成开机大厅，选游戏玩，并修掉上一版
`game_center/` “连正常显示都做不到、大厅很差”的问题。

**决定**：RTL 不动（`main` 是超集：仿射 + VEC1 + 16 级队列 + DDR 描述符环 + 三缓冲）。
游戏 C 代码统一改到 `firmware/hw.c` 接口；游戏源码留在 `game_center/firmware/`，
由 `scripts/build_firmware.py` 与主固件编成**同一个镜像**；`firmware/main.c` 的 `main()`
变成调度器：`boot_init()` → `gc_run_hub()` → `gc_run_kit()/gc_run_shmup()/gc_run_qb()/gc_run_ecs()`
→ 回到大厅。本轮**未综合、未改引脚、未改 RTL**。

**修掉的四个根因**（详见 `game_center/README.md` 与 `game_center/docs/hardware_evaluation.md`）：
1. 旧 HAL 在 DMA 在途时用 CPU 写文字，随后到达的填充把文字全擦掉（屏幕上只剩色块）。
   现在沿用 Kit 的两遍协议：`ui_geom_begin()` 几何 → `ui_text_begin()`（CPU 字形前排空引擎，
   GPU 字形按命令顺序）→ `ui_end()`。
2. 雷霆战机 90 KiB 图集原来链在应用镜像里（`0x00800000` 之后），而 `COPY/BLEND` 的源必须在
   `0x00100000..0x004FFFFF`；每条精灵命令都被硬件判非法。现在启动时复制到 `0x003E0000`。
3. 旧版 Kit 只是 `GAME_CENTER_STANDALONE` 的 20×20 方块；现在直接跑正式 Kit 主循环。
4. 新段 `.gcram`（`0x02000000`，CPU 专用）是 NOLOAD，`boot_init()` 显式清零。

**内存布局变化**：新增 `.gcram`（`0x02000000`，`scripts/ddr_hi_probe.py` 实测可读写），
把 tile 录制缓冲（311 KiB）和新游戏状态搬出 5 MiB 仿射窗口；`link.ld` 增加断言
`__ddr_bss_end <= 0x00d00000`。应用载荷 4 643 192 B（上限 5 MiB）；OCR 64 KiB 不变，
`__bss_end=f900cef4`。

**中文**：`game_center/locale/zh_gc.json` 56 条翻译合并进 `firmware/locale/zh_CN.json`（161 条），
`python scripts/build_font.py` 重生成 `font_zh.c`（277 字，纹理 1 KiB/字在 `.ddr_bss`）。
标题用仿射硬件 3 倍放大（`draw_text_scaled`，CPU 参考与引擎同为“先采样后步进”）。

**实测**：启动自检全 0、`queue/ring/affine/triple_buffer=1`；大厅 `HUBAUDIT total=0`
（`logs/gc_boot7.log`、`logs/frames/gc_hub_final.bmp`）；雷霆战机图集 89 964 B、
`logs/frames/gc_shmup2.bmp`；`gc_qb.bmp`、`gc_ecs.bmp`、`gc_kit.bmp` 各游戏抓帧可用；
Kit 由大厅启动后 60 FPS、`underflow=0 axi=0`，Kit 主菜单按 `Q` 回大厅；
主机 `scripts/test_kit.py`（WSL、ASan/UBSan）全 PASS。**未测**：物理断电冷启动、长时间连续游玩。

**未提交/未推送**：本轮改动全部在工作树；Flash 状态见下一次记录。

## 游戏中心第二轮：真实截屏预览 + 大厅重排（2026-09-19 续）

**用户要求**：大厅的游戏画面预览要用每个游戏运行时的原图（可以自己截），并把大厅背景做好看。

**现状与根因**：上一版右侧预览是 `hub.c` 里 `art0..art3` 手绘色块；仓库里虽有
`make_previews.py`/`capture_previews.py`，但生成的 `firmware/locale/gc_previews.c` **没有进编译**
（`scripts/build_firmware.py` 的源列表里没有），而且 `game_center/assets/previews/*.bmp`
四张其实是同一张 Kit 选关画面（旧脚本按键时序错位）。

**本轮做法**
1. 重写 `game_center/scripts/capture_previews.py`：用 UART 从大厅启动每款游戏、按各自时序推进菜单、
   用 `scene=`/`god=`/`autopilot=` 遥测决定返回路径与开关状态，再抓全彩帧；Kit 用自动驾驶+无敌
   （`o`/`g`，由新加的遥测确认而不是盲按），ECS 用像素探针识别升级卡并重抓。
2. 新增**抓帧挂起握手**：主机发 `%`，固件 `gc_hold_for_capture()` 排空引擎、`present_wait()`、
   打印 `GC hold` 后空转，主机 dump 完再按任意键放行。踩坑记录：直接 JTAG 暂停 CPU 抓帧，
   引擎仍在发 AXI 事务，与调试口争 DDR 会把引擎卡死（`FAIL=00000008`，环形队列槽位等待超时，
   只能重载固件）。
3. `make_previews.py` 改为 320×180 + 每图 256 色 ARGB 调色板 + `Z_FIXED` 原始 deflate：
   四张原始 230 400 B 会直接 `region ddr overflowed by 177472 bytes`，压缩后只 23 505 B。
4. `hub.c` 加约 120 行极简 inflate（只认 stored/fixed 块），进大厅/换选择时解压到
   `0x00363000`（Kit 精灵图集与地面图集之间的 DMA 窗口空档）成 ARGB，再一条 COPY 贴出；
   `check_previews.py` 提供主机端同算法校验。
5. 大厅重排：标题与列表名改用 `draw_text_big()`（32×32 字库 2×/1×，替掉把 16×16 放大 4×
   的糊字方案）；左侧四行列表 + `F 开始`按钮，右侧 320×180 实拍 + 名称/类型/一行说明；
   背景改为随所选游戏配色的渐变 + 辉光 + 网格 + 星点。`HUBAUDIT` 仍为 0，实测大厅 60 FPS
   （12 s 内 6 次 120 帧心跳）。

**验证**（`logs/frames/gc_hub_v4.bmp`、`gc_hub_qb.bmp`，实拍见 `game_center/assets/previews/`）：
启动自检全 0、`queue/ring/affine/triple_buffer=1`、`HUBAUDIT total=0`；四款游戏逐一从大厅启动
→ 抓帧 → `Q` 返回大厅；`check_previews.py` 四张逐字节 OK；应用载荷 4 674 924 B（上限 5 MiB）。
**未测**：物理断电冷启动、长时间连续游玩。

**未提交/未推送**：本轮改动全部在工作树。

## 游戏中心第三轮：三款支线游戏换成支线原版 + RTL 窗口放宽（2026-09-19 深夜）

**用户反馈**：其他分支的游戏别人已经做好了，只要适配；大厅里除了 main 的游戏，其他跟那几条
支线完全不一样。

**核实到的真相**：雷霆战机/地牢幸存者当时已经是支线逻辑的移植（只换底层传输），但
1. **量子爆破还是上一版纯几何重写**（`game_center/firmware/game_qb.c`）；
2. 工作树**编译不过**：`.bss` 让 44 KiB hot 段溢出 320 B，`firmware/build/blit.bin` 停在
   22:33，板上跑的是**旧的重写版**；
3. 两个移植版自己写 `V(8)/V(12)` 翻页，绕过 `present()`，回大厅时 `present_wait()` 必
   `FAIL=5` 停机；
4. 我新加的 `.gcram_bss` 没被 `boot_init()` 清零，量子爆破的堆头是 DDR 垃圾值 →
   `createActor` 拿到坏指针 → `getActorPositionY(NULL)` 读地址 `0x4` → CPU 异常停机
   （邮箱 `0xdead0001`，`mcause=5`）。

**本轮改动**
1. `game_center/firmware/qb/`：支线 `qb/src`、`qb/inc` 原文件（MIT）+ `genesis.h` +
   新 `qb_hal.c`/`qb_entry.c`。2.5 MiB 关卡图 → 8 位列主序索引面（`qb_stage_z.bin`
   13 721 B，`gc_inflate` 展开到 `.gcram`）+ FB2 里 576 列 ARGB 环（`ring_column()` 按相机
   增量补列，当前帧需要的列先补齐再 `sync_cache()`，320×224 窗口 1-2 条 COPY）；精灵/字体
   图集压缩后展开到 `0x001E1000`/`0x004E1000` 两段 124 KiB 空档。旧 `game_qb.c` 删除。
   支线补丁只有 3 处（`qbGameMain()`、`isGameState()` 与菜单循环响应 `qbShouldExit()`）。
2. `game_shmup_branch.c`：改用 `present()`（游戏期间 `triple_buffer=0`，FB2 让给量子爆破），
   背景每次启动重画（FB2 也是大厅的第三帧缓冲，缓存版本会混进"正在加载"卡片）。
3. `game_ecs_branch.c`：`ecs_present()` 改调 `present()` 并用它返回的下一帧缓冲驱动三缓冲
   轮转（不再自己写邮箱），进场补 `GC play ecs` 横幅（预览脚本按它判断进场）。
4. `firmware/link.ld` + `firmware/main.c`：新增 `.gcram_bss` 输出段给移植游戏的普通 `.bss`，
   `boot_init()` 清零 `__gcram_bss_start..__gcram_end`。
5. `rtl/blit_dma.v`：DMA 目的窗口 `0x00500000 → 0x00800000`（地牢的两张地图窗口在
   `0x00600000/0x006E1000`）。已完成 map/interface/pnr/pgm 并用 `run_on_board.py` JTAG 加载；
   `tests/tb_affine_bridge.sv`、`tests/tb_tile_render.sv` 的越界探针改到新边界。
6. 预览重拍：`capture_previews.py` 的量子爆破按键时序改成支线原版流程
   （LOGO→标题按 A→飞行），雷霆战机抓到 4.6 s（三命未丢前）。

**验证**
- 四款游戏逐一从大厅启动、JTAG 实拍、按 `Q` 回大厅（串口 `GC play/exit/hub` 序列，
  `logs/uart_final_roundtrip.log`）；量子爆破 `qb_ring` 由 480 列补到 1664 列、`underflow=0`。
- 预览四张重拍（`game_center/assets/previews/*.bmp`），`make_previews.py` 31 856 B，
  `check_previews.py` 逐字节 OK；大厅抓帧 `logs/frames/gc_hub_v5.bmp`、`gc_hub_ecs.bmp`。
- 主机 `scripts/test_kit.py`（WSL，ASan/UBSan）全 PASS；RTL 18 项全 PASS。
- 应用 4 678 988 B；`__gcram_bss_start=0x02000000`、`__gcram_end=0x02112080`。

**未做**：Flash 写入（应用区/配置区都还是旧版本，断电冷启动仍是旧 bit+旧应用）；
未提交/未推送。

