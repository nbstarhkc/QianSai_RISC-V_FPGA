2026-10-25 PERF全15尺寸近60默认已板验：4..32步2、统一完整块total<=16.80ms，默认保守留25弹；slot原位回收小收益采用，非大幅提帧/严格60。最终DDR67dae0f2、五游戏PASS，未Flash/RTL/PnR/提交/push；详见STATE顶部。

2026-10-24 PERF追加根因修复：elem_step压缩在-Oz每颗调用memcpy(32)，改八字完整内联复制，固定1000/pat1反向验收16px55–58fps、14px57–59fps，非严格60。1100弹14px约57fps。有序ID结构独立试验更慢已撤。最终DDR SHA bedfe6de，未Flash/提交/push，详见STATE顶部。

2026-10-25 span正式集成已完成真实板验，千弹由off55–58降到on40–41FPS，拒默认；已恢复旧位流/应用及默认源码，Flash未写。实验在本地experiment/perf-span-board-20261025，详见docs/plan-c/SPAN-BOARD-ACCEPTANCE-20261025.md。

2026-10-25 有效span模板专用链已实现，真实千弹仿真较原direct少8.52%周期，但存在明确角度/相位视觉差异且未上板/综合，不作为默认成果。原可玩固件未变，详见docs/plan-c/PERF-SPAN-TEMPLATE-RESULTS.md。

2026-10-25 原序精灵目的驻留cache已完成真实千弹仿真：像素一致、目的字节降52.57%，但周期慢30.53%，拒绝正式集成/综合/烧写，原可玩版不变。不得把流量节省当FPS收益，详见docs/plan-c/PERF-DESTINATION-CACHE-RESULTS.md。

2026-10-25 激进PERF tile RTL已隔离实现并完成真实共享DDR仿真；像素一致、DDR流量降70%，但最快全链仍慢41%，未过性能门禁，不接正式设计、不PnR/烧写。原可玩镜像未变，详见docs/plan-c/PERF-TILE-RTL-RESULTS.md。

2026-10-24 PERF元素负载专项：空foe池保状态早退+补弹四色尺寸复用保留，固定1000/pat1反向A/B整帧约省0.55–0.62ms；16px50–52fps、14px54–55fps，未达严格60。记录流水回归已撤，Boss/HUD/背景/特效未删。DDR候选SHA68e4e04b，Flash未写、无提交/push，详见STATE顶部。

# RISC-V / FPGA 幸存者游戏

2026-10-24 显式事件睡眠与Boss端点投影共享均已验证但未兑现发行整帧收益，保持关闭，板上恢复逐字节一致正常发行；未烧Flash/未改RTL。不要把采样版收益当发行成果，详见STATE顶部。

2026-10-24 用户选路线二；等待免反向同步候选正确性对拍通过但板测回归，保持关闭，已恢复逐字节一致正常DDR发行。未烧Flash/未改RTL，无新收益；详见STATE顶部。

2026-10-23 配方化首刀归因：stage18热点程序2/7/31，31 backshot累计BML块占64%。固定操作数索引宿主三路通过，但无探针板测未兑现收益，保持默认关闭且未烧Flash；已恢复正常DDR发行版。下一刀应攻等待/运动通用状态，不继续微优化child扫描；详见STATE顶部。

2026-10-23 用户批准根本性优化路线，边界以docs/plan-c/ROOT-OPTIMIZATION.md为准（允许有限运动/装饰近似，非任意改玩法）。已补PERF pat1千弹16px55fps/14px56fps单轮扫，并修尺寸键传float到int导致无效的问题；仅DDR上板未写Flash，配方化尚未实施。

2026-10-23 发射空槽位图+一次性回调初始化、普通弹DrawSpr静态减写已实现并固化：同step402逻辑21.5→11.8ms、整帧约47→36–37ms，普通高弹仍约28–30ms，非60fps。引擎真实链随机背压证实批次空档有限，未盲改RTL。五游戏功能回归通过，并修复测试t键残留关闭双采样；详见STATE顶部。

2026-10-23 XY直提交经六轮同事件逐帧复核后采用：共同176帧均值约省1ms，峰值定位stage401→402单步logic21.5ms，无显著尾部回归；无探针反向A/B、真实提交对拍及app-only Flash独立回读通过。固化后真实关卡28.2–30.8ms，仍未达50–60fps；详见STATE顶部。

2026-10-23 boss几何实测并完成XY去重复解码切片A/B：sqrt/div约1.47ms，提交/映射为更大调用块；候选整帧观察改善约1.3–1.7ms但尾部未稳，拒默认。实验7f223cb，默认与板上已恢复2a01ab4软件，Flash未写，证据见STATE顶部。


2026-10-23整帧预算复核：真实NORMAL stage18三轮首高弹29.583–29.868ms、后高弹32.166–32.237ms；整帧loop账余差仅0.071–0.075ms。背景提交窗口不代表消费窗口，未有证据支持显著收益结构切片，本轮未改默认/未构建烧写；具体事件依赖与最小后续方向见STATE顶部。


2026-10-23正常玩法移除每步无用1024槽bench统计扫描；真实stage相对步数对齐三轮整帧约省2ms，仍未达千弹50–60fps。修正双fence时间戳后保留原栅栏；证据与固化状态见STATE顶部。

2026-10-23 op10有序记录实验已完成真实仿真/PnR/板测；当前整帧证据未达收益门禁，拒默认。实验归档9d4fe7d，默认及板上恢复684f6ff，Flash未写；详见STATE顶部。

2026-10-23 NORMAL stage18稳定运动复用：已有pad有效位在spawn/BML同步时失效，真实高弹约91%运动数学复用；三轮发行首高弹块33.849–34.463→31.609–32.236ms，仍未达50–60fps。app-only Flash独立回读一致、真实关卡冒烟通过，COM11释放；详见docs/plan-c/STATE.md顶部。


2026-10-23 NORMAL真实黄格stage18最小回收优化已固化：保持活表swap-last次序，用2KiB逆索引消除删除线性扫描；三轮logic400–700最差中位85.130→59.592ms，仍约31逻辑Hz，千弹持续未达50–60fps。app-only独立回读一致，详见docs/plan-c/STATE.md顶部。


2026-10-23：全五游戏应用与 boot 已通过零浮点门禁；官方无 FPU 的 RV32IM SoC 已完成综合、布局布线与烧写。XLR 52,095/60,800，RAM 239/256，DSP 56，core setup +0.716ns。Flash 配置和应用均独立逐字节回读一致，五游戏操作及退出重入回归全部 PASS。物理冷启动、完整视觉观感与固定场景性能 A/B 仍待验收；完整证据见 docs/plan-c/STATE.md 顶部。


逐文件职责地图见 [docs/file-index.md](docs/file-index.md)（每文件一行 FRAS 索引：F 职责 / R 连读 / A 契约 / S 约束）。

**最新（2026-10-12）：地面=v3c 小块宏观调制（wm4 整图分页已实现后回退）。**
map_world 整图当地面的分页方案工程上跑通（无平铺、SW/HW 审计 0 差异），但
CPU 合成开销在上移时卡顿，按用户要求换回 v3c。**Flash 应用分区=v3c 并已验证**
（配置分区未动）。wm4 工具链与降开销清单见 [HANDOFF](HANDOFF.md) 2026-10-12
第十一段——再做先按其四条降开销（阈值+分帧预算条带、可分离双线性等）。

**2026-09-29：渲染引擎 crop 盒 + 读在途加深（NCTX=6）。**
kit 敌人身体走硬件批喂（op9）后，体盒从全纹理盒收紧为透明包围盒（crop），
同板同固件 A/B 实测引擎忙 −4.1%/帧；桥侧窄读在途 4→6（rf 窗 16→8 行 +
两个计数器改组合派生）后，体窗 AR 等待 **−25%**、引擎忙 **−14.3%**、
采样供给等待 **−50%**、全帧引擎忙 **−12%**，绘制像素零差异。
冻结 384 敌人场景 g_sp_kit A/B **像素审计 0**、五款板测全 PASS；
综合 map/interface/pnr/pgm 全 PASS（XLR 60179/60800、core setup +0.683 ns）。
口径提醒：跨路径的窗口计数会被提交时序污染，比流量要看全帧引擎忙或同路 A/B。
细节见 [HANDOFF](HANDOFF.md) 2026-09-29 第五段。

**2026-09-21：手柄按键补全、板载按键移除、全部界面写明手柄键位。**
手柄映射：左摇杆/十字键=方向，**A=主键**（确认/开火/开始），**B 或 X=副键**
（技能/暂停/切模式），**START 或 BACK=返回/暂停**（等同键盘 Q）。
板载 KEY0-3 已从输入路径移除，只保留电脑键盘/`Play.bat` 控制器和手柄。
大厅与五款游戏都写清了对应键位（中文含 摇杆/主键/副键 等新字形）。
主机 ASan/UBSan 与五款板测回归全 PASS。手柄总线当前没有设备
（重载前累计 50 万条报告说明此前可用，之后接收器不再上拉 D+/D-），
需要现场确认接收器供电与 J28 接线。详见
[手柄输入与说明记录](game_center/docs/input-gamepad-20260921.md)。

**2026-09-20 第二段：USB 手柄已接入 + rRootage 命令环加深。**
命令环 16→64 槽后，同关 35 秒战斗帧率中位 **43→46 FPS**（范围 40..58，仍非全程 60），
ring 反压等待 4.98→3.63 ms；main/Kit 固定 384 敌人 58..59 FPS 未退步，
五款操作回归全 PASS、欠载/AXI 全零。命令环改的是 RTL，已重新综合并 JTAG 上板
（XLR 73.06%、RAM 241/256、core setup +2.201 ns；推断 RAM/FIFO 已全部换 Efinix efx_bram/EFX_RAM10 IP）。
测量方法、A/B 对照与剩余瓶颈见
[rRootage 命令环记录](game_center/docs/rrootage-ring64-20260920.md)。
FPGA 内自主 USB 全速主机（WHEELTEC 接收器，D+/D- 走 J28）已并入同一工程，
APB 页从 8'h02 改到 8'h04（8'h02 是 PER1、8'h03 是向量加速器）。
板端 `usb_pad=1`、大厅报告带 `pad`/`pst`，但当前接收器未在线
（USB 状态机停在 ATTACH 重试、D+/D- 无设备上拉、报告数 0），需要现场确认接线。
细节与许可说明见 [USB 手柄接入记录](game_center/docs/usb-gamepad-20260920.md)。
本轮已写 Flash（配置 899 585 B @0、应用 4 854 508 B @0x200000，均读回一致，
Flash 启动自检与 35 份报告全过），并已提交推送：`c53d16d` 在 `origin/main`
与 `origin/feature/game-center`。

**硬件浮点 + 32 KiB 片上 RAM 已上板（2026-09-20 前一段）。** CPU 为 RV32IMFD 100 MHz，
16 KiB 四路指令缓存。rRootage 同关持续开火 35 秒的战斗帧率中位数从 15 提升到 43 FPS，
本次范围 36..59 FPS，仍非全程 60。五款操作回归通过，欠载/AXI 全零。
原 `Play.bat` 可用；应用/配置 Flash 尚未更新。详见
[FPU 与 32 KiB OCR 验证](game_center/docs/rrootage-fpu-20260920.md)。
rRootage 的 40 关、四模式和来源见 [接入记录](game_center/docs/rrootage-integration.md)。

**2026-09-20 游戏中心接入修复：** 修复原 BAT 长按只走一帧、不能持续开火，以及三款支线
的地图/精灵裁剪、残影、缓冲切换、升级和重开问题；main 重新进入时清理输入与诊断状态。
仍双击本目录 `Play.bat`：F/空格/J 确认或持续开火，K/X 为副键（量子暂停），
1–5 在大厅快速启动。此前四款游戏均已板测持续操作、返回大厅和再次进入，欠载/AXI 为零。
源码、测试与限制见 [接入修复记录](game_center/docs/adaptation-fixes-20260920.md)。
应用/配置 Flash 尚未更新，断电后的版本与本轮 JTAG 运行版本不同。

Ti60F225 上的 Sapphire RV32IMFD 软核运行裸机 C 游戏，自定义 FPGA 引擎完成 Fill、Copy、Alpha Blend、颜色键控和缓存式旋转/缩放绘图，HDMI 输出 1280×720@60 Hz。内部画面 640×360，DDR 三帧缓冲，2 倍整数放大；始终在消隐期显示完整帧。

游戏按用户提供的 **Survivors Roguelike Kit 1.7** 移植，现已支持简体中文。当前版本实现了主菜单、角色选择与购买、选关、永久强化、战斗、升级三选一、宝箱与进化、暂停及结算。技能旋转/范围缩放、六层双向飞刃、拖尾、进化染色、均匀稳定的环绕法书、图案残影、敌人整像素起伏、受击闪光、脚底柔边阴影、减速光圈和死亡溶解已接入；部分 Shader 使用定点/低分辨率近似，详见 `docs/kit-port-status.md` 和 `docs/affine-engine.md`。

**本轮状态（2026-09-18）：** 修复渲染目标包装器阻断读流水线的问题，同固件固定384敌人场景
**44.37→51.72FPS（+16.6%）**；同时修复计数器读取、AXI地址保持和软件参考误发DMA。
修复诊断开关吞掉F确认键的问题，诊断现用 `!`，F继续用于菜单/奖励确认。
桥存储改为同步RAM并去掉禁用tile资源，综合FF33209→16203、LUT32351→19060，
布局XLR占用48.37%、RAM235/256，CPU100MHz和OCR64KiB不变。已实际JTAG下载并读回版本
`0x26091801`，Flash保留旧版本。验证、限制及板子最终状态见
[本轮审计](docs/performance-audit-20260918.md) 和 [交接](HANDOFF.md)，仍非后期全程60FPS。
后续修复了后期敌方弹幕占满共用投射物池导致主动技能停摆的问题：玩家技能保留
192槽，敌方魔法单独64槽；围攻诊断也改用真实满级永久强化。见
[投射物槽位修正](docs/projectile-slot-fix-20260918.md)。
2026-09-19 续修了敌人直通绘制的软件回退，并缓存成长阶段敌人血量/伤害与空槽游标；
host/RTL/板上验证见[续修记录](docs/enemy-render-runtime-fix-20260919.md)。

## 开机游戏中心（五合一）

开发板现在开机进入**游戏中心**：左侧五款游戏列表，右侧是选中游戏**在板上实拍的游戏画面**
（320×180，`game_center/assets/previews/*.bmp` 由脚本从板子抓取后编进固件）、名称说明与
`F 开始`按钮，按 `F` 启动。四款支线按 `Q` 回大厅；Kit 战斗中 `Q` 暂停，先从暂停菜单
结束本局回到 Kit 主菜单，再按 `Q` 回大厅。五款游戏共用一个固件镜像与同一套 RTL。

| 序号 | 游戏 | 来源 | 状态 |
| :---: | :--- | :--- | :--- |
| 01 | 幸存者 1.7 移植版 | `main` 的 Kit 1.7 | 大厅启动后 60 FPS，`underflow=0 axi=0` |
| 02 | 雷霆战机 | `game/quantum-thunder` 的 `shmup.c` | Kenney CC0 图集，颜色键控贴图，可玩 |
| 03 | 量子爆破 | `game/quantum-thunder` 的 `qb/` **原版源码** | LOGO→标题→游戏流程、1664×384 星云卷轴、追踪水雷 |
| 04 | 地牢幸存者 | `game/vampire-survivors` 的 `ecs.c` | 地牢 + 幽灵 + 飞刀 + 升级二选一，可玩 |
| 05 | rRootage | `game/rrootage` 的原版移植代码 | 40 关卡、四种模式、几何 Boss、激光和 BulletML 弹幕 |

rRootage：大厅按 `5`；WASD 选关/移动，F/空格/J 确认或持续主键，标题内 K/X 切模式，
R 重开当前关，T 回选关，Q 回大厅。画面等比例缩放到居中的 480×360。
新增混合与网格操作需要本轮重新生成的 FPGA 配置；接入和审查记录见
[rRootage 接入记录](game_center/docs/rrootage-integration.md)。

大厅与原三款移植游戏均为中文界面（`game_center/locale/zh_gc.json`，字库已扩展到 287 字）。
实现细节、修复的四个“黑屏/无文字”根因、内存布局约束和板上截图见
[`game_center/README.md`](game_center/README.md) 与
[`game_center/docs/hardware_evaluation.md`](game_center/docs/hardware_evaluation.md)。
构建仍用 `python scripts/build_firmware.py`（只编 C，不综合）；大厅每次抓帧会自检
`HUBAUDIT total=00000000`。

2026-09-19 深夜补完：量子爆破改为支线 `qb/src` 原版移植（旧的几何重写版已删除），
雷霆战机/地牢幸存者改走主固件的 `present()`（此前自己翻页，回大厅必 `FAIL=5`），
`.gcram_bss` 开局清零（量子爆破堆指针否则是垃圾值，直接 CPU 异常停机），
RTL 的 DMA 目的窗口由 5 MiB 放宽到 8 MiB 以容纳地牢的两张地图窗口（已重新综合并加载新
bit），四张大厅预览图按各游戏真实画面重拍。细节与验证见
[`game_center/README.md`](game_center/README.md)。**Flash 仍是旧版本**：要做到断电开机
直接进游戏中心，需要同步固化新应用与 FPGA 配置。

要换预览图（例如换了游戏画面），在板子运行时执行
`python game_center/scripts/capture_previews.py` 抓五张实拍，再
`python game_center/scripts/make_previews.py` 重建预览表并重新编译；
`python game_center/scripts/check_previews.py` 可在无板子的情况下校验预览表能正确解压。

## 玩游戏

1. HDMI TX 连接显示器，USB 连接电脑与开发板。
2. 在本目录双击 **`Play.bat`**，点击出现的中文控制窗口。
3. 在 HDMI 显示器上观看游戏；电脑窗口负责键盘输入。

| 按键 | 功能 |
| --- | --- |
| WASD / 方向键 | 移动、切换菜单选项 |
| F / 空格 | 确认、领取奖励 |
| Q | 暂停 / 继续；在主菜单子页面返回 |
| R | 重新开始当前角色的游戏 |
| T | 切换硬件 / 纯 CPU 渲染 |
| O | 开关测试用自动移动，默认关闭 |
| ESC | 关闭电脑控制窗口 |

战斗中 **Q 打开暂停菜单**，WASD 选择“继续游戏”或“返回主菜单”，F 确认；结束本局另有确认，并保存已获得金币。升级和宝箱界面须先确认奖励，Q 不会丢弃这一局。板载三键对应左、右、确认；战斗中第三键为暂停。诊断串口另支持 Z（背景读取/后续行采样并行对比）、J（三帧缓冲/阻塞呈现对比）、G（无敌，默认关闭）、C（burst 128/32 切换）、H（FPGA/CPU文字对比）、P（抓帧并逐像素审计，会暂停运行约 11 秒）。

初始金币 5000、默认解锁战士；刺客和法师各 500 金币，来自原作配置。购买和结算自动保存到 Flash 独立存档区。初始金币只在没有有效存档时使用。

## 当前战斗规则

根据用户反馈，在原作数据基础上追加以下规则：

- **全局敌人成长从开局起生效**：每30游戏秒，普通怪、精英、Boss及已生成/视野外敌人一起提升生命和攻击力，新敌人直接使用当前强度。令n为经过的30秒段数，生命倍率为(100+25n+5n²)/100，攻击倍率为(100+8n)/100，向上取整；已有敌人保留已受伤害量。无玩法成长封顶，HP使用64位。
- 保留原31波，12分钟后继续无尽刷怪；敌人槽满384时积累待刷数量。角色原技能、被动和永久强化上限不变。
- 技能只索敌/伤害中心位于游戏视口内的敌人，灼烧和连锁也遵守；敌人仍可从屏幕外移动进来。游戏视口为640×360源画面中x∈[0,640)、y∈[40,324)，不含上下HUD。
- Boss宝箱保留，另有100击杀保底，或45游戏秒且至少10击杀的时间保底；每35击杀额外补给。附近可破坏物开局6件，每8游戏秒补1件，可见最多6件；满经验池可合并经验为奖励腾位。
- 投射物池为玩家技能192槽、敌方魔法64槽（合计256槽）；敌方魔法没有拖尾。大型远程怪按数据表停在攻击距离附近施法，不会像近战怪一样贴身。

上一轮成长版180秒后期诊断从8分钟、96级满技能组合及512掉落开始，稳定战斗60条报告平均 **30.47 FPS**（23.38～46.75），最多360活敌人，欠载/AXI错误为0。世界绘制22.42ms（含拖尾5.71ms）、逻辑6.64ms、HUD3.70ms，重负载仍未达到60FPS。新增成长与视口规则改变了战斗负载，不能与旧随机实玩直接计算性能增益。该轮证据见`docs/history/handoff-growth-20260915.md`；当前验证见`HANDOFF.md`。

## 32 KiB RAM 如何运行大程序

```mermaid
flowchart LR
    FLASH[Flash：应用包] -->|启动器读取并检查 CRC32| DDR[DDR：程序和素材]
    PC[电脑编译 C] -->|JTAG 下载并完整读回校验| DDR
    DDR -->|启动时复制固定热点函数| OCR[32 KiB 片上 RAM]
    DDR <-->|硬件缓存未命中时取指 / 取数| CACHE[CPU 的 I-cache / D-cache]
    OCR --> CPU[Sapphire CPU]
    CACHE --> CPU
    CPU -->|有序命令队列| BLIT[FPGA 绘图引擎]
    DDR --> TEX[48 KiB 纹理缓存]
    TEX -->|旋转/缩放/着色| BLIT
    BLIT --> PACK[片上收齐像素 / 128位连续写出]
    PACK --> FB[DDR 三帧缓冲]
    FB --> LINES[八行 RGB 片上预取缓存]
    LINES --> HDMI[720p60 HDMI]
```

应用无需全部塞进片上 RAM。普通代码、只读图集、动画、中文字库和大实体数组留在 DDR；热点函数及少量状态放在 OCR。链接器为热点和 DDR 总容量分别做越界检查。CPU 的 16 KiB 四路指令缓存自动处理 DDR 取指未命中，OCR 本身是固定地址的快速存储区，不是自动换页缓存。

| 存储空间 | 地址 / 大小 | 用途 |
| --- | --- | --- |
| Flash | `0x000000` 起，2 MiB 以内 | FPGA 配置，含 1584 B OCR 启动器 |
| Flash | `0x200000` 起 | 32 B 校验头 + 独立应用镜像 |
| Flash | `0x7fe000..0x7fffff` | 两个 4 KiB 扇区的存档日志 |
| DDR | `0x00800000` 起，5 MiB | 应用加载镜像、普通代码、素材、实体状态 |
| DDR | `0x02000000` 起 | 游戏中心状态、rRootage 分配池、Kit 敌人状态 |
| OCR | `0xf9000000..0xf9000bff` | 启动器 |
| OCR | `0xf9000c00..0xf9000fff` | 启动栈 |
| OCR | `0xf9001000..0xf9001fff` | JTAG 缓存清理与重载跳板 |
| OCR | `0xf9002000..0xf9004fff`，12 KiB | 热点代码和小状态 |
| OCR | `0xf9005000..0xf9007dbf` | 应用栈，栈顶 `0xf9007dc0` |
| OCR | `0xf9007e00..0xf9007fff` | 调试邮箱 |

DDR 显示区：FB0=`0x100000`，FB1=`0x200000`，FB2=`0x400000`，每帧 `0xe1000` B，stride=2560；静态图集及必要镜像位于 `0x300000..0x38deff`，角色动画和特效直接从 DDR 应用区采样，不再逐帧复制到片上/流式缓冲。普通 Copy/Blend 访问 `[0x100000,0x500000)`；新增 op4 还可读取 `[0x800000,0xd00000)`，写入仍限于显示区。

## 改 C 后快速上板：不综合布线

本机环境变量：

```bat
setx EFINITY_HOME "E:\Efinity"
setx EFINITY_RISCV_TOOLCHAIN "E:\RISCV\toolchain\bin"
```

重新打开终端后，在工程目录的 **cmd** 执行一次环境初始化：

```bat
call "%EFINITY_HOME%\bin\setup.bat"
```

> **stream（op9 环内喂弹）工作流注意**：固件用 `python stream/scripts/build_firmware_soa.py`
> 构建（产物仍是 `firmware/build/blit.bin`）；RTL 改动用
> `stream\scripts\build_fpga_w2.cmd` 综合。**综合脚本内部会用 stock
> build_firmware.py 覆盖 blit.bin**——每次综合后必须重跑 build_firmware_soa.py
> 再 `dev.py --boot`，否则上板的是 stock 固件。测量：`scripts/rr_bench.py 15 <name>`
> + `stream/scripts/rrev_analyze.py <uart.log>`（[RREV] 引擎 14 事件归因）。
> **kit 敌人身体也走 op9**（`g_sp_kit`，游戏内按 `2` 切换做像素对拍；demo 场景 `9`）：
> raw=1 紧凑约定 w1=tint、w2=add 直通，sc/inv=1、ang=0、锚点 (w/2,h/2)；cell 表
> kit/rr 共用 0..27/31，由 `sp_cell_owner` 按归属重装。新增 sprite_batch 用户必须
> 登记 owner，并遵守 raw=1 约定（详见 `HANDOFF.md` 2026-09-28 第三段）。
> **时序红线**：sprite_batch 槽位数组必须寄存器实现（显式异步读线），bbox 与裁剪
> 分拍；改动这两处后必须看 core slack ≥ 0。

之后使用该终端执行：

```bat
rem 编译 C，下载到 DDR，完整读回校验，启动并观察
"%EFINITY_HOME%\python311\bin\python.exe" scripts\dev.py --boot --observe 25

rem 跳过编译，但仍重新下载现有 bin
"%EFINITY_HOME%\python311\bin\python.exe" scripts\dev.py --no-build --observe 25

rem 只控制/观察当前程序，不编译、不下载；抓图在发送按键和观察之后进行
"%EFINITY_HOME%\python311\bin\python.exe" scripts\dev.py --attach --observe 2 --grab --out logs\frames\current.bmp
```

当前五款应用 **4,846,900 B**，本轮编译约 11 秒，DDR 下载与完整读回约 122 秒。下载耗时随镜像大小增长。以上命令均不综合、不布线、不写 Flash。UART 为 **COM22 / 230400 / 8N1**；运行验证脚本前关闭键盘窗口，避免串口被占用。

构建产物：`firmware/build/blit.elf`、`blit.bin`、`app.flash.bin`、`boot.bin`、`reload.bin` 和 `layout.json`。应用最大 5 MiB，超过后需重新规划容量；当前并非无限分页方案。

## 固化 Flash

本次更换了 CPU/FPU、OCR 布局及启动器 ABI，首次固化需要同时更新配置分区
（`--configuration`），之后只改 C 才能单独更新应用。本轮尚未进行固化。

确认 DDR 运行正常后，在已初始化的 cmd 中执行：

```bat
rem 只更新应用分区，备份、写入、完整读回，再捕获 Flash 启动日志
"%EFINITY_HOME%\python311\bin\python.exe" scripts\verify_flash_boot.py --unchanged-status-guard

rem 仅在 FPGA 硬件 / OCR 启动器也改变时，连同配置分区一起更新
"%EFINITY_HOME%\python311\bin\python.exe" scripts\verify_flash_boot.py --configuration --unchanged-status-guard
```

板上 Flash 实测为 Winbond 8 MiB，JEDEC **EF6017**。通过 Efinity 的 JTAG-to-SPI Bridge 写入，不能使用未接线的 FTDI 直连 SPI 模式。脚本按分区备份、写后独立读回，再 JTAG 恢复游戏配置；不会覆盖末尾存档区。

若厂商工具在“Unlock all sectors”处报告 `Command timeout`，可加 `--unchanged-status-guard`。本板曾在SR1/SR2均0、已经无写保护时出现重复状态写超时；该选项复核状态后跳过重复写入，仍执行镜像擦写与完整校验，不修改Efinity安装文件。脚本同时检查工具输出，避免“打印ERROR却返回退出码0”被误判成功；失败启动日志也会保存。`--jtag-clock 3000000`可用于降低JTAG速率，但本次单独降速未解决状态写超时。

Flash现有版本（2026-09-15 15:23验证；早于本轮宝石/队列优化）：配置918,672B写于0，应用4,502,532B（含头4,502,564B，CRC32=606545785）写于0x200000；两分区均备份、写入并独立读回一致，末尾8KiB存档未写。`logs/flash_20260915_151822/`、`logs/orbit2_scan4_flash_boot_uart.log`、`logs/orbit2_scan4_flash_result.json`：Flash→DDR→OCR、CRC、8项自检、10组完整报告通过，欠载/AXI均0。中文主菜单scene0/frame0/rx0、60FPS，BUF3/GPU文字/四组绘图行块/四行扫描启用，诊断关闭，COM22已释放。存档金币20157、解锁7（3角色）；boot1584B未改。使用`--unchanged-status-guard`，SHA256见`logs/orbit2_verified_images.json`，独立读回SHA见`logs/orbit2_scan4_flash_readback.json`。物理断电冷启动未测。

**验证边界**：恢复 FPGA 配置后，由 OCR 启动器读取 Flash 应用并运行可以自动检查；物理断电再上电仍需实测。板上 CRESET 没接 FTDI，软件无法代替按键或断电。

## 只有改硬件才编译 FPGA

双击 `scripts\open_project.cmd` 打开 `riscv_hdmi.xml`。当前官方 IP 为 **32768 字节 OCR**、
硬件 F/D 浮点、16 KiB 四路指令缓存；重新生成时需同步 BSP、调试配置和启动初始化文件。

```bat
scripts\build_fpga.cmd
```

此命令更新启动器 RAM 初值并执行 map/interface/pnr/pgm，**只生成 bitstream，不下载 FPGA**。
实际下载另运行 `python scripts\run_on_board.py --seconds 12 --expected-revision 0x26091801`，随后用
`dev.py --boot` 下载当前应用。改应用 C、翻译或素材时仅使用 `dev.py`。若重新 Generate IP
覆盖了 RAM 初始化文件，再运行 `scripts\build_firmware.cmd --init`，然后编译硬件。

现有硬件包含 16 项有序绘图命令队列、48 KiB 纹理缓存、逆矩阵采样和 RGBA 乘色/RGB 加亮流水线、32→128 位 AXI 桥及扫描输出优先仲裁。实测 SoC 的 128 位 DDR 主口不支持 4 字节窄传输，因此宽度桥必须保留。720p 下默认 burst cap=128；1080p 的旧结论不能套用。

## 素材、汉化和验证

- `scripts/export_kit.py`：从原 ZIP 的 GUID / sprite rect / YAML 导出 9 技能、14 属性、28 敌人、31 刷怪组、3 角色和永久强化表。
- `scripts/bake_kit_player.py`：烘焙三角色 Idle / Run 骨骼动画，各动作 8 帧。需要 Pillow、PyYAML、psd-tools。
- `firmware/locale/zh_CN.json`：105 条简体中文翻译。修改后运行 `python scripts/build_font.py` 再编译 C；需 Pillow。
- 字库为文泉驿微米黑 16×16，只打包实际使用的 218 字、6976 B 位图，留在 DDR。许可证在 `art/fonts/`。
- 原作 MIT 声明与素材追溯：`art/kit/LICENSE`、`art/kit/manifest.json`。旧 Demo 素材不参与本版本渲染。
- 特效导出：`scripts/export_kit_effects.py`（需要 Pillow、PyYAML、numpy），柔边阴影烘焙在 `scripts/kit_shadows.py`；新增素材/参数清单在 `art/kit/effects/manifest.json`。
- 主机回归：`python3 scripts/test_kit.py`（ASan/UBSan）及 `tests/test_memory_image.py`。板测工具：`scripts/verify_kit_board.py`（测试无敌/自动移动，`--require-endless` 验证无尽衔接，`--late-game` 运行后期压力场景）、`scripts/verify_flash_boot.py`。

当前默认 RTL 回归17项，包含 mux、桥、队列、仿射黄金帧、PER1、包装器多在途和完整720p集成检查；
另测长延迟、扫描竞争、反压及错误恢复。修正后的历史桥/集成测试在原始和新版RTL均通过。
B/L/I与九技能12张板图通过32位像素审计；主机ASan/UBSan覆盖渲染、视觉、游戏规则及实际UART输入分发。
180秒N后期测试无欠载/AXI错误/追赶限幅，连续战斗绘制28.79FPS、逻辑59.99Hz。

当前功能差异见 `docs/kit-port-status.md`；实机性能、Flash最终状态和验证边界见 `HANDOFF.md`。历史地址/镜像记录在 `docs/history/`，不要与当前构建混用。

最新硬件 map/interface/pnr/pgm 全PASS，RAM **235/256**、LUT **19,060**、FF **16,203**，
布局XLR **29,408/60,800（48.37%）**；最小setup **+0.460ns**、hold **+0.026ns**，
CPU100MHz setup **+2.029ns**。桥读写缓冲用同步RAM，CPU OCR保持64KiB。

## 云端与已验证镜像

上一轮源码59a688c已同步到私有仓库 `nbstarhkc/QianSai_RISC-V_FPGA` 的 `main`；当前BUF3、DDR/行缓冲优化及游戏改动仍在本地。上一轮 AFF1 预编译镜像与验证记录见 [v2026.09.14-affine](https://github.com/nbstarhkc/QianSai_RISC-V_FPGA/releases/tag/v2026.09.14-affine)。下载发布附件，按包内说明将 `outflow/` 与 `firmware/build/` 放回同版本源码目录，即可使用现有下载/Flash工具，无需重新综合。压缩包附 SHA256 清单、完整色深阴影截图、九技能审计、性能与 Flash 启动记录；不包含个人存档或旧Flash备份。

## DDR 与 FPGA 性能优化

**mux 池深实验支路（2026-10-01，最新）**：`axi_read_mux` 的在途池（DEPTH=4，引擎/扫描/命令环三家共享）改为运行时可调（APB `0xF81002F0`，0=默认 4、上限 8），并新增池满事件 PER1 ev14/ev15。板测（冻结 B@384）depth 4→6→8 引擎周期逐拍零差异（979K cycles/帧，±0.04%）、池满拒绝仅 ~8 拍/帧、下游口零拒绝——**读回程是 DDR 读通道的物理串行墙，NCTX=8 取消**。mini 支路直测回程延迟：冷读（行 miss）353 拍=3.53μs、热读（行 hit）39 拍=0.39μs、写 B≈0（posting），d4/d8 恒等（HANDOFF 第八段）。最终口径（固件 60 帧停表快照）：池满拍占空 0.69% 四档一致（kit）/0.705%（rr 弹幕，4/8 两档相同）、池满拒绝 8.4μs/帧（rwait 的 0.37%）、下游口零拒绝；系统总在途需求上限 a6+b1+c1=8 恰为 DEPTH_MAX，需求端已到顶。探针保留为常备诊断（`stream/tb/tb_mux_depth.sv`/`tb_mux_depth_ext.sv` + `scripts/exp_muxdepth.py`，`_crop_audit.py` 支持 `--depth`），数据见 `logs/exp_muxdepth/`，完整链路见 `HANDOFF.md` 第七段。本轮综合 core setup +0.657 ns、XLR 60661/60800（+109），未写 Flash。

固定384敌人场景测出：主要耗时来自短小背景读请求的延迟，以及32位像素逐拍供给DDR时的空拍。新增硬件计数器 `PER1`（APB `0xf8100200`）可以分别查看采样、读写等待、请求数量和外部DMA/HDMI流量；它不包含CPU内部DDR访问，不能直接代表整条DDR总线利用率。

FPGA现在会并行执行背景预读和纹理采样，将完整像素突发先收进片上缓冲，再连续128位写DDR。纯色填充直接一拍生成四像素。HDMI使用四行片上缓存并提前三源行预取，每帧360行、每行5个512B请求；中文/数字也由FPGA绘制，CPU保留软件参考。

上一轮 DDR 优化固件（4,431,856 B）同一固件分步验证，固定384敌人由25.798→33.520FPS，**+29.93%**，引擎耗时减少**37.26%**。加入GPU文字后的最终固件/硬件实测 **33.028FPS**，相对本轮基线约 **+28.02%**，完整帧审计0差异；不同固件的百分比不能相加。详细分步数据与事件含义见 `docs/ddr-profile.md`，180秒正常战斗最大384敌人，高人口53条报告平均 **52.58FPS**、范围39.13～60FPS，欠载/AXI均0；详细结果见 `docs/history/handoff-ddr-20260915.md`。没有保证全程60FPS，也没有减少敌人、波次或透明效果。

用户实玩后期另测（2026-09-15）：96级、512地面掉落、约80～100投射物，13条稳定报告平均 **42.28FPS**，范围39.13～48，欠载/AXI均0。世界绘制16.62ms（含拖尾5.94ms）、逻辑4.49ms、HUD2.49ms，说明后期多技能仍有明显开销；不能用前述180秒测试代表全程。原始数据与抓图见`docs/history/handoff-ddr-20260915.md`的用户实玩状态。

CPU OCR依旧64KiB，热点/状态余量以当前layout/map及HANDOFF为准。最终帧仍在DDR；约900KiB的完整ARGB帧装不进片上RAM。片上完成采样/着色/混色与突发整理，减少等待DDR的时间；C/素材改动仍可直接下载DDR，不跑综合布线。

第三个DDR帧缓冲继续保留，最多一个完整帧排队、仅在消隐期切换，所有DMA仍等待真实DDR写回应。协议和数字链路证据见 `docs/triple-buffer.md`。未复现未完成帧被提交；另外已定位切场景时偶发的读行超时，扫描缓存改为四行并对读行请求排队。板图审计和数字流测试不能替代显示器动态实拍。

“旋转火球”已改称“放射火球”，仍向外发射，方向按实际数量均分整圆。“环绕法书”现在持续维持同一组、按数量均分角度，重放更新数据；避免旧圈与新圈相位不同而出现数量和夹角交替。拖尾为真实技能图案的缩小残影，跟随实际尺寸/历史朝向并透明渐隐，最长0.2秒、最多三张，画在实体下面。背景为预先合成的草地纹理、土斑、石子和花簇，运行时由FPGA整块复制。

雷击按实际非透明区域分段提交，保留完整采样/混色效果；FPGA使用四组前景/背景行块，让读取和采样能提前准备后面的行，与前面的混色及写入并行。详见`docs/render-pipeline.md`；L固定雷击、E切换雷击分段，Y切换四/两组行块。最终实测和Flash状态以`HANDOFF.md`为准。


上一轮四行扫描版实测：相同256敌人＋12雷击场景，精确分段从34.55提升到38.69FPS（约12%）；单独增加绘图行块的FPS收益约0.4%～0.7%。HDMI四行预取解决了本轮复现的短时取行超时，20次场景切换和180秒后期测试欠载/AXI均0。后期诊断平均31.73FPS（26.47～46.15），仍未全程60FPS。九技能和雷击完整像素审计0差异，详细证据和边界见HANDOFF。

## 上一轮：宝石缓存与队列压缩（2026-09-15）

XP 宝石改用现有纹理缓存和二值 alpha 免背景读，直接生成整数平移矩阵；I 固定 256 敌人＋512 宝石，K 切换缓存，默认开启。最终硬件同帧开关 27.6923→34.2857 FPS（+23.8095%）；1248 个实际渲染器全帧主机对比和板图审计通过。

16 项命令队列改为 512×32 位同步 RAM，快照 20 字后逐字写入，连续提交遵守 APB PREADY，顶层已接通；完成仍等待全部命令和真实 DDR B。队列 RAM32→2，整板 RAM255→225 / 256，LUT25867、FF25167、DSP23；map/interface/pnr/pgm 全 PASS，最小 setup +0.292ns / hold +0.026ns，core_clk setup +2.292ns。B/L/I 三种同固件新旧硬件 FPS 变化均不到 0.05%。

新硬件 20 次场景切换（45 报告）和 180 秒 N 压力测试通过，完整 B/L/I 板图审计为零，欠载/AXI 为零。N 有72条连续战斗报告，30.4333 FPS（26.2774～46.7532）、最多278敌人/512掉落；世界22.381ms、逻辑6.524ms、HUD3.881ms，动态负载不能与旧 N 算严格 A/B，仍非全程60FPS。

应用 4,503,272 B、CRC32=3198529626，hot_end=f9008988、bss_end=f900c8e0、ddr_bss_end=00c9adc0，热点/状态余1824B，OCR仍64KiB。该轮完成时 JTAG/DDR 运行上述两项优化后的版本，主菜单60FPS、COM22释放；该轮未写Flash，掉电后仍启动15:23旧版本。当前版本与运行状态以最新节及HANDOFF为准。未提交/推送。分步证据 `docs/performance-steps.md`、`logs/perf_step2_result.json`；镜像哈希 `logs/perf_step2_images.json`，可回退验证包 `logs/perf_step2_verified.tar.gz`。

## DDR 行流水线与逻辑解耦（2026-09-15 最新）

在宝石缓存/紧凑队列基础上，新增独立的仿射采样器与背景读行调度，复用四组行块；0xa0=BGP1、flags[10] 串行对照，Z 切换，`bg_pipe` 报告。正常默认开启，旧硬件能力探测后保持兼容。单个AXI读突发仍有序排空，所有绘制完成仍等真实 B，不跨命令缓存可变背景。

逻辑使用 CLINT 的60Hz固定时间步，每次绘制前推进0..8步，保留余数；开始/恢复/重开重建基准，暂停/升级/宝箱不追赶游戏时间，字符方向脉冲只消耗一次。`logic_ticks` 与 `logic_clamps` 分别记录调用和133ms追赶窗口限幅；持续极慢绘制仍有此上限。最终新硬件/新固件180秒N验证通过：83报告，28个相邻RUN区间绘制23.10FPS时逻辑59.97Hz，全部报告限幅0、欠载/AXI0；最多334敌人/512掉落/106投射物。每绘制帧逻辑16.53ms、世界22.95ms、HUD3.74ms；现在每绘制帧执行多个逻辑步，动态N不能与旧版一步一帧记录直接算A/B。固定 B/L/I 的冻结规则保留。

同板同固件Z对照：B 33.2717→34.6471FPS（+4.1338%），L 37.5000→38.7097（+3.2258%），I 32.7571→33.6449（+2.7103%）。12张B/L/I/九技能完整ARGB审计均0。主机与RTL长读延迟、共享仲裁、反压、错误排空/恢复验证通过。计数重叠不能相加，读请求仍短小，仍非全程60FPS。

最终硬件RAM225/256、LUT26495、FF25204，最小setup+0.286ns/hold+0.026ns，core_clk100MHz setup+2.186ns，map/interface/pnr/pgm全PASS。应用4503960B、CRC32=3180441557；hot_end=f9008a28、bss_end=f900c988、ddr_bss_end=00c9b080，OCR热点/状态余1656B，仍64KiB；纹理小槽已恢复8个。镜像/读回哈希 `logs/latency_images.json`、`logs/latency_readback.json`；细节 `docs/ddr-latency-realtime.md`。新硬件及新固件已经JTAG/DDR上板；首次组合测试串口中断，独立重测完整180秒通过，采用logs/latency_final_N_retry_*结果。已恢复正常主菜单60FPS，8项自检/14报告通过，scene0/frame0/rx0、限幅/欠载/AXI0，COM22释放。最终状态以HANDOFF为准。本轮未写Flash，掉电仍启动15:23旧版本；未提交/推送。

### 两在途读流水线 RDP2（2026-09-16）

读通道由「单在途突发」改为最多两笔在途：`axi_read_mux DEPTH=2`、`axi_bridge_128 NCTX=2`（第二占用槽用 `ctx2=qh^1`）、`blit_dma` 仿射背景读 2 槽 FIFO，cfg_flags bit11=2048 正向门控，能力寄存器 0xa8='RDP2'，`-` 键同板 A/B。能力寄存器地址必须 4 字节对齐——本轮挂死即因误用非对齐 0xa5 触发 APB SLVERROR 使 CPU 总线级卡死，改 0xa8 后恢复（详见 HANDOFF）。同板 A/B：B@384 敌人 35→36FPS（+2.9%）、I@256 无差异；`p0a producer_buffer_wait` 降约 22% 但 `p15 shared_read_gap` 不变，说明物理共享 DDR 通道串行饱和、收益只来自引擎内部填充，场景相关且不相加。120 秒持续 B 欠载/AXI/限幅全 0；B、I 暂停态 ON/OFF 32 位帧逐字节 0 差异，仿真 50 黄金帧零差异。Memory 252/256、XLR 75.87%、最差 setup +0.338ns，CPU 仍 100MHz。未写 Flash、未提交；L 与九技能完整 12 板矩阵未跑，详见 `HANDOFF.md`。

### 世界渲染去除中途 fence（noMidFence，2026-09-16，纯固件）

`draw_world` 地形后、实体后原本各有一次 `blit_fence()` 强制排空 16 项有序命令队列；队列严格串行保序（仅 Q_IDLE 才 pop 下一条），跨命令 WAR 由命令顺序天然保证，中途 fence 非必需。新增非阻塞 `blit_sample()`（只结算引擎周期账、不排空），全局 `no_midfence=1` 默认开，`.` 键同板切换、报告 `noMidFence=`。同板三段 A/B（RDP2 ON、B@384，`logs/ab_mf3.log`）：FPS 中位 36.03→**37.00**、cpf 27.08→26.49ms、world 24.98→24.39、cpu 9.07→8.47，p00/p05/p15/p03/p0a 等硬件计数全部不变（纯 CPU 调度收益，硬件命令序列与 DDR 访问不变）。暂停态抓帧世界区 y≥44 共 230,400 像素逐像素 0 差异，仅 HUD 帧率数字字形 15 像素（36/37 读数）。切换键勿用 `,`（被 dev.py `--keys` 逗号分隔吞掉），且 `--keys` 只在 `--observe` 窗口发送。alpha 阈值化对 demo B 的 kit 32×32/48×48 敌人无效（每行真半透明），零差异+立即模式+不做 tile 下背景读/写请求数是几何硬下限、p15 短读往返延迟为物理墙；破墙只剩硬件 tile/band 合成（RAM 紧张、需授权）或有损减读（不建议）。详见 `HANDOFF.md`、`docs/ddr-profile.md`。未写 Flash、未提交。

### 命令提交热路径搬到片上 + 几何缓存命中路径（2026-09-17 深夜，纯固件）

ring 每 16 条命令发布尾指针前必须 `sync_cache()`，而本核只译出**整 cache** 冲刷的 `0x500f`——所以任何**每条命令都读改写**的状态放在 `.ddr_bss`，都会每轮被写回 DDR、失效后又重取。本轮把 `r_submitted/r_reclaimed/r_cleaned/r_base/blit_cmds/make_ticks/submit_ticks` 搬到片上 `.bss`；并让 `visual_identity` 把 `cx/cy/offset` 一并存进 `VidGeom`、把 `kit_visual_sprites` 的读取＋校验整体挪进未命中分支（命中只碰 vidcache 一行）。同板同固件冻结 B@384（各 8 稳态块平均）：cpf 24.102→**22.703 ms（−5.8%）**、fps 41.49→**44.05（+6.2%）**，其中搬片上＋命中不回读 **−1.238 ms**（wshad −0.593、wbody −0.648）、每命令计时探针 −0.161 ms。**WORLD 与跨版本逐像素 0 差异**（`logs/audit/ocr_*.bgra`，世界区 230,400 像素），host 世界渲染回归的 commands/pixels 计数逐项不变。per-command 计时探针现由 `prof_cmd`（`~` 键）控制，**默认 0，故 `wmake`/`wsub` 默认报 0**，要这两项先按一次 `~`。详见 `HANDOFF.md`、`docs/ddr-profile.md`。未写 Flash、未提交。

### 排序键缓存（sort_kc，2026-09-17 晚，纯固件）

世界实体排序的两趟 9 位基数排序原先每趟都用 `entity_y()` 重取深度（每元素每帧 4 次大跨步读，敌人落在 OCR、死亡落在 DDR，分发阶段 id 已乱序故命中率极差）。改为在剔除阶段把 18 位键算一次、随 id 用乒乓数组搬过两趟，另去掉剔除循环里对全局 `keys[n]` 的「写后回读」。`]` 键同板切换、报告 `skc=`。同板同固件冻结 demo B@384（各 8 稳态块平均，`logs/ab3_skc_{off,on}.log`）：wsort 2.017→**1.515 ms（−24.9%）**、cpf 24.539→**24.102 ms**、fps 40.75→**41.49（+1.8%）**；wshad/wbody/wmake/wsub/wproj 逐项不变，纯 CPU 收益。暂停冻结态抓帧 **WORLD 0 差异**（`logs/audit/skc3_on2.bgra` vs `skc3_off.bgra`；同态连续两帧 total 0 作对照），仅 HUD 帧率数字字形 25 像素（读数 41/40）。**开关 A/B 必须先读报告里的 `skc=` 再分段采样**——曾出现杂散 UART RX 字节命中 `]` 分支，使开机默认态被翻转。同轮还修掉 `render.c`/`affine.c` 两处**负数左移 UB**，并恢复了自 noMidFence 轮起链不上的主机 `test_world_render`（此前它失败会中断整轮 `test_kit.py`）；WSL 下 `scripts/test_kit.py` ASan+UBSan 严格模式已 EXIT=0 全过。另记录两条被否的路：黑色阴影提前提交填排序空隙**不逐位等价**（`pixel_operator.v` 用无舍入的嵌套 `floor(n/255)`，不同 alpha 叠加次序可差 ±1）；`draw_hud` 并不存在可删的「重复 CPU 文字 pass」（`draw_text` 需 `ui_text=1`，pass1 只画 DMA 几何、pass2 只画文字）。详见 `HANDOFF.md`、`docs/ddr-profile.md`。未写 Flash、未提交。

