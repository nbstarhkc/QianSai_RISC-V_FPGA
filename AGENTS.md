2026-10-25 PERF全15尺寸近60默认已板验：4..32步2、统一完整块total<=16.80ms，默认保守留25弹；slot原位回收小收益采用，非大幅提帧/严格60。最终DDR67dae0f2、五游戏PASS，未Flash/RTL/PnR/提交/push；详见STATE顶部。

2026-10-24 PERF追加根因修复：elem_step压缩在-Oz每颗调用memcpy(32)，改八字完整内联复制，固定1000/pat1反向验收16px55–58fps、14px57–59fps，非严格60。1100弹14px约57fps。有序ID结构独立试验更慢已撤。最终DDR SHA bedfe6de，未Flash/提交/push，详见STATE顶部。

2026-10-25 span正式集成已完成真实板验，千弹由off55–58降到on40–41FPS，拒默认；已恢复旧位流/应用及默认源码，Flash未写。实验在本地experiment/perf-span-board-20261025，详见docs/plan-c/SPAN-BOARD-ACCEPTANCE-20261025.md。

2026-10-25 有效span模板专用链已实现，真实千弹仿真较原direct少8.52%周期，但存在明确角度/相位视觉差异且未上板/综合，不作为默认成果。原可玩固件未变，详见docs/plan-c/PERF-SPAN-TEMPLATE-RESULTS.md。

2026-10-25 原序精灵目的驻留cache已完成真实千弹仿真：像素一致、目的字节降52.57%，但周期慢30.53%，拒绝正式集成/综合/烧写，原可玩版不变。不得把流量节省当FPS收益，详见docs/plan-c/PERF-DESTINATION-CACHE-RESULTS.md。

2026-10-25 激进PERF tile RTL已隔离实现并完成真实共享DDR仿真；像素一致、DDR流量降70%，但最快全链仍慢41%，未过性能门禁，不接正式设计、不PnR/烧写。原可玩镜像未变，详见docs/plan-c/PERF-TILE-RTL-RESULTS.md。

2026-10-24 PERF元素负载专项：空foe池保状态早退+补弹四色尺寸复用保留，固定1000/pat1反向A/B整帧约省0.55–0.62ms；16px50–52fps、14px54–55fps，未达严格60。记录流水回归已撤，Boss/HUD/背景/特效未删。DDR候选SHA68e4e04b，Flash未写、无提交/push，详见STATE顶部。

# riscv_hdmi：操作约定与当前状态

2026-11-03 main 收尾（已 Flash 固化）：Survivor/Kit 金币-only 升级自动结算、金币-only 宝箱自动领取、Flash 深掉电唤醒和 SPI RX 清理已合入 main；严格门禁中 `gc_common` 的 X/B 独立映射断言已修，rRootage 极值投影/负坐标移位改为无 UB 且保持原 32 位回绕语义（`desc_hash=6104118a34d7b046` 不变）。五款游戏实板启动、移动/开火、暂停、退出和重入全部 PASS，rRootage 五模式 PASS，全程 underflow/AXI=0。Flash 配置 998,118 B @0、应用 4,940,284 B（含 32 B 头，payload 4,940,252 B）@0x200000 均独立读回一致；Flash→DDR CRC、8 项自检、36 份大厅报告通过，`save_load=1`。应用 CRC32 `0xc60ae0cd`、SHA-256 `1bab77e2697f1dfad51383633bc071fc865827e42c4e2b3e08b823949b2626ff`。沿用无 FPU 720p 位流 SHA-256 `e0a4552a06071bd937f72718445aee7c8e56b97c84806b9c1afe5a315f4b299f`。未改 RTL；物理断电/按键冷启动仍需现场验证。存档末 8 KiB 未写。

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


2026-10-23 无FPU阶段完成：官方 RV32IM SoC 已接入，map/interface/pnr/pgm 全 PASS，XLR 52,095/60,800、RAM 239/256、DSP 56，core setup +0.716ns。配置与应用已烧写且独立逐字节回读一致（logs/flash_20261023_024330）；COM11 五游戏移动/操作/退出重入全部 PASS（logs/rv32im_games_retry_20261023.json），测试已覆盖 rRootage 五模式。应用+boot 零浮点门禁通过，应用4,950,180 B。物理冷启动、完整视觉观感及固定场景性能A/B尚未验收；证据与哈希见 docs/plan-c/STATE.md 顶部。


更新：2026-10-21 main 合入 bench demo 并通过板上全矩阵：`firmware/bench.c` 可从大厅键盘 `6` 或 START×3 进入；扫描后按 `m` 跑 4 块数 × 5 尺寸 × 固定/随机 = **40 格**。main 仍是 **64 槽环 + 32 位引擎**，bench 的 256 槽/64 位 w2 引擎和 `blit_fill_list` 未合（64 槽下批量会等满环，已改回逐条提交）。main 位流 `8f6af478…`（XLR 48,462/60,800、mem 238/256、core setup +0.079 ns），应用 4,950,156 B；40 格全部 `chk=0`/underflow 0。数据见 `docs/bench-main-20261021.md`、`logs/main_demo_matrix.json`。main 同时含 2026-10-21 审计修复（手柄断链清轴、无 VALID 不排震动、lightning spans、测试台/测试修复）。未写 Flash。

更新：2026-10-20 从 bench 支线合并三项非 demo 优化（**bench demo 未合**）：① `ring_emit_blit` 的 op1..3 只写前 11 个描述符字（11..19 是 affine-only），240 条提交 −7.1%；② `ring_flush_all` 等 `B(0x64)` 完成计数（队列空闲≠完成；修前启动 92/60 帧、战斗 4/1380 帧早返回，修后 0，性能不变）；③ `kit_live_count` 改为在 `draw_world` 的剔除/渲染循环里缓存可见计数（敌人 ±48/弹 ±32/掉落 ±24），`hud_live` 0.55/1.08→0.00 ms，`lvchk` 每 phase 用旧全扫描校验。未合：`bench.c`/bench 入口、mode 7、随机矩形/`&` 地面键、HUD 计时、直方图（这些留在 `bench/system-bench`）。main 未综合、未上板、未写 Flash。

更新：2026-10-19 板上完成：位流 `c0764136…`（XLR 60,721/60,800、core setup +0.698 ns）+ SoA 应用 `df4f0983…`（4,915,252 B）；五款回归全 PASS、Flash 应用+配置逐字节回读一致且 Flash 启动 PASS（8 项自检 0、35 报告、欠载/AXI 0）。风暴 bench `nf_p50=983` 时 `RRL total≈38.4 ms`（bullet 13.4/foe 12.5/engine 14.7/boss 8.3/ringwait 4.2）；手柄接收器本轮不在线（`pst=00100000`）。物理断电冷启动未测。
更新：2026-10-19（云端 main 修红：`0e8522c` 的探针变量只在 SoA 树定义，stock/`build_fpga_w2.cmd` 与 host `test_rrootage` 链接失败；已把定义移入 `rr_port.c`、补 `RR_HOST_TEST` 的 `gc_rumble` 桩、同步 USB 测试台/主 XML/`start.S` 清零分支。四道门全绿：stock 4,910,332 B、`test_usb` 5/5、`test_game_center` 5 项、`test_rrootage` 160 组合 PASS。**金标准改为 `desc_hash=45eadcdb4d5e9db3 ops=461995446`**（源自 `c078729` 输入/演示模式，非渲染回归）。未综合、未上板）。
2026-10-18（云端审查：`origin/main` 最新 `c078729` 的 `3a3364a`+`c078729` 两个提交已复核，结论与三个高优先级问题——左摇杆半量程/SoA 密集表未复位/震动 out_busy 卡死——见 `docs/cloud-review-20261018.md`；只记录、未改源码、未上板复测）。
2026-10-13（第十五段：全局测绘补齐——阴影+掉落段=引擎 39~43%（其内 bg 读 48%≈全引擎 20%，#1 优化靶）；rRootage 风暴最差帧 foe VM 67%/引擎 21%（引擎优化场景=kit）；五款回归全 PASS；DDR 行混合=稀疏 353/连续 39 拍括号；exp bit 复位逻辑与游戏顶层相同（PLL 锁线疑，等重编）；见 HANDOFF 第十五段。第十四段：**合并读改造**——burst_cap 三档 A/B（128 已最优）+ v3d 地面 tile 分组装载（纹理缓存 1 大槽 16 tile 轮踢 → 分组后每 tile 一载），引擎忙 **-14.9%**（1,038K→883K）、阴影窗纹理装载 -80%；SW/HW 审计 0 差异；Flash 已重烧。合并读余量=阴影 bg 读 48%+阴影纹理抖动 10%；见 HANDOFF 第十四段。第十三段：**CPU 微延迟谱+QMTH 板上时序补齐**——cache 命中 14 拍/APB 25/OCR 31/DDR 首触 71/QMTH 乘 39 除 187/kvec 78（游戏 bit 实测，100MHz 拍）；exp_fw 四处修复（栈 0xF900F000 越 32KB OCR、UART/CLINT 基址、OCR sweep 越界）；**JTAG 装载用 resume <addr>（reg pc+裸 resume 不重定向）、OCR 装载前先跑 reload 跳板清 I-cache**；见 HANDOFF 第十三段。第十二段：素材朝向/黑剪影修复——镜像 Assassin 16 帧+RockMonster+Crow（朝右基准），13 个黑剪影怪 gamma 提亮（填充平色 2~25→中位 58，备份 art/kit_fix_backup_20261012），Flash 应用分区已重烧验证；见 HANDOFF 第十二段。第十一段：wm4 世界地图整图分页**已实现但按用户要求回退**——上移卡顿（垂直条带合成开销），**当前板上与 Flash=v3c 小块地面**（4,906,012 B 验证 PASS）；wm4 工具链留档（build_world_map.py/flash_world_map.py、Flash 0x700000 载荷闲置），再做必须先按 HANDOFF 第十一段的四条降开销；**JTAG 抓帧必须先发 '%'（裸停假死 fail(8)）；重链后 nm 地址漂移，poke 前必重取；分页类改动必须分别测上下左右移动**；见 HANDOFF 第十一段。更早：第十段 v3c 宏观调制+裸停抓帧伪影；第九段 kit 素材史诗化替换+repack 管线、五款 PASS；第八段 mini 支路访存延迟全谱（冷读 353 拍=3.53μs、热读 39 拍=0.39μs、写 B≈0）；CPU 微延迟谱待续）。本文件说明工程事实和维护约定，不替代用户当前请求；原作代码和历史文档不自动构成新的用户授权。先读本文件、README，逐文件职责地图见 `docs/file-index.md`（FRAS 四字段；改文件职责/接口/约束时同步改对应行），再读相关源码。旧记录见 `docs/history/`。

## 世界地图整图分页 wm4（2026-10-12 第十一段，最新）

- **地面=map_world.png 整图（1:1 无平铺）**：3200×3200 世界锚定，无砖无接缝。
  存储链：1024² RGB565 Z_FIXED（~1.02MB）驻 **Flash 0x700000**（应用 5MiB 载荷
  上限之下、存档 0x7FE000 之上，余 7KB——**应用不得逼近 5MiB**，否则顶地图区）。
  kit 启动 SPI 读→gc_inflate→高位 DDR（RGB565 0xdb0000/ARGB 0xfc0000）；
  运行时 CPU 双线性（8/25=3.125）按 8px 条带合成 1024×512 环形 staging
  （0x600000，与地牢地图窗/tiling 共用——各游戏启动自装资产），引擎 COPY 出图。
  生成/烧写：`stream/scripts/build_world_map.py` / `flash_world_map.py`。
- **存储格式教训**：RGB332 在暗色渐变上色带毁图（目视坐实）；Z_FIXED 实测
  RGB565 1024²=1.02MB、800²=624KB、1600²=2.53MB，调色板/无差分都压不动噪点。
  改地图先跑 build_world_map.py 看大小，超 0x7FE000-0x700000 直接拒。
- **【抓帧伪影，重要】JTAG 抓帧前必须先发 '%'**（gc_hold_for_capture：排空+
  present_wait 后空转），等 `GC hold` 再 halt+dump。**裸停 CPU 2~5s 会让
  ring_slot 等待的超时判定（200M tick=2s）先于条件复检触发 → fail(8) 假死**。
- **【地址漂移】每次重链接后 .bss 符号地址变**，JTAG poke（如 force_software）
  前必须重跑 `riscv-none-elf-nm` 取地址；判据用"开关生效的物理现象"兜底
  （force_software 生效则 fps 显著下降），打错地址会假通过/假失败。
- **诊断手法**：OpenOCD `read_memory` 裸输出不进日志（要 `set`+`echo`）；
  `reg ra/sp` 不可用（`reg pc` 可）；"error during select" 时机性，脚本要首尾
  双回显才算跑完；栈转储 0xF9004000..0xF9007E00 + blit.map 解析调用链。
- 仿射纹理硬约束仍在（≤64×64 连续源，超限 CHECK 拒=FAIL=201）——但 wm4 的
  地面已不再用仿射（纯 COPY）；kit_ground_macro/v3c 着色块已退役（repack 仍
  生成宏表但无人消费）。改动面仅 kit draw_world/kit_upload；五款全量回归未跑；
  1024² 3.125× 双线性略有柔化，要更清晰需更大 Flash 空闲区或运行时 JPEG。

## 访存延迟全谱 mini 支路（2026-10-07 第八段，最新）

- **实测（独立 27.3K XLR mini 工程，stream/exp/）**：DDR 读回程**冷读（行
  miss）353 拍=3.53μs、热读（行 hit）39 拍=0.39μs**（d4/d8 恒等，65.9 万+
  12.8 万样本）；**写 B 响应≈0 拍（posting）**。与 kit 板测 rwait 折算的
  224 拍/笔平均自洽（冷热混合）。写路径无延迟问题。
- **mini 工程构成**：stream/exp/{exp_top.v,probe_gen.v,exp_fw.c,exp_link.ld,
  exp.sdc}+stream/riscv_hdmi_exp.xml。综合 27.3K XLR、slack +0.116ns。
- **坑**：Efinity XML 路径基准=XML 所在目录；vexriscv `resume <addr>` 不设
  PC（先 reg pc）；OpenOCD "error during select" 有时机性（开头=脚本没跑，
  要 echo 校验+重试）；verilog_2k 不认 0x 字面量；探针 lat_n 20 位会回绕
  （burst 用短窗）。

## mux 池深实验支路结论（2026-10-01/04 第七段，最新）

- **裁决：加深在途到此为止。** 桥 NCTX=6 之下，`axi_read_mux` 的 DEPTH=4 全局池
  （引擎/扫描/命令环三家共享）运行时加深到 6/8，冻结 B@384 实测 eng 全帧
  979K cycles 逐拍零差异（±0.04%）。停表口径最终数据（UART p0e/p0f 解析，
  `firmware/main.c:310/401/424` 的 60 帧停表快照协议）：池满拍 0.69% 占空
  四档一致、池满拒绝 8.4μs/帧（rwait 的 0.37%）、下游口零拒绝；rRootage
  弹幕负载同测 0.705% 两档相同。**b/c 口各为单笔状态机，系统总在途上限
  = a6+b1+c1 = 8 = DEPTH_MAX——需求端已到顶，读回程是 DDR 读通道的物理
  串行墙（传输 16.5% vs 等回程 34.2%），NCTX=8 及其 XLR 腾挪手术取消**。
  rwait 剩余只能靠减少读需求/合并读来吃。
- **PER1 读数口径**：kit 场景每报告周期（60 帧）走"写 0x04=0 停表→读 32 事件
  打印→写 0x04=1 清零重开"的设计协议（`firmware/main.c:310/401/424`；
  rrootage 侧 RRP1 在 `rr_port_soa.c:721`，RR_ENGINE_PROF 未编入 SOA 固件）。
  **PER1 绝对值从 UART 报告行取**；JTAG 跨窗双快照会撞清零周期得到残留值。
  解析打印数字时注意十进制/hex 混淆（hex 误读会翻倍数值）。
- **探针已收编为常备能力**：mux 池深运行时可写（APB 0xF81002F0，0=默认 4，
  上限 8，>8 钳回 DEPTH）、池满事件 ev14/ev15 在 PER1（0xF8100248/24C）、
  JTAG 直读写实测可用（零固件依赖）。改动面：`rtl/axi_read_mux.v`（DEPTH_MAX=8
  +depth_limit_i+cnt_o）、`rtl/perf_monitor.v`（0xF0 RW 槽）、顶层探针接线在
  `stream/scripts/gen_top_w2.py` subs 幂等生成（**w2 顶层是生成物，勿手改**）；
  主树顶层与 tests/ 直例化已补口（悬空 z 会出 X 死锁）。tb 覆盖：
  `stream/tb/tb_mux_depth.sv`（8 seed）+ `tb_mux_depth_ext.sv`（钳位/参数组合，
  3 seed）。
- 综合：map/interface/pnr/pgm 全 PASS，core setup **+0.657 ns**（探针 −0.026）、
  XLR **60661/60800**（+109）、mem 252/256。板测：像素审计 depth 4/6/8 三档
  WORLD 0（front A/B 不同）+ 五款回归 PASS（`logs/exp_muxdepth_games.json`）；
  数据 `logs/exp_muxdepth/`。**Flash 未写、未提交/推送**。
- 板载串口本轮重枚举为 **COM26/27**（COM22 不存在）；run_on_board/dev.py/
  审计脚本已走 COM26（`rr_bench.py` 现接受端口参数）。JTAG execute 的退出
  噪音偶发伴随 resume 未生效会卡死固件（hub 态写最安全；卡死用 `load_ddr`
  重载恢复）。存量过时台（与本轮无关、有 HEAD 基线对照）：tb_op9 FAIL、
  tb_sbq/tb_integration 超时——不在现行回归清单，别当回归门槛。

## 并行性审计结论（2026-09-29/30 第六段）

- **已全并行**：CPU 提交∥引擎、行内采样∥bg 读∥写回（4 块行环+4 bg 槽+wpipe）、
  读/采样/写各 2px/拍、6 在途读（NCTX=6）、世界/HUD 同批无 fence、扫描∥引擎。
- **唯一剩余"一个等一个"**：bg 读等采样撞第一个半透明像素才发 AR。**bg eager
  （flag14）已闭环**（三个洪泛竞态逐个实证根治：stale done→块代数；收端活读几何
  →槽位快照且**在 AR 接受同拍捕获**；ink 门双请求→eager 封门）。板上 0 FAIL、
  压力 sim 多 seed 全绿。**但性能 A/B 实测净损 ~1.6%（白读>重叠收益）→ 默认关**，
  数字键 4 实验用；行长更长的负载再评估。
- **综合坑**：`optimization_level=congestion` 无效被忽略（要用 CONGESTION_1/2/3）；
  60.5K+ XLR 必须 CONGESTION_2 才路由收敛。**AR 背压竞态用 arready 恒 1 的
  slave 测不出**——tb_eager_stress（随机背压）与 tb_r2px（真桥）是必备覆盖。
- kit 战斗诊断键：'2'=g_sp_kit、'3'=g_sp_full、'4'=bg_eager。收尾板测（默认关）：
  像素审计 WORLD 0 + 五款全 PASS。细节见 `HANDOFF.md` 第六段。

## 当前有效结论：crop 盒 + AR 延迟墙 NCTX=6（2026-09-29 第五段）

- **crop 盒**：op9（raw=1）体盒=透明包围盒（crop 矩形），盒由 (sx0,sy0,cw,ch,w,h)
  推导，u0f 全纹素坐标不动；c_box 存 `efx_bram_sdp`（寄存器阵列会顶爆 XLR）。
  同路 A/B（'3'=`g_sp_full`）实测 **eng −4.1%/帧**（体盒面积 −17% × 体占引擎 ~24%）。
  **像素审计 0**（op9 ≡ enemy_identity）。
- **AR 墙**：桥 **NCTX 4→6**、rf 窗 16→8 行、r_wd/rf_head 组合派生（省 685 XLR）。
  实测 body 窗 **rwait −25%、busy −14.3%、sfeed −50%、eng 全帧 −12%**；
  流量计数 ±0.1% 不变（只加深重叠）。rwait 尚余 2.25ms/帧，NCTX=8 要先腾 XLR
  （候选：sprite_batch 槽位数组 BRAM 化/NSPR 减半；或 bg 读 eager 发射）。
- **NCTX=6 非 2 幂：环加法必须显式 mod-6 回绕**（3 位自然回绕 mod 8 会指到未分配槽）。
- 综合 map/interface/pnr/pgm 全 PASS，XLR **60179/60800**、core setup **+0.683 ns**
  （关键路径仍是 qmath 除法链，勿再塞逻辑）。五款板测全 PASS。
- **stock `build_firmware.py` 弱符号坑**：RISC-V `--no-relax` 不折叠未定义弱符号；
  sp_flush 兜底定义放 main.c（非调用 TU，防 GCC 局部绑定）。综合后必须重跑
  `stream/scripts/build_firmware_soa.py`（stock 会覆盖 blit.bin）再 `dev.py --no-build --boot`。
- **比流量的正确口径**：窗口事件会被提交时序污染（跨路径窗口数可差 3× 而像素
  0 差异）——看 eng 全帧（B(0x60)）或同路 A/B（g_sp_full），别拿跨路径窗口直比。
- 细节与逐项证据见 `HANDOFF.md` 2026-09-29 第五段。

## 当前有效结论：kit 敌人身体走 op9 + 两个卡死根因（2026-09-28 第三段）

- **验收（板测）**：kit 固定弹幕 demo（`9`，300 敌人）**g_sp_kit=1 像素审计 0**（op9 ≡
  enemy_identity）；同场景 A/B **body 段 14.8ms vs CPU 19.2ms（−23%）**；五款回归
  `scripts/test_all_games_board.py` 全 PASS；综合全 PASS，core slack +0.046 ns。
- **卡死根因 1（环交错撕裂）**：`sp_draw_cell` 半组占 `ring_slot` 时
  death_sprite/player_sprite 等普通环写抢同一槽 → op4/op9 字互相覆盖 + 幽灵 commit
  未写槽 → 引擎不排空。**修复**：hw.c `ring_slot`/`ring_flush_all` 的 weak
  `sp_flush` 收口钩子（补空弹再提交，pad 零像素、保序）。`stream/tb/tb_kitsp.sv`
  B 段逐拍复现、C 段修复验证。
- **卡死根因 2（开机 FAIL=201）**：`.rrbss`（link.ld 把 `rr_*.o` 的 .bss 单独截走）
  **不在任何清零表里**——上一会话残留 `sp_cnt/sp_slot` 让钩子开机即提交幽灵组，
  取指器读到 op=0 未写槽 → CHECK fault。**修复**：`blit_queue_init` 清
  `__rrbss_start..__rrbss_end`；顺带修 realign drain 的 8 位盲判据（0xb4 读回
  `{f_busy,f_remain}`，旧 `&0xff` 对 256 倍数盲）。JTAG 现场取证脚本
  `scripts/kitsp_diag*.py`。
- **sprite_batch raw=1（kit 约定）**：w1=tint、w2=add **完整 32 位直通**（burn 红 /
  受击加亮逐位等价；kit add[31]=0 走 floor blend）；sc/inv 隐含 1.0、ang=0、位置=
  精灵中心、锚点=(w/2,h/2)、flip 仅约定 ang=0。**不做 rr 的 3/4 网格重映射**、盒裁剪
  上界 360、u0f 半锚点 `w·32768±32768`（奇数 w 不能用整数锚点）。flip 两处修正：v 用
  id（≠ia）、角点 y 用 cc·ox+d·oy。cell 6 位（bit23=cell[5]）。
- **时序红线**：sprite_batch 的槽位小数组**必须寄存器实现**（同步读会被推断成
  EFX_RAM10+写旁路 → 86 级组合链，core slack −3.7ns）。显式异步读线
  `wire q=s[rd_i]` 强制逻辑映射（`syn_ram_style` 属性 Efinity 不认）；bbox 与裁剪
  分拍（phase 22/43）。
- **cell 表归属**：kit 28 类与 rr 32 类共用 cell 0..27/31，`sp_cell_owner`
  （1=rr 2=kit）按归属重装；新增 sprite_batch 用户必须登记。
- **坑**：`build_fpga_w2.cmd` 内部 stock build_firmware.py 覆盖 blit.bin——综合后必重跑
  `stream/scripts/build_firmware_soa.py`；`run_on_board.py` 的 UART 检查 regex 过期
  （'HW fps='/'axi_errors=' vs 现行 'GC hub idle'/'axi='）——该检查的 FAIL 不影响
  JTAG 装载；kit 退出链 `q,s,f,s,f,q`（暂停→选退出→确认→选是→确认→回大厅）。
- **未做**：kit op9 的 crop-盒收窄（当前全纹理盒，语义等价、引擎采样面积大）；
  shmup/ecs/qb 的精灵还没上 op9。

## 当前有效结论：op9 环内喂弹路径打通 + 风暴 FAIL=8 根因链（2026-09-28）

- **实测（终验）**：`scripts/rr_bench.py 15 rr_final` **486 步 0 FAIL**，bullet w3=**7.0ms**
  @1012 弹（CPU 路径 24.4ms，3.5×），total w3=56ms；`scripts/test_all_games_board.py`
  **五款全 PASS**（shmup/qb/ecs/rrootage/kit）；综合 map/interface/pnr/pgm 全 PASS。
  [RREV] 引擎归因：DDR 读≈33%、仿射采样≈36%、写≈23%、纹理装载≈1.6%（事件并发不可直加）。
  根因链与逐条证据见 `HANDOFF.md` 2026-09-28 段。
- **RTL 四处修复（stream/，勿回退）**：① 子描述符 staging→核心旁路（不进 FIFO，
  Q_SPDRAIN 内就地消费——旧路径 FIFO 满 + sb_go 背压必死锁）；② `n_run` 计入
  fe_kick 同拍的末颗提交（否则每批丢 25%）；③ `busy=busy_r|fe_kick`（防 Q_SPDRAIN
  1 拍早退覆盖在制槽位）；④ sb_stb 拍拉低 pready（否则同拍 APB 写被 if/else-if
  静默吞掉，B(0xb4) 发布丢失 → FAIL=8）。
- **固件两处**：ring 回收改用 f_got=B(0xb8)（completed 被子描述符放大 ~5 倍）、
  帧栅栏改等队列排空（0x58）；`sp_flush` 尾组补空弹（屏外+零缩放）。
- **坑**：`build_fpga_w2.cmd` 内部用 stock build_firmware.py **覆盖 blit.bin**——
  综合后必须重跑 `stream/scripts/build_firmware_soa.py` 再 `dev.py --boot`。
- **交接更正**：旧"bench 无 FAIL"是 CPU 路径（`RRD cmds` 计入弹数=1244）；op9 路径
  cmds≈232。op9 风暴在修复前从未干净通过。
- 测量探针 [RREV]（`stream/firmware/rr_perf.c`，PER1 14 事件）无副作用（A/B 已证）；
  `stream/scripts/rrev_analyze.py` 解析归因。

## 当前有效结论：BmlImpl 热/冷字段拆分（2026-09-23，板测待做）

- `bml_vm.h`：`BmlImpl` 只留热字段（`has_*`/`act`/`actTurn`/`endTurn`/`end`/
  `parser`/`runner` + `node[]`，~72 B）；`params`/spd-dir/四组 `BmlRamp`/栈
  全在 `BmlCold`。idle 每步只摸 ~28 B。
- 宿主 `desc_hash=81b3d2084fa82a52 ops=449453444` 逐位一致；RTL 7/7 PASS。
- **板上最差帧未测**——JTAG/FTDI 厂商请求全 STALL，需物理重插 USB 或断电。
  恢复后跑 `dev.py --boot` + `rr_peaks.py 8 2 35`，比最差 3 帧均值再下结论。
- 纯 C，未综合、未写 Flash。细节见 HANDOFF 2026-09-23 第三段。

## 当前有效结论：QMTH 公式 ALU 已上板（2026-09-23）

- `rtl/qmath.v` APB 0x05 `QMT1`：Q16.48 `fix_mul`/`fix_div` 与软件逐位一致
  （自检 `bad=0`）。`bml_f_mul`/`bml_f_div` 自动 offload。
- **stage 34 最差帧 foe 67→40 ms、total 94→65 ms**（`logs/rr_qmth_s34c.json`）。
  中位 foe 略升（APB 税），判据是尖峰不是均值。
- FoePipe（APB 批拷 mover）已拆除：中位更差、尖峰无收益。详见 HANDOFF。
- 综合 RAM **238/256**、core setup **+2.155 ns**。**未写 Flash**（JTAG 现跑此版）。
- 顺序：**先 `run_on_board.py` 再 `dev.py --boot`**——重配 bit 会冲掉 DDR 固件。
- 下一档：`lin_get` 常量化、公式树折叠、引擎写通路 2 像素/时钟。

## 当前有效结论：FoePipe 不要默认开（2026-09-23）

- `rtl/foe_pipe.v`（APB 0x05）已实现并 A/B：stage 34 尖峰 foe 86→65 ms（噪声级），
  **中位 foe 7.4→12.0 ms（更差）**。APB 整页拷贝敌不过 BML 已扫过的 D-cache。
- **实例已从 `ddr3_example_top` 拆除**，RAM **238/256**、XLR 76.58%、core setup **+2.155 ns**。
  `foe_prdata/ready/error` 接常量，防探测挂总线。软件 `g_foe_pipe==1` 才走 flush。
- 详细坑（nrec=256、ridx 读址、xReverse 双重翻转、hit 不得清 valid、include 位置）
  见 `HANDOFF.md` 2026-09-23 段。**不要再做 APB 批量 mover。**
- 下一档：**BML 协处理 / 公式 ALU**（动 60 ms 尖峰大头）、引擎写通路 2 像素/时钟。
- 测量：`scripts/rr_peaks.py 8 2 35 <name>`（stage 34）。样本 `logs/rr_pipe_s34_*.json`。
- 未写 Flash；bit 已综合未上板固化。

## 当前有效结论：推断 RAM/FIFO 全部 IP 化（2026-09-22）

纹理缓存已用官方 `efx_bram` TDP（`rtl/efx_bram_tdp.v`，48 块）。其余推断
RAM/FIFO 已换成 `efx_bram` SDP（`rtl/efx_bram_sdp.v` → `EFX_RAM10` 列）：

- `blit_queue` 512×32、`blit_dma` fifo/dfifo 1024×32（**读预取一拍**，IP 是寄存读）、
  `perf_monitor` chi、`axi_render_target` 字节道、`axi_bridge` write_words/rf_mem、
  `video_scanout` line_main/tail（双时钟，`WRITE_MODE("READ_UNKNOWN")`）。
- 宽浅数组用 `COLW=20`（144→8、128→7 列），深数组 `COLW=10`（96→10 列）；
  1024×32 用 `COLW=8`。**不要用 8 位列去顶 96/128/144 位宽。**
- 仿真：`vendor/efinix_sim/efx_ram10_lite.v` + `efx_dpram10_lite.v`（默认）；
  `RTL_HARD_BRAM_MODEL=1` 才用原厂重模型。两者都不进 Efinity 工程。
- 综合 RAM **241/256**、core setup **+2.201 ns**；JTAG 已上板，开机自检全 0，
  抓帧审计 0。细节与坑见 `HANDOFF.md` 2026-09-22 第二段。
- **双像素采样（flag13）已落地并板上 A/B**：p01 采样 -42%、engine -13%、
  ringwait -20%（stage=3 各 14 帧）。默认 `dual_sample=1`；rRootage `t` 同键
  切换并回标题。fg 存储为奇偶 bank。资源 RAM 242/256、core setup +2.259 ns。
- 未做：五款板测、Flash 更新、写通路 2 像素/时钟（p07 已是下一瓶颈）、NORMAL 34 FPS A/B。

- **爆炸帧尖峰（RRPX 最差帧）**：全 40 关扫描见 `logs/rr_all_stages.json`。
  最差 stage 34（total 108 ms，**foe VM 86 ms**）、stage 18（72 ms）、32/17。
  已去掉渲染中途 fence、`ring_publish=64`、Foe 热字段/Q16.48 早退、密集存活表。
  **剩余大头是 `foe_move_all`/BML**，不是渲染。`t` 会 XOR `dual_sample`。

## 当前有效结论：输入只保留键盘与手柄（2026-09-21）

### 全工程复查结论（同日，详见 `game_center/docs/review-20260921.md`）

- **弹幕池扫描**：`foes[]` 是 1024×224 B，模拟/渲染/Boss/遥测每帧各扫一遍，
  每槽一次 D-cache miss。已加 1 KiB 影子数组 `foe_live_flag`（写入统一走
  `foe_mark()`），**新增 spc 写入点必须同时更新影子**，否则会出现"活着但被跳过"。
- **坐标适配里的 /3**：GCC 不会把 64 位有符号 /3 降为乘法，每条仿射命令 6 次
  `__divdi3`（实测 2311 tick/命令）。已换成精确 32 位魔数除法 `rr_div3`
  （带 64 位回退）。**不要在热路径写 `(int64_t)a*b/常数`**，先看反汇编有没有
  `R_RISCV_CALL_PLT __divdi3`。
- 同关战斗 FPS 中位本轮 **43→54**（ring 64 → 弹幕池影子 → 精确 /3），
  分节合计 21.07→17.75 ms，五款回归 `logs/gc_controls_review.json` 全 PASS。
- `tests/test_rrootage.py` 曾因缺 `ring_flush_ticks` 链接失败（回归形同虚设），
  已修；rRootage 主机回归必须保持可跑。
- 诊断键补充：rRootage 内 `v` = 提交路径微基准（map/描述符/真实环三档）。
- 仍未做：`emit_line_c`/`emit_tri_i` 的可变除数除法、提交链内联、引擎侧减负、
  2 KiB 环步长换深度。以上都有测量数据，不能凭感觉改。

- 手柄映射定稿：左摇杆/十字键 = 方向；**A = 主键**（确认/开火/开始，等同 F/空格）；
  **B 或 X = 副键**（技能/暂停/切模式，等同 K/X）；**START 或 BACK = Q**
  （返回/暂停，只产生一次边沿）。实现是 `GcPad gc_gamepad(void)`
  （`game_center/firmware/gc_common.[ch]`），每帧读一次 `0x80`+`0x8C`。
- **板载 KEY0-3 已按用户要求从输入路径移除**：`gc_poll()` 不再读
  `SYSTEM_GPIO_0_IO_CTRL`，Kit 的 `board_mask`/`input_prev_buttons` 删除，
  rRootage 标题的板载选关步进删除，ECS 的 KEY 诊断字段删除。不要再把板载按键加回来。
- 每个界面都写明手柄键位（大厅三行、Kit 菜单/暂停/宝箱/结算、雷霆、地牢、
  量子标题、rRootage 标题）；中文在 `game_center/locale/zh_gc.json` +
  `firmware/locale/zh_CN.json`，改完必须重跑 `scripts/build_font.py`
  （当前 293 字）。细节与抓图见 `game_center/docs/input-gamepad-20260921.md`。
- 手柄当前**不在线**：JTAG 重载前累计 501 541 报告/18 错误（确实工作过），
  之后计数冻结、`pst=00001000`（DELAY/ATTACH 重试）；重新配置 FPGA 后仍 0 报告，
  说明是总线上没有设备（供电/接线/接收器状态），不是主机卡死。物理按键仍需人工确认。
- 追加：接收器后来恢复在线（报告数持续增长、错误 0、状态机 POLL、valid=1）。
  "移动不了"的根因在 Kit 输入合并：Kit 的 `mask` 是跨帧保持的按住掩码，
  早期实现 `mask |= 柄方向` 会把每个按过的方向永久留下（先右后左 → 两位同时
  置位 → dx=0 完全走不动；四方向碰完掩码=15 彻底钉死，松手也不停）。
  现在拆成 `pad_mask`（PC 包）+ 每帧重建 `mask`。**不要再把柄方向直接 OR 进
  跨帧掩码**。板测 `logs/kit_move_check.uart.log` 按住右 1683→2259、松手恒 2383。
- 诊断面：大厅标题右侧常驻 `PAD LIVE/NO LINK` 与 `L R U D A` 指示灯；
  Kit 周期报告新增 `pad=/pad_err=/pad_st=`。改输入后先看这两处。
- 追加：手柄 START/BACK 在 **Kit 主菜单**里原本退不回大厅——交还大厅只挂在
  Q 键字符路径（`ch=='q' && K_MAIN -> kit_return_hub=1`），而 `kit_input('q')`
  在 K_MAIN 是空操作。现在 back 边沿在 K_MAIN 直接置 `kit_return_hub`，
  其余场景保持 Q 语义。其余四款一直用 `in.back`，正常。
  暂停菜单多一行指路（选第二项 A 两次再按 START）；大厅指示灯扩为
  `L R U D A` + `B X S T`（S=START、T=BACK）。板测场景
  4→7→10→0→hub（`logs/kit_exit_check.uart.log`）。
- 追加：摇杆是**真 360 度模拟量**，不是 8 向。`GcInput/GcPad` 增加 `ax/ay`
  （Q8 屏幕坐标，x 右 y 下，模长 ≤256，死区 6000，读 `0x90`）。
  Kit 用 `kit_set_analog()`（圆形限幅，斜推不加速）；地牢用模拟向量做
  速度插值；雷霆横向按比例；量子给 Genesis 加 `JOY_readAnalog()`，
  摇杆离中时模拟量接管（否则方向位与模拟量叠加会翻倍）。
  **rRootage 故意保持原版街机 8 向**（`shipMv[8]` 与判定按原作调过）。
  键盘/十字键的数字路径全部保留。报告新增 `ax=/ay=`。

## 当前有效结论：USB 手柄接入与命令环 64（2026-09-20 第二段）

- 命令环由 16 槽加深到 **64 槽**（`rtl/blit_queue.v` 的 `RING_SLOTS_HW`/`f_slot[5:0]`
  与 `firmware/hw.c` 的 `RING_SLOTS` 必须同步；仍 4 KiB 稀疏步长）。`.ddr_bss`
  现在到 `0x00cfbc40`，5 MiB 窗口只剩约 17 KB，链接断言仍在守；再加深要先换
  2 KiB 步长或挪走 `.ddr_bss` 里的大块。
- 同关 35 秒战斗帧率中位 **43→46 FPS**（40..58），ring 反压 4.98→3.63 ms，
  每帧整 cache 发布 18→4 次。描述符写入、整 cache 发布、命令数（nosplit）
  经交替 A/B 实测**都不是**瓶颈；剩余是 CPU 侧几何工作（11–17 ms）＋引擎反压。
  证据 `logs/rr_ring64_profile.json`、`game_center/docs/rrootage-ring64-20260920.md`。
- 引擎满载时一次外设/CLINT 读可达数微秒，热路径里成对 tick() 探针会明显扰动
  rRootage；诊断键 `n/m/j/o/b/c` 默认不参与玩法，探针不要常开。
- FPGA 内自主 USB 全速主机（来自 `origin/feature/usb-gamepad` d37fbb1）已并入
  `riscv_hdmi.xml/peri.xml/sdc`，APB 页用 **8'h04**（8'h02=PER1、8'h03=math），
  blit 片选已排除 usb/math。综合 XLR 44186/60800、RAM **240/256**（USB 不占块 RAM）、
  core setup +2.286 ns、usb_clk48 +11.070 ns；bit SHA-256
  `89a91752f1fcaa0c04231fcbd8ac33cd04bbe00779b5bb1bc956221f7bda907a`。
- 固件 `gc_poll()` 每帧读一次手柄快照，A 用硬件上升沿计数器；断链清位、重连不产生
  幻影确认，`PAD2` 不匹配就完全忽略。报告新增 `pad=<报告>/<错误>`、`pst=`，
  启动打印 `usb_pad=`。`scripts/test_usb.py` 五个 RTL 测试与主机用例通过。
- **接收器当前不在线**：`pst=00001000`（状态机 16=DELAY，反复 ATTACH 重试），
  D+/D- 无设备上拉，报告 0、错误 0。固件/PHY/时钟/寄存器都在跑，属总线无设备；
  需现场确认 J28 四根线后再复测。物理摇杆/按键必须由人操作确认。
- 许可：`vendor/core_usb_host` 是 **GPL-3.0**、`vendor/core_usb_fs_phy` 是
  **LGPL-2.1**；对外分发前必须确认。
- main/Kit 固定 384 敌人本轮实测 58..59 FPS（改前 54..58），五款回归
  `logs/gc_controls_rr_ring64.json` 全 PASS，欠载/AXI 全零；栈检查
  `logs/rr_ring64_stack.json`。**应用/配置 Flash 已写**（配置 899 585 B @0、
  应用 4 854 508 B @0x200000，写入后独立读回一致，Flash 启动 8 项自检与
  35 份报告全过、欠载/AXI 零）；提交 `c53d16d` 已推送 `origin/main` 与
  `origin/feature/game-center`。断电磁启动仍建议现场验证一次。

## 上一段结论：FPU 与 32 KiB OCR（2026-09-20）

用户要求补上硬件浮点，并明确将 OCR 改为 32 KiB。已用官方生成器更换整个 SoC IP，
当前 RV32IMFD 100 MHz，OCR 32 KiB、I-cache 16 KiB/4 路、D-cache 4 KiB/1 路。
**以下历史记录的 64 KiB OCR、无 FPU、44 KiB hot 和旧邮箱地址均已失效。**

- 热代码/数据区域 `0xF9002000..0xF9004FFF`，实际末端 `0xF9004BBC`；
  栈 `0xF9005000..0xF9007DBF`，邮箱 `0xF9007E00`，重载跳板仍 `0xF9001000`。
- Kit 的 `kenemies` 在 `.gcram_bss`，需要启动清零。普通模拟/世界遍历代码在 DDR，
  DMA 与共用精灵热点在 OCR。不要把旧整模块 hot 通配恢复回来。
- 编译 `rv32imfd_zicsr_zifencei / ilp32d`，启动设置 FS/fcsr，F/D 运算自检已上板全零。
  OCR 初始化为八通道、每通道 4096 项；`build_firmware.py --init` 按网表验证几何。
- 应用 ABI=2，拒绝会访问 OCR 上半段的旧 ABI=1 镜像。Flash 校验与 JTAG 工具已同步。
- 显示保留八行预读，RGB24 行缓存按 128+32 数据块拆分；完整像素/200 us 停顿测试通过。
  综合 RAM=240/256，core setup +2.510 ns；FPGA 与 4,846,900 B 应用已 JTAG 上板并校验。
- rRootage 同关 35 秒战斗中位 15→43 FPS，新范围 36..59；不是全程 60。
  `logs/gc_controls_rr_fpu32.json` 五款操作回归 PASS，欠载/AXI 全零。
- Kit 固定 384 敌人稳态 58 FPS；五款测试后栈高水位 5,368/11,712 B，余 6,344 B。
  最终回大厅，COM22 已释放；实际抓图 `logs/frames/rr_fpu32/rrootage.bmp`。
- 应用/配置 Flash 未写。详情、哈希与证据见 `game_center/docs/rrootage-fpu-20260920.md`。

## 前一轮：rRootage 接入与五款回归（2026-09-20）

用户要求接入截图中的 rRootage，并逐款检查移植问题。本轮从 `origin/game/rrootage`
`96c5f77` 移入原板端 C 逻辑、85 个图集单元和 68 个 BulletML 程序；大厅为五款，
`Play.bat` 不变，数字 5 启动 rRootage，40 关和 NORMAL/PSY/IKA/GW 四模式。
来源、按键、修复、内存与验证见 `game_center/docs/rrootage-integration.md`。

- main 仍是 RV32IM 100 MHz / OCR 64 KiB。为原分支混合与三层网格扩展共享引擎，
  `B(0xfc)=RRB1`；**这轮改了 RTL，已重新综合并 JTAG 加载新 FPGA**。
- 显示改为八行缓存、提前七行预读；旧四行版在 rRootage 建关时约 160 µs 的等待会欠载。
  八行版 200 µs 停顿仿真逐像素通过，五款最终板测 `underflow/AXI` 全零。
- 字体纹理统一移到 `.font_bss`，`0x005A0000..0x005FB5FF`；不要再放回应用窗口。
  rRootage 的 `.rrdata/.rrbss` 放 CPU 高 DDR，每次进入显式恢复/清零。
- rRootage 与 Kit 复用 `0x00300000` 图集；Kit 每次启动必须 `kit_upload()`，
  CPU 重写纹理后必须 `sync_cache()` 加 `blit_textures_changed()`，不能只刷新 CPU cache。
- 修正 Q48 单位、溢出、碰撞投影、同色吸收/反射优先级、Boss 换阶段负血量和字形越界。
  主机 160 种组合各 600 帧（约 2667 万条绘图变换）、四款适配与 Kit 全回归通过。
- 最终 `logs/gc_controls_rr_layout_final.json` 五款 PASS：持续移动/开火、松键、四模式、
  暂停/恢复、退出/重进；Kit 在 rRootage 后测试。COM22 测试结束释放。
- 应用 4,880,936 B；新 FPGA 的 100 MHz core setup 余量 2.099 ns。rRootage 本次短测
  非零采样 15..49 FPS，不能称全程 60 FPS，也不能称 160 组合人工通关。
- 应用/配置 Flash 未更新，断电回旧 Flash。原支线未完成的音频、NORMAL 炸弹、PSY graze
  扩展也未凭空补齐。以下四款记录属于此前轮次，其“本轮未综合”等不适用于本节。
- `dev.py` 热重载先用 `%` / `GC hold` 排空绘图，再 JTAG 暂停；已识别的游戏不确认则拒绝。
  `jtag_reload.py` 超时必须保留部分日志。一次 FTDI 通道 B 的 USB bulk 超时经 vendor reset
  和 clear-halt 恢复；恢复记录见接入文档，不能将传输故障直接算成游戏/DDR 错误。

## 前一轮：四款游戏接入修复（2026-09-20）

用户反馈旧 BAT 长按不能连续移动，三款支线和 main 接入后均有问题。本轮确认并修复
跨帧输入丢失、持续攻击/副键无法发送、Kit 重进状态残留；量子列主序地图被行 DMA 误读、
标题/精灵越过视口、受击闪烁 HAL 语义、堆对齐；雷霆边擦边画和前台重写；地牢三缓冲
旧位置/实体压缩残影、360 高地图条带越界、透明条带清理、升级连跳、松键漂移、命中列表
重映射、列表满丢命令、旧时钟节流。**此前仅启动/退出通过不能作为适配完成的依据。**

`*` 后字节的低四位保持原方向协议，高两位为 A/B，零松键，固件跨帧保存。
`Play.bat` 不变，`board_window.py` 发送持续主/副键并每 100ms 重发状态；Kit 按上升沿确认。
四款实际截图已重拍并编入大厅；输入、增量/完整帧像素对照和原 Kit 全套 ASan/UBSan 通过。
专项板测 `logs/gc_controls_20260920.json` 全 PASS，包含单次按住指令持续移动、开火、
暂停恢复和各游戏二次进入，欠载/AXI 全零。细节、复现与边界：
`game_center/docs/adaptation-fixes-20260920.md`。

构建先调用 `game_center/scripts/build_assets.py` 补齐缺失/过期资源；改资源不再依赖
手工遗留的 build 文件。本轮只改固件/控制器/资源，未综合，未更新应用/配置 Flash。
量子索引仍是列主序，DMA 环必须是**行主序**，范围 `0x00400000..0x004D8000`。
地牢的脏矩形属于物理帧缓冲，不得重新放回会被 compact 的实体池；菜单确认只用上升沿。

## 当前有效结论：开机游戏中心（四合一，2026-09-19）

### 第三轮（2026-09-19 深夜）：三款支线游戏换回支线原版 + RTL 窗口放宽

用户指出“除了 main 的游戏，其他跟支线完全不一样”。核实后：雷霆战机/地牢幸存者当时已经
是支线逻辑的移植，但**量子爆破还是上一版纯几何重写**（`game_qb.c`），而且这棵工作树
**根本编译不过**（hot 段溢出 320 B），板上跑的一直是 22:33 的旧镜像。本轮：

1. **量子爆破 = 支线 `qb/src` 原文件 + 新 HAL**：`game_center/firmware/qb/{src,inc}` 是
   `game/quantum-thunder` 的 MIT 原码，只加 3 处标注补丁（入口 `qbGameMain()` 可调用、
   `isGameState()`/菜单循环响应返回大厅）。`qb_hal.c` 把 SGDK 接口接到 main 的引擎；
   支线 2.5 MiB 的 1664×384 关卡图改为 **8 位列主序索引面（Z_FIXED 13.7 KiB，运行时展开到
   `.gcram`）+ FB2 里的 576 列 ARGB 环形缓冲**（相机每帧增量补列，320×224 窗口一条 COPY）。
   旧 `game_qb.c` 已删除。
2. **雷霆战机/地牢幸存者禁止自己翻页**：原先写 `V(8)/V(12)` 绕过 `present()`，`present_active`
   永远停在旧值，回大厅/抓帧时的 `present_wait()` 必 `FAIL=5`。现在都走 `present()`
   （雷霆战机临时关三缓冲用双缓冲，FB2 留给量子爆破；地牢用驱动返回的下一帧缓冲轮转）。
3. **`.gcram_bss` 必须清零**：`link.ld` 新增的 `.gcram_bss` 段（移植游戏的普通 `.bss`）原来
   不在 `boot_init()` 的清零范围内，量子爆破的堆头是 DDR 垃圾值 → `createPlayer()` 拿到坏
   指针 → `getActorPositionY(NULL)` 读 `0x4` 触发 **CPU 异常停机**（邮箱 `0xdead0001`）。
   现在 `boot_init()` 清 `__gcram_bss_start..__gcram_end`。
4. **雷霆战机背景每帧启动重画**：背景存 FB2，而 FB2 同时是大厅的第三帧缓冲，缓存版本里
   混进了大厅“正在加载”卡片，实体会把它当背景复制回屏幕。
5. **RTL：DMA 目的窗口 `0x00500000 → 0x00800000`**（`rtl/blit_dma.v`，地牢的两张地图窗口在
   `0x00600000/0x006E1000`）。已重新综合布线 pgm 并 JTAG 加载；`tb_affine_bridge`/
   `tb_tile_render` 的越界探针同步改到新边界。**改了 RTL，所以 Flash 配置区必须同步更新才
   能断电冷启动**——本轮未写 Flash。

本轮实测：四款游戏从大厅启动、实拍、按 `Q` 返回全部通过；量子爆破环填到 1664 列、
`underflow=0 axi=0`；四张预览重拍（`gc_hub_v5.bmp`/`gc_hub_ecs.bmp` 为证）；主机
`test_kit.py` 全 PASS、RTL 18 项全 PASS。应用 4 678 988 B。
**Flash 里仍是旧 bit/旧应用**，断电后不会是这个版本。

用户要求把三条支线（`main` 的 Kit、`game/quantum-thunder` 的 shmup/qb、
`game/vampire-survivors` 的 ecs）合到一套 RTL 上，做成开机选游戏的大厅，并修掉上一版
`game_center/` 的显示问题。**架构决定：不合并 RTL，继续用 `main`；游戏 C 代码统一改到
`firmware/hw.c` 的接口，游戏源码放 `game_center/firmware/`，由 `scripts/build_firmware.py`
和主固件编进同一个镜像**（`firmware/build/blit.bin`），`firmware/main.c` 的 `main()` 变成
“启动初始化 → 进大厅 → 按选择进游戏 → 游戏返回”的调度器。（那一轮未综合、未改 RTL；
第三轮为了地牢的地图窗口放宽了 DMA 目的窗口，见本节开头。）

上一版“连正常显示都做不到”的四个根因（全部已修，别再走回头路）：
1. **DMA 在途时 CPU 写文字**：旧 HAL 排队填充后立刻写字符，随后到达的 DMA 覆盖同一片显存，
   屏幕上只剩纯色块。现在统一用两遍协议：`ui_geom_begin()`（几何，可排满队列）→
   `ui_text_begin()`（CPU 字形前先 `blit_batch_end()` 排空，GPU 字形则按命令顺序）→ `ui_end()`。
2. **素材必须在 DMA 窗口内**：`COPY/BLEND` 的 `cfg_src` 和 `cfg_dst` 都要求
   `0x00100000..0x00800000`（`rtl/blit_dma.v` 的 `source_ok/dest_ok`；第三轮由 5 MiB
   放宽到 8 MiB）。旧版把 90 KiB
   雷霆战机图集链在应用镜像里（`0x00800000` 之后），每一条精灵命令都被硬件判非法丢弃。
   现在启动时把图集复制到 `0x003E0000`（地面调色板 `0x003A0000..0x003DFFFF` 与
   FB2 `0x00400000` 之间的空档，约 128 KiB）。可用空档还剩 `0x004E1000..0x004FFFFF`。
3. **Kit 必须真链接**：旧版用 `GAME_CENTER_STANDALONE` 编了个 20×20 方块。现在大厅直接调用
   `gc_run_kit()`（即原来的 Kit 主循环），384 敌人/仿射/中文全部保留。
4. **`.gcram` 是 NOLOAD**：新段不会被启动代码清零，`boot_init()` 必须显式清零，
   否则大厅选择、游戏状态、星空都是 DDR 里的垃圾值。

内存布局（改前先读）：`0x00100000..0x00800000` 是 DMA 窗口；
`0x00800000..0x00CFFFFF` 是应用镜像 + 仿射可读窗口，**只能放** CPU 状态里被仿射采样的东西
（`ascii_pixels`、`zh textures`）。CPU 专用的大状态（tile 录制 311 KiB、大厅/游戏状态、
移植游戏的普通 `.bss`、量子爆破的 639 KiB 关卡索引面）放 `.gcram`/`.gcram_bss`
（`0x02000000`，`scripts/ddr_hi_probe.py` 实测可读写）；**两段都必须由 `boot_init()` 显式
清零**（`.gcram_bss` 漏清会让量子爆破的堆头变成垃圾值并直接 CPU 异常停机）。
`firmware/link.ld` 有断言 `__ddr_bss_end <= 0x00d00000`，超了会链接失败。
应用载荷上限仍是 5 MiB（`APP_MAX`），本轮实测 4 678 988 B；OCR 热点 64 KiB 不变，
**新代码一律进 DDR，不要在 hot 段加东西**。

大厅预览图（2026-09-19 第二轮）：右侧预览是**板上实拍的游戏画面**（320×180，每图一份
256 色 ARGB 调色板 + 8 位索引）。索引面用 zlib `Z_FIXED` 原始 deflate 压缩后存
`firmware/locale/gc_previews.c`（四张共 23 505 B）：DDR 窗口只剩约 57 KiB 余量，原始的
230 400 B 会直接让 `region ddr overflowed`。大厅进入/切换选择时用 `hub.c` 里 ~120 行的
inflate（**只支持 stored + fixed 两种块**，`Z_FIXED` 不会产生动态块）解压成 ARGB 到
`0x00363000..0x0039B400`（Kit 精灵图集 `..0x00362B00` 与地面图集 `0x003A0000..` 之间的空档，
仍在 DMA 窗口内），再一条 COPY 贴到面板；`game_center/scripts/check_previews.py` 用同算法的
Python 版本做主机校验，改压缩格式必须同步改两边。

中文：大厅与三款移植游戏的中文来自 `game_center/locale/zh_gc.json`（56 条），
已合并进 `firmware/locale/zh_CN.json`（161 条）；`python scripts/build_font.py` 重新生成
`firmware/locale/font_zh.c`（**277 字**，每字 1 KiB 纹理在 `.ddr_bss`，改翻译后必须重跑）。
`ui_label()` 走 `localize()`（有翻译显示中文、无翻译按 ASCII）。**标题和游戏名必须用
`draw_text_big()`**（32×32 字库，1×/2×）：把 16×16 字库放大 2×/4× 会让复杂汉字糊成一团，
这是上一版“字比例不正常”的原因。`font_big.c` 只收录大厅标题与四款游戏名（17 字），
新增标题字要同时改 `scripts/build_font.py` 的 `BIG_TEXTS` 并重跑。

抓帧协议：`capture_frame_jtag.py` 会暂停 CPU 再 dump DDR。**暂停前必须先发 `%`**：
固件 `gc_hold_for_capture()` 排空引擎、`present_wait()`、打印 `GC hold` 后空转等按键，
否则渲染引擎仍在发 AXI 事务，与调试口争 DDR 会把引擎卡死（现象：`FAIL=00000008`，
环形队列槽位等待超时，只能重载固件）。`game_center/scripts/capture_previews.py`
已经实现该握手。

实测（`logs/frames/gc_hub_v5.bmp`、`gc_hub_ecs.bmp`，游戏实拍见
`game_center/assets/previews/*.bmp`，本轮重拍）：启动自检全 0、
`queue/ring/affine/triple_buffer=1`；大厅 `HUBAUDIT total=0`（DMA 渲染与 CPU 参考逐像素
相同）、实测 60 FPS；四款游戏逐一从大厅启动、实拍成功后按 `Q` 回到大厅（量子爆破
`qb_ring` 补满 1664 列、`underflow=0 axi=0`）；雷霆战机图集 89 964 B 上传成功；Kit 由大厅
启动后 60 FPS、`underflow=0 axi=0`；`check_previews.py` 四张预览逐字节校验通过；
`scripts/test_kit.py`（WSL、ASan/UBSan）与 `scripts/test_rtl.py`（18 项）全 PASS。
**未测**：物理断电冷启动（Flash 仍是旧版本）、长时间连续游玩。

构建/上板：`python scripts/build_firmware.py`（不综合）→ `python scripts/dev.py --boot --observe 10`
→ `python scripts/dev.py --attach --grab --out logs/frames/hub.bmp`。
重做预览图：`python game_center/scripts/capture_previews.py`（板子停在任意界面即可）→
`python game_center/scripts/make_previews.py` → 重新编译。
`scripts/dev.py --grab` 现在接受“没有 AUDIT 行”的抓帧（三款移植游戏只流 FRM2），
但一旦出现 `AUDIT`/`HUBAUDIT` 且非 0 仍会报错。

## 当前有效结论：敌人渲染回退、模拟缓存与审查加固（2026-09-19）

`enemy_identity()` 快速路径必须在不适用（含 shear!=0）或软件参考时回退 `transformed()`；
保留 64x64 源纹理上限。为避免 OCR 溢出，`enemy_identity()` 与 `kit_enemy_release()`
在 DDR。模拟侧已按成长阶段缓存当前敌人伤害/血量，并缓存波次 side 与敌人速度；
敌人槽位使用首个空位游标，找不到时回扫前段；诊断模式跳帧同步更新 tier。
`test_kit.py` ASan/UBSan 全过，RTL 18 项含 `tb_math_accel`（含非对齐错误与未读恢复）全过；
板上 B@384 约 53 FPS，键 9 围攻 90 秒极端压力 15 个稳态报告中位 cpf≈6.348M cycles，欠载/AXI 0。
commit `f8eaea5` 已提交并推送，本轮完成复核加固。用户明确授权后已完成 Flash 固化（app @ 0x200000 与 configuration @ 0x000000 均独立读回一致），支持断电冷启动。
细节见 `docs/enemy-render-runtime-fix-20260919.md`。

## 当前有效结论：投射物槽位分区与围攻诊断修正（2026-09-18）

用户反馈后期技能“卡没了”的根因是玩家技能和敌方魔法共用 192 个投射物槽；敌方
弹幕占满后 `shot_new()` 失败，但技能冷却已被重置。现改为玩家技能前 192 槽、
敌方魔法后 64 槽（合计256），敌方法术不生成拖尾。围攻诊断的永久强化改用真实
满级数值，不再用错误的全部属性 200。`scripts/test_kit.py` ASan/UBSan 全过；
应用 4517824B 已 JTAG DDR 下载/读回，主菜单 26 阶段 60FPS、欠载/AXI/丢帧 0。
板上键9围攻90秒平均29FPS，仍是极端压力，不代表正常后期全程。未做像素审计，
未写Flash、未提交；详见 `docs/projectile-slot-fix-20260918.md`。

## 当前有效结论：串行化修复与资源回收（2026-09-18）

最终已恢复正常主菜单，10条完整报告60FPS、scene/frame/rx=0、欠载/AXI/丢帧0，
COM22释放，rdp2=wrp2=1、tile=0。`logs/audit_20260918/verified_result.json`为本轮核验汇总。

**本节及 `docs/performance-audit-20260918.md` 优先于下面的历史记录。** 旧“队列深度完全无效”、
“p15 是 DDR 物理墙”、“逻辑资源耗尽”和“引擎固定 18.4ms 下限”均不能继续当作前提。
实际通路包含此前漏画的 `axi_render_target`，它在 DMA 禁用 tile 时仍逐笔等 RLAST/B，阻断了流水线。
顶层同步禁用包装器 tile 路径后，同固件 B@384 **44.37→51.72FPS（+16.6%）**，
cpf **22.537→19.337ms**，p05 **40.00%→0.01%**。新版内部 `rdp2` 开关另测 **43.72→51.71FPS**。
四深队列已经有效，但尚未独立测量 2/4 深度的增量收益。
最终固件写流水线 `/` 开关另测47.46→52.44FPS（+10.47%），读流水线保持开启；收益不可相加。

修复 PER1 同步 RAM/APB 读错拍和待进位快照、四笔在途计数回绕、mux 反压时改 AR 地址及常量截断。
桥读/写存储正确推断 RAM，释放禁用 tile RAM。综合 **FF33209→16203、LUT32351→19060、RAM241→235/256**，
布局 **XLR29408/60800（48.37%）**；setup +0.460ns、hold +0.026ns。OCR64KiB、CPU100MHz/cache/画质不变。
完整板图审计另查出 `visual_identity` 在软件模式误发 DMA，已修正并加主机断言；B/L/I与九技能12张审计零差异。
正常F确认键曾被identity诊断开关吞掉，已把诊断移到 `!`，主机与板上菜单/暂停/恢复验证通过。
180秒N压力：109条有效报告、37个相邻连续战斗区间，绘制28.79FPS、逻辑59.99Hz，
欠载/AXI/logic_clamps全0；最多310敌人和512掉落。完整证据见上述审计文档和HANDOFF。

**构建不等于上板**：`build_fpga.cmd` 的 pgm 只生成 bit；必须另用 `run_on_board.py` 实际 JTAG 配置。
此前板上能力与工作树不同，旧深度实验未证明运行了对应版本。本轮已实际下载并读回
**FPGA_REVISION=0x26091801**（APB `0xf810020c`），bit SHA256
`0735b0dfc381c774310911cc225295f94d7310277b01da00f743971c514e7f95`。
上板命令增加 `--expected-revision 0x26091801`；`dev.py --log PATH` 保留每次原始 UART。
改 C 仍只编译/下载固件。本轮未写 Flash、未提交或推送；下面历史 Flash 授权不构成本轮操作请求。

RTL 入口 `python3 scripts/test_rtl.py`，主机 `python3 scripts/test_kit.py`。
修过的 `tb_bridge` 与集成测试在原始/新版RTL均通过，默认回归17项；不再永久忽略旧超时。
剩余瓶颈是暴露的 CPU 命令生产/排序与共享 DDR 服务，计数事件不可相加，PER1 不含 CPU 内部 DDR 流量。
固定 B 仍未满60FPS，不把该场景结果外推为动态后期60FPS。

## 瓶颈定位与「IP 改 cache 是否有用」的结论（2026-09-17 深夜，纯固件实测）

板上 PER1 窗口（60 帧=1360.6ms，冻结 B@384）：`p00 engine_busy` **82.6%**，其内 **`p05 narrow_ar_wait` 39.6%（读地址发不出去）+ `p15 shared_read_gap` 34.4% / `p03 narrow_read_wait` 34.5%（等读数据）**；读+写 ~9MB/帧 ≈ 600MB/s，**延迟/在途受限而非带宽受限**（RDP2 提到 2 在途只降 p0a 不降 p15 正因如此）。**CPU 侧上界 = 引擎空转 17.4% ≈ 3.9ms（≈53fps 天花板）**，所以「CPU 优化」最多把 44fps 推到 ~53fps；60fps 必须动**引擎读通道的在途深度/读缓冲**（RTL），不是 CPU。**增大 CPU cache 无用**：①已实测 `ring_slot/ring_commit` 从 DDR 搬到片上 `.hot` 零收益（噪声内偏负，已回退）⇒ 指令取指不是瓶颈，I-cache 够用；②D-cache 再大也挡不住 ring 每 16 条命令一次**整 cache** `0x500f` 冲刷造成的冷启动（本核只译出整 cache 版）。**把 OCR 64KiB 缩到 32KiB 换 cache 是净负**：当前片上 hot 代码 ~29KB + hot 数据/bss ~13KB + 栈 ~11.7KB ≈ 54KB，缩容要把 ~24KB 热代码/数据搬回 DDR，正好放大最贵的那一项。注：PER1 只覆盖外部 DMA/HDMI，**不含 CPU 取指/取数**，CPU 侧只能用 A/B 反推。

## 提交热路径搬片上 + 几何缓存命中路径（2026-09-17 深夜，纯固件）

**每条命令都读改写、又被 ring 每 16 条命令一次的全 cache 冲刷反复写回 DDR 的簿记与计数**（`r_submitted/r_reclaimed/r_cleaned/r_base/blit_cmds/make_ticks/submit_ticks`，以及 `ring_present/ring_on`）已从 `.ddr_bss` 搬到**片上 `.bss`**；`visual_identity` 的 `VidGeom` 增存 `cx/cy/offset`，并把 `kit_visual_sprites` 的读取＋校验整体挪进「未命中」分支，**命中只碰 vidcache 一行**。同板同固件冻结 B@384：cpf 24.102→**22.703ms（−5.8%）**、fps 41.49→**44.05（+6.2%）**，其中搬片上＋命中不回读 −1.238ms、去掉每命令计时探针 −0.161ms；WORLD 与跨版本逐像素 0 差异，host 世界渲染回归的 commands/pixels 计数逐项不变。`prof_cmd`（`~` 键）**默认 0**，故 **wmake/wsub 默认报 0**，要这两项先按一次 `~`。应用 4,516,108B、CRC32=2177112646，`bss_end=f900cf10`（片上 bss 只余 **240B**）。下一步候选：`vidcache`(3584B) 仍在 DDR，受 1224B 限制需瘦身（`dv/ru` 恒 0）或按 28 类敌人做紧凑密集索引；wshad/wbody 仍 6.92/11.59ms（提交路径 + 每 16 条一次整 cache 冲刷）；引擎硬底 se1+se2+se4+se5≈18.4ms。未写 Flash、未提交/推送。

## 排序键缓存 sort_kc（2026-09-17 晚，纯固件）

世界实体排序的两趟 9 位基数排序原先每趟都重新调 `entity_y()` 取深度（每元素每帧 4 次大跨步读）。改为剔除阶段算一次 18 位键、随 id 用乒乓数组 `skey0/skey1` 搬过两趟，并去掉剔除循环里对全局 `keys[n]` 的「写后回读」（全局存储编译器不做 CSE）。诊断键 `]`（空闲键；勿用 `,`），阶段报告新增 `skc=`；`sort_kc` 在 `.ddr_bss`（NOLOAD），默认值必须在启动代码显式赋值。同板同固件冻结 demo B@384（各 8 稳态块平均，最终固件 `logs/ab3_skc_{off,on}.log`）：wsort 2.017→**1.515ms（−24.9%）**、cpf 24.539→**24.102ms**、fps 40.75→**41.49（+1.8%）**，wshad/wbody/wmake/wsub/wproj 逐项不变；暂停冻结态抓帧 **WORLD 0 差异**（仅 HUD 帧率数字字形 25 像素，读数本身 41/40）。**做开关 A/B 必须先读报告里的开关值再分段采样**：第一版中间固件开机报告 `skc=0`，而 ELF 里 `main` 确实写了 1（`0x80ad70: sw a5,-812(a4) # sort_kc`），是一个杂散 UART RX 字节命中了 `]` 分支；同理 `nen` 会读出 329/337/384，判断场景是否一致要看阶段计数与抓帧。另两条路已用硬证据否掉，不要再投入：①黑色阴影提前到排序期间提交**不逐位等价**——`rtl/pixel_operator.v` 用无舍入的嵌套 `floor(n/255)`，不同 alpha 叠加次序可差 ±1（死亡阴影 alpha 逐帧变、slow/freeze 画彩色光环）；②`draw_hud` 不存在可删的「重复 CPU 文字 pass」——`draw_text` 首行 `if(!ui_text)return;`、`rect/sprite_data/transformed` 是 `if(ui_text)return;`，故 pass1 只画 DMA 几何、pass2 只画文字，`@` 键跳过 GPU 字形后 HUD 文字整体消失即为证。当前瓶颈：wsort 1.515ms 里引擎仅 0.28ms（约 1.2ms 空等，候选①已否，只剩排序本体）；更大 CPU 块是 wbody 12.42/wshad 7.53（提交路径，16 项稀疏环每 16 条命令要发一次全 D-cache 冲刷，本核只译出整 cache 的 `0x500f`）；引擎硬底 se1+se2+se4+se5≈18.4ms≈54fps。应用 4,515,692B、CRC32=2700300438、sha256=9e8f6e5fc1d805b7c63b9c484d2816ad…，`hot_end=f9009248`/`bss_end=f900ca98`/`ddr_bss_end=00cfdec0`；bit 未动、未写 Flash、未提交/推送，掉电回 09-15 15:23 旧 Flash。**未做**：L/I 场景 sort_kc A/B、九技能 12 板 32 位矩阵、180s 压力。

**同轮修好主机回归、必须知道**：`test_world_render`（唯一覆盖 `render.c` 的主机测试）自 noMidFence 轮起就链不上（缺 `no_midfence`/`blit_sample`/`blit_cmds` 桩与 `firmware/locale/font_zh.c`），失败会**中断整轮 `test_kit.py`**，所以那段时间「主机测试 PASS」的说法对这个测试不成立。已补桩与源列表，并在 WSL 跑通：`wsl -e bash -lc "cd /mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi && python3 scripts/test_kit.py"`（Windows 本机 MinGW 无 asan/ubsan 运行库、无 `sys/mman.h`，跑不了），ASan+UBSan 严格模式 EXIT=0 全过。恢复后 UBSan 抓出两处**负数左移 UB**（`render.c` 视觉缓存快路径、`affine.c` identity 分支的 `dx<<8`/`dy<<8`），已改等值 `*256`；板上跨版本抓帧世界区 230,400 像素 0 差异。一次性枚举全部 UB：`scripts/_ubsan_scan.sh`。

## 两在途读流水线 RDP2（2026-09-16）

三层把读通道从「单在途突发」改为最多两笔在途：`axi_read_mux` 参数 `DEPTH=2`（DEPTH=1 退回串行）、`axi_bridge_128` 读侧 `NCTX=2`（第二占用槽必须用 `ctx2=qh^1`，不能用分配尾指针 qt——两槽占满时 qt 回绕成 qh 会让第二笔宽 AR 等头退役才发出）、`blit_dma` 仿射背景读 2 槽 FIFO（分配 bg_at/发行 bg_ac/接收 bg_rc 三游标 0/1 翻转锁步，同 AXI ID 保序）。门控：cfg_flags **bit11=2048 为正向使能**（与 bit9/bit10「能力缺失才置位」相反），0=严格单在途做 A/B。能力寄存器 **0xa8='RDP2'=0x52445032**，固件 `read_pipe2` 探测、`-` 键同板切换、阶段报告 `rdp2=`。

**关键坑（本轮挂死根因）**：能力寄存器地址必须 4 字节对齐。最初误用 0xa5（0xa5&3=1），blit_queue 的 `pslverror` 对 `paddr[1:0]!=0` 回 SLVERROR，CPU 在 `blit_queue_init()` 读到该地址时数据总线报错卡死（JTAG halt/mdw 全部无输出，是总线级卡死而非固件循环）。面包屑定位停在该读；改到对齐的 0xa8 后正常。新增任何 APB 能力寄存器只能取 4 对齐地址；且 CPU 侧实例是 blit_queue（包裹 blit_dma），能力签名要同时在 blit_queue 本地 case 与 blit_dma case 各放一份（enable 前透传内层、enable 后由 blit_queue 截获）。

实测（同板同固件 `-` 开关，新 bit 2026/9/16 01:55）：B 固定 384 敌人，ON 稳定 36、OFF 稳定 35 FPS（+2.9%），两段 ON/OFF 重复一致；I 固定 256，ON=OFF=37（无收益）。机理：PER1 `p0a producer_buffer_wait` 降约 22%（两槽让行块生产者少等），但 `p15 shared_read_gap` 不变——物理共享 DDR 读通道本就串行饱和，两在途只平滑引擎内部填充，消不掉 DRAM 延迟，故收益温和且场景相关。120 秒持续 B（rdp2 ON）73 报告、帧率 35..36、underflow/axi_errors/FAIL/logic_clamps 全 0。像素：B（ON/OFF/再 ON 三帧）与 I（ON/OFF）暂停冻结态各 921600B 逐字节 0 差异（`logs/audit/`）；仿真 tb_mux2/tb_bridge2/tb_affine_bridge(PIPE=0 cycles=470467 inflight=1；PIPE=1 cycles=470735 inflight=2 wide_early_wait=512) 全绿、50 黄金帧零差异。资源 Memory 252/256、XLR 46129/60800(75.87%)、DSP23，最差 setup +0.338ns/hold +0.026ns，CPU 仍 100MHz。**未做**：L 场景 A/B、九技能完整 12 板形式化像素矩阵（读数据路径与模式无关，已由 B/I+仿真覆盖，但不能宣称 12 板全过）；未写 Flash、未提交/推送，掉电回 15:23 旧 Flash。

## 世界渲染去除中途 fence（noMidFence，2026-09-16，纯固件）

`draw_world` 地形后、实体后原本各有一次显式 `blit_fence()`，会排空 16 项有序队列并阻塞 CPU。队列严格串行保序（blit_queue.v 仅在 Q_IDLE、上一条命令 done 并结算后才 pop 下一条），跨命令 WAR（阴影/实体背景读晚于地形/前序写回）由命令顺序保证，中途 fence 对画面非必需。新增非阻塞 `blit_sample()`（只按 0x60 结算 eng_cycles 阶段账，不排空；tile_recording/无队列直接返回），全局 `no_midfence=1` 默认开，诊断键 `.` 切换、报告 `noMidFence=`。同板三段 A/B（RDP2 ON、B@384，`logs/ab_mf3.log`）：FPS 中位 36.03→37.00、cpf 27.08→26.49ms、world 24.98→24.39、cpu 9.07→8.47，p00/p05/p15/p03/p0a 等硬件计数全部不变（纯 CPU 调度收益）。暂停态抓帧 `logs/audit/mf_{on,off}.bgra`：世界区 y≥44 共 230,400 像素 0 差异，仅 HUD 帧率数字字形 15 像素（36/37 读数）。**坑：切换键不能用 `,`（被 dev.py `--keys` 的逗号分隔吞掉）；`--keys` 只在 `--observe` 窗口内发送，`--run-seconds` 不发键。** alpha 阈值化对 demo B 的 kit 32×32/48×48 敌人无效（每行真半透明），仅 PSB 高清角色受益但非主力；零差异+立即模式+不做 tile 下背景读/写请求数是几何硬下限，p15 为物理墙。

## DDR 行流水线与逻辑解耦（2026-09-15）

在宝石缓存/紧凑队列基础上，新增独立的仿射采样器与背景读行调度，复用四组行块；0xa0=BGP1、flags[10] 串行对照，Z 切换，`bg_pipe` 报告。正常默认开启，旧硬件能力探测后保持兼容。单个AXI读突发仍有序排空，所有绘制完成仍等真实 B，不跨命令缓存可变背景。

逻辑使用 CLINT 的60Hz固定时间步，每次绘制前推进0..8步，保留余数；开始/恢复/重开重建基准，暂停/升级/宝箱不追赶游戏时间，字符方向脉冲只消耗一次。`logic_ticks` 与 `logic_clamps` 分别记录调用和133ms追赶窗口限幅；持续极慢绘制仍有此上限。最终新硬件/新固件180秒N验证通过：83报告，28个相邻RUN区间绘制23.10FPS时逻辑59.97Hz，全部报告限幅0、欠载/AXI0；最多334敌人/512掉落/106投射物。每绘制帧逻辑16.53ms、世界22.95ms、HUD3.74ms；现在每绘制帧执行多个逻辑步，动态N不能与旧版一步一帧记录直接算A/B。固定 B/L/I 的冻结规则保留。

同板同固件Z对照：B 33.2717→34.6471FPS（+4.1338%），L 37.5000→38.7097（+3.2258%），I 32.7571→33.6449（+2.7103%）。12张B/L/I/九技能完整ARGB审计均0。主机与RTL长读延迟、共享仲裁、反压、错误排空/恢复验证通过。计数重叠不能相加，读请求仍短小，仍非全程60FPS。

最终硬件RAM225/256、LUT26495、FF25204，最小setup+0.286ns/hold+0.026ns，core_clk100MHz setup+2.186ns，map/interface/pnr/pgm全PASS。应用4503960B、CRC32=3180441557；hot_end=f9008a28、bss_end=f900c988、ddr_bss_end=00c9b080，OCR热点/状态余1656B，仍64KiB；纹理小槽已恢复8个。镜像/读回哈希 `logs/latency_images.json`、`logs/latency_readback.json`；细节 `docs/ddr-latency-realtime.md`。新硬件及新固件已经JTAG/DDR上板；首次组合测试串口中断，独立重测完整180秒通过，采用logs/latency_final_N_retry_*结果。已恢复正常主菜单60FPS，8项自检/14报告通过，scene0/frame0/rx0、限幅/欠载/AXI0，COM22释放。最终状态以HANDOFF为准。本轮未写Flash，掉电仍启动15:23旧版本；未提交/推送。

## 边界与维护

- `docs/file-index.md`（2026-10-09 建）：逐文件 FRAS 索引，437 个手写文件每文件一行（F 职责/R 连读/A 契约/S 约束）+ 6 个树级条目（vendor/ip/docs_history/qb 原版）；完整性由 `logs/_fi_check.py` 核对（现 MISSING 0/EXTRA 0）。维护：改文件职责/接口/约束同步改行，增删文件加行/删行；纯重跑生成脚本不改行；与本文件冲突时以本文件最新节为准并回改索引。

- 用户要求优化 FPGA、还原 Survivors Roguelike Kit 1.7，追加中文、Flash→DDR、64 KiB OCR 热点和电脑直接下载 DDR；最新反馈敌人扫描感、拖尾随技能尺寸、视口伤害、奖励频率、全局无限成长；已实现用户选择的31波后无尽，角色原有上限不变，实测以HANDOFF为准。
- **只改 C/翻译/素材时，绝不综合布线。** 使用 `scripts/dev.py`。仅 RTL/IP/引脚/时钟或配置内启动器改变才运行 FPGA flow。
- OCR 当前为用户通过官方 IP Generate 的 65536 B。2026-09-15 用户追加授权：资源不足时可缩到 32 KiB，并尝试片上渲染以减少 DDR 依赖；这是可选优化，不代表已改为 32 KiB。若采用仍须官方 IP 生成，并同步修改启动/链接/邮箱/JTAG 地址；不手改厂商 netlist、不手写 CPU。普通读写修复、既定上板及 Flash 固化继续自主完成。
- 大量用户原有 BSP/IP/RTL 改动必须保留；不 reset、擅自提交或推送。main 分支，private 远端 `nbstarhkc/QianSai_RISC-V_FPGA`。
- 架构、构建/烧录步骤、地址、完成度或验证结论变化时，同次更新 AGENTS、README、HANDOFF；区分实测与未测。不把短测60fps外推至全程。

## 架构 / 地址

- Ti60F225，Sapphire RV32IM 100MHz，OCR64KiB，I/D cache各4KiB。
- HDMI1280×720@60：H1650/V750，27MHz参考→74.25MHz像素/371.25MHz半速LVDS。640×360 ARGB8888源帧，2×放大；BUF3配置使用DDR三缓冲。
- FB0=`0x100000`、FB1=`0x200000`、FB2=`0x400000`，各`0xe1000`B，stride2560。最多一个待呈现帧，消隐期切换；绘制缓冲不得是前帧或待呈现帧。
- 原Fill/Copy/Blend DMA范围`[0x100000,0x500000)`；**AFF1/op4还可读DDR应用`[0x800000,0xd00000)`，写仍限DMA窗口**，不允许源目的重叠。
- 16项有序队列、48KiB纹理缓存（8×1024像素小槽+1×4096像素大槽）、Q16.16逆矩阵采样、RGBA乘色/RGB饱和加亮、透明块跳过与二值alpha免背景读；32→128 AXI桥和扫描优先仲裁保留。细节/寄存器见 `docs/affine-engine.md`。
- 应用链接在DDR`0x800000`起5MiB，普通代码/图集/动画/字库/大数组留DDR；固定热点启动时复制OCR。不是OCR缺页/MMU方案；DDR取指由硬件I-cache补充。
- OCR：boot`f9000000..0bff`、boot stack`0c00..0fff`、reload`1000..1fff`、热点/状态`2000..cfff`（44KiB）、栈`d000..fdff`，栈顶`f900fdc0`，邮箱`f900fe00`。禁止旧`f901...`地址。
- 当前镜像/热点/状态地址见HANDOFF及最终map；上一轮growth为f90085f8/f900c548，不能套用于本轮新增渲染代码。**以最终map/layout为准**，保留链接ASSERT，不靠扩大RAM解决超限。
- 当前应用约4.50MB，boot1584B。新背景预合成纹理0x3a0000..0x3dffff（256KiB），静态基础图集404224B，旧镜像上传合计581376B，位于`0x300000..0x38deff`；自检暂存`0x320000/0x330000`先用，之后上传图集。角色帧/新增特效直接采样DDR，不再复制到`0x3fc000`。
- Flash JEDEC **EF6017**、Winbond8MiB；配置+启动器在0，应用32B头+bin在`0x200000`，存档最后8KiB `0x7fe000..0x7fffff`不能覆盖。

## 构建 / 上板

Windows：`EFINITY_HOME=E:\Efinity`，`EFINITY_RISCV_TOOLCHAIN=E:\RISCV\toolchain\bin`；COM22，230400/8N1。Efinity Python必须先`call E:\Efinity\bin\setup.bat`。WSL经`cmd.exe /d /c`调用；复杂Python写脚本，不拼带反引号的命令。

- `scripts/dev.py --boot --observe 25`：编C→JTAG DDR下载→完整读回→清D/I cache→启动。不综合、不写Flash。4.43MB实测编译5.2秒、下载+读回111.4秒；随镜像尺寸变化。
- `--no-build`仍下载；`--attach`才是不下载。`--grab --out ...bmp`在发送/观察后抓图，另存`.audit.log`；普通UART落`logs/dev_uart.log`，后续调用会覆盖，重要测试须复制。
- `scripts/build_firmware.cmd --init`仅刷新tiny bootloader的三处64KiB RAM初值。`scripts/build_fpga.cmd`才执行map/interface/pnr/pgm。IP重新Generate后先刷新boot初值。
- `scripts/run_on_board.py`只下载当前bit并检查UART，默认COM22。DDR应用无需早于bit；检查的是RTL/boot源码与RAM初值。
- `scripts/verify_flash_boot.py`默认仅应用；仅将来改RTL/配置启动器才加`--configuration`更新配置；上一轮只改C仅写应用；当前用户追加授权继续FPGA并行优化，若采用RTL修改且实测通过则同步更新配置。分区备份、写入、独立读回，再恢复JTAG游戏配置，检查Flash→DDR→OCR、CRC路径、8项ST和10报告。
- Efinity可能打印ERROR/aborting但退出码仍0，`flash_image.py`必须同时检查输出与写入成功标记，独立读回不可省略。EF6017已无写保护仍在重复状态写入时WEL超时，可用`--unchanged-status-guard`：只在状态一致且非忙时，清WEL并复核SR1/SR2后跳过重复状态写。厂商文件不变，实际保护变化仍走原流程。失败也保留UART日志。
- 通过JTAG Bridge写Flash，不用未连线的FTDI直连SPI。CRESET未接FTDI，**JTAG恢复后Flash启动不等于物理断电/按键冷启动**。
- COM22同一时刻只交给一个控制/验证进程。测试结束释放；用户双击`Play.bat`游玩。
- Efinity GUI曾重新保存旧XML源列表；`blit_dma.v`含带guard的两个新增RTL文件，即使GUI旧列表仍可编译。不要移除这些include却遗漏工程文件。

## 游戏 / 视觉

- `kit/runtime.c`为无MMIO/无堆、60Hz固定步长的Q24.8机制。9主动、14被动、28敌人、31波、3角色，6+6、奖励/进化、掉落和结算；两项源选关同为Stage1/Map1。
- 容量：384敌人、192投射物、512掉落、48伤害弹字、512独立死亡动画。满敌人保留pending，不通过删波次伪造FPS。
- 正常开机无敌/自动移动关闭；G/O仅测试。方向协议`'*'+4bit mask`，菜单用上升沿。F确认，Q暂停/返回，R重开。暂停菜单可选择返回主菜单，另确认并保存本局金币；升级/宝箱Q不得丢奖励。
- 中文105条、218字/6976B，16×16文泉驿字库在DDR。`locale/zh_CN.json`和`scripts/build_font.py`，显式UTF8读写。原MIT和字体Apache2许可声明保留，旧GPL Demo素材不并回。
- 三角色Idle/Run各8帧、64×64、786432B由PSB骨骼蒙皮烘焙；尚未与Unity逐帧校准。
- `scripts/export_kit_effects.py`生成技能层级、颜色、材质参数、18帧死亡溶解、物件溶解、阴影/光圈及透明包围盒，数据3,152,244B留DDR。N为8分钟/96级满技能/512掉落后期诊断，V为九技能展示，B为冻结384敌人场景，U为缓存/强制重读，J为三缓冲/阻塞呈现对比，R退出诊断回正式战斗。
- 敌人已取消逐列剪切，整张精灵按整数像素最多±1像素起伏，低速保留朝向，死亡也对齐整像素，阴影按用户反馈改为脚底锚定的透明轮廓柔边投影+接触阴影，每张≤1024像素，地面层先于所有实体，拖尾最长0.2秒/三张真实图案残影，按历史朝向、释放尺寸缩小并alpha≤88渐隐，绘于实体之前；放射火球向外飞是原行为，环绕法书出生即定位轨道；最近邻采样与RGBA8不等于Unity tight mesh/HDR/滤波。未引用的DistortedSprite/Trail Shader不凭空套入技能。
- 缺失GUID `a86470a33a6bf42c4b3595704624658b`同时影响经验宝石和物件阴影，明确使用替代图。音频输出仍未接。
- 存档金币/解锁/14永久属性，128×64B追加记录、双4KiB扇区、CRC32，仅菜单/结算写；存档电源中断与回绕仍未实测。

## 验证 / 已知坑

- 最新队列紧凑存储硬件map/interface/pnr/pgm全PASS，RAM225/256、LUT25867、FF25167，最小setup+0.292ns、hold+0.026ns；CPU100MHz setup+2.292ns。仍不能凭时序余量直接改SoC时钟。
- 仿真：44个affine黄金场景、48个含宽度桥黄金场景、1024组桥读（4lane×1..256拍）PASS；旧Fill/Copy/Blend、队列顺序/依赖/回绕/反压PASS。旧独立`tb_mux`问题不在本轮，不能称所有历史TB都通过。
- 主机`python3 scripts/test_kit.py` ASan/UBSan PASS：矩阵/方向/裁剪/乘加色、视觉生命周期/冻结/朝向/拖尾尺寸、9技能满级伤害、28类全局64位成长、视口伤害/保底/满掉落池、31波进入无尽及pending。UBSan使用`-fno-sanitize-recover=all`；初次向量溢出失败日志保留，修复后完整通过。主机模拟和加速边界检查不是完整12分钟实机游玩。
- 最新九技能板图完整32位像素审计均0，`logs/frames/orbit2_scan4_0?_*.audit.log`；总览`orbit2_scan4_all_skills.png`。RGB332回传图不是显示器实拍，也不是原始ARGB色深。
- 重要修复：宽度桥长读索引原来在第32个宽字回绕，导致未对齐长纹理预取卡住。复现`affine_bridge_before_fix.log`，修复`affine_bridge_read.log`和`affine_bridge_rtl.log`。
- FPGA DMA/CPU cache不一致：CPU读DMA结果、写给DMA的数据必须按fence+`sync_cache()`（0x500f）。CPU/JTAG改纹理后另需使纹理缓存失效；应用启动第一条op4自动清全部cache。UI先完成DMA，再清cache写CPU字形。
- 2048B UART TX环在VBlank发送，所有工作/报告开销计入真实fdrop；抓图阻塞造成丢帧要标明，不能隐藏。
- CPU不支持mcycle，使用CLINT`SYSTEM_CLINT_CTRL+0xbff8`。三角表128项，256相位右移1后索引。

- 阴影最终全色深板图 `logs/frames/shadow_rgb.png`，由 `scripts/capture_frame_jtag.py` 短暂停CPU读前帧得到RGB888；与低色深UART图分清。仅在性能测量之外运行，不能与其他上板工具并行。

- Flash现有版本（2026-09-15 15:23验证；早于本轮宝石/队列优化）：配置918,672B写于0，应用4,502,532B（含头4,502,564B，CRC32=606545785）写于0x200000；两分区均备份、写入并独立读回一致，末尾8KiB存档未写。`logs/flash_20260915_151822/`、`logs/orbit2_scan4_flash_boot_uart.log`、`logs/orbit2_scan4_flash_result.json`：Flash→DDR→OCR、CRC、8项自检、10组完整报告通过，欠载/AXI均0。中文主菜单scene0/frame0/rx0、60FPS，BUF3/GPU文字/四组绘图行块/四行扫描启用，诊断关闭，COM22已释放。存档金币20157、解锁7（3角色）；boot1584B未改。使用`--unchanged-status-guard`，SHA256见`logs/orbit2_verified_images.json`，独立读回SHA见`logs/orbit2_scan4_flash_readback.json`。物理断电冷启动未测。

- 2026-09-14用户明确授权“上传云端”：本版源码提交/推送至origin/main，并将已验证的镜像、截图、日志归档为同一私有仓库的v2026.09.14-affine发布附件。此授权不自动扩大为未来无关改动的推送。

- 新呈现协议、分段计时和数字链路证据见 `docs/triple-buffer.md`。`V(0x24)=BUF3` 才启用第三帧；旧配置自动双缓冲。抓图前必须 `present_wait()`，然后审计最新已显示帧。`cpu`旧字段含等待，不代表CPU忙时。

- 2026-09-15 DDR优化：PER1计数器0xf8100200；半透明背景预读/采样重叠，写桥65×144bit寄存器收满突发再128位连续写，FAST_FILL描述符直接生成宽颜色。读/写失败先排空，禁止提前done；所有图形仍等真实DDR B响应。
- HDMI扫描每帧360源行，消隐第0行只读一次，5×512B/行；旧版373行重复读取已修。640×360 ARGB/720p60、扫描优先、三缓冲和cache维护继续保留。
- H切GPU/CPU文字，GPU默认开；字体启动展开233984B到DDR BSS，中文位图/颜色不变。字体展开无需综合，CPU OCR没有缩小。完整帧仍存DDR，不宣称彻底绕开DDR。
- 最新仿真/九技能审计：ddr_final_affine/stream/read/queue及ddr_scan_candidate日志，50黄金帧+48直接填充边界、错误排空恢复、1024读/1024写、10137600视频像素；ddr_gallery_board九技能+ddr_text_stress审计0。旧tb_mux仍未纳入，不称全部历史TB通过。

## 本轮游戏规则与验证（2026-09-15）

- **全局从开局成长**：每30游戏秒令n=floor(frame/1800)，所有28种敌人的生命倍率=(100+25n+5n²)/100、攻击倍率=(100+8n)/100，向上取整。已生成/屏幕外/普通/精英/Boss统一升级，保留已受伤害量；新生成直接使用当前强度。HP为uint64，KEnemy重排后仍32B×384=12KiB OCR，没有玩法上的成长封顶。技能/被动/永久强化上限不变。
- 原31波后12分钟进入无尽，每秒8敌人，满384保留pending，不自动胜利。HUD有敌人等级/无尽，分钟不在100回绕。
- 只对中心在游戏视口内的敌人索敌/伤害：x∈[0,640)、y∈[40,324)，相对摄像机。碰撞、灼烧、随机打击、连锁和物件破坏统一限制；屏幕外敌人仍移动/生成。
- 保留Boss宝箱，另每100击杀保底，或45游戏秒且至少10击杀时在下一击杀处生成；每35击杀补给。附近物件初始6件，每8秒补1件，可见最多6件。经验占满512槽时合并经验给奖励腾位；全非经验槽仍受有限容量约束。
- 上一轮growth的180秒N诊断：稳定战斗60报告30.47FPS（23.38～46.75），最多360活敌人，敌人及死亡图像合计283次绘制/帧的报告峰值，512掉落，underflow/AXI0。世界22.42ms含拖尾5.71ms，逻辑6.64ms/HUD3.70ms，仍有后期瓶颈。不是旧实玩或固定384的同场景A/B；旧硬件收益见`docs/history/handoff-ddr-20260915.md`。
- 无尽板测：N诊断暂停后只将kg.frame从28800改为43140，恢复后到44146，31波标记/敌人等级25/endless1，15条无尽战斗报告、无错误。属于加速边界检查，不是从开局12分钟的实机游玩。`logs/growth_boundary_uart.json`。
- 新九技能及后期奖励界面审计0差异；主机动画重建`logs/frames/enemy_motion_comparison.gif`不是HDMI录像。扫描感修复针对已发现的逐列剪切，实际显示器观感仍待用户反馈。
- 上一轮growth未改RTL/IP。最新轮用户追加FPGA并行优化，修改blit_dma/blit_queue为四组行缓冲，已通过综合布线；新程序/新硬件最终验证及固化状态见HANDOFF。未提交/推送。

## 当前环绕/雷击/并行优化

- 法书持续维持同一组，共用相位按数量均分，重放只更新数据，避免独立多圈重叠引起2/4交替和60/120夹角；升级/进化下一逻辑帧调整。满槽保留已有法书并重试补齐。放射火球仍外飞，出射方向均分整圆。角色与敌人的此前上限/成长规则保留。
- 雷击渲染按每4源行的实际alpha范围切片，精确保留原逆矩阵和不重叠目的行；黄金软件仍整图绘制。E对比提交方式，L固定256敌人+12雷击；`verify_render_benchmark.py`。
- 四组行块各256像素、前景/背景分别存储，采样/读提前与前面写出并行。flags[9]=1限制两组，Y可同硬件A/B；0x9c=PIPE4。所有完成仍等待真实B回应，错误先排空。CPU OCR保留64KiB。
- `build_scene_assets.py`生成草地索引纹理及雷击范围；background64KiB素材启动扩256KiB到0x3a0000，FPGA复制。每次更新雷击原图后要重新运行此脚本。视觉、资源、时序及测量边界见`docs/render-pipeline.md`。

- 当前扫描缓存为八行、提前七源行约311us预取，DDR 忙时继续排队请求；视频0x28为最长入队到完成周期、0x2c为行数。每帧仍只取360行，消隐0..6各一次。先前两行/四行模式在热加载或 rRootage 建关下会欠载，最新八行验证见本文件开头与 HANDOFF。

- 上一轮四行扫描版固定雷击精确分段34.5489→38.6923FPS（+11.9928%），四/两组绘图行块同硬件收益0.42%～0.68%，不相加；180秒N后期72稳定战斗报告31.7297FPS（26.4706～46.1538）、最多306敌人/512掉落/104投射物，世界21.344ms/逻辑6.480ms/拖尾3.513ms，欠载/AXI0。20次切场景47报告零错误，最长取行66.88us；整批累计70.71us。应用4502532B，hot_end f90087c0、bss_end f900c718、ddr_bss_end 00c9ab00，热点/状态余2280B。最新综合资源与固化以HANDOFF为准。

## 上一轮：宝石缓存与队列压缩（2026-09-15）

XP 宝石改用现有纹理缓存和二值 alpha 免背景读，直接生成整数平移矩阵；I 固定 256 敌人＋512 宝石，K 切换缓存，默认开启。最终硬件同帧开关 27.6923→34.2857 FPS（+23.8095%）；1248 个实际渲染器全帧主机对比和板图审计通过。

16 项命令队列改为 512×32 位同步 RAM，快照 20 字后逐字写入，连续提交遵守 APB PREADY，顶层已接通；完成仍等待全部命令和真实 DDR B。队列 RAM32→2，整板 RAM255→225 / 256，LUT25867、FF25167、DSP23；map/interface/pnr/pgm 全 PASS，最小 setup +0.292ns / hold +0.026ns，core_clk setup +2.292ns。B/L/I 三种同固件新旧硬件 FPS 变化均不到 0.05%。

新硬件 20 次场景切换（45 报告）和 180 秒 N 压力测试通过，完整 B/L/I 板图审计为零，欠载/AXI 为零。N 有72条连续战斗报告，30.4333 FPS（26.2774～46.7532）、最多278敌人/512掉落；世界22.381ms、逻辑6.524ms、HUD3.881ms，动态负载不能与旧 N 算严格 A/B，仍非全程60FPS。

应用 4,503,272 B、CRC32=3198529626，hot_end=f9008988、bss_end=f900c8e0、ddr_bss_end=00c9adc0，热点/状态余1824B，OCR仍64KiB。该轮完成时 JTAG/DDR 运行上述两项优化后的版本，主菜单60FPS、COM22释放；该轮未写Flash，掉电后仍启动15:23旧版本。当前版本与运行状态以最新节及HANDOFF为准。未提交/推送。分步证据 `docs/performance-steps.md`、`logs/perf_step2_result.json`；镜像哈希 `logs/perf_step2_images.json`，可回退验证包 `logs/perf_step2_verified.tar.gz`。

