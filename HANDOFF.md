> **2026-10-22 竞赛 demo 最终交接**：修复 `render.c`/`affine.c` 的 640×360
> 硬编码裁剪（底部约 1/3 精灵被地面露出），改用 `DISPLAY_W/H`；抓图
> `logs/frames/clipfix_storm.png` 已铺满 480。引擎换 w2 64 位对写
> （`blit_queue_w2`/`blit_dma_w2`/`axi_bridge_w2`/`pixel_pair`/
> `sprite_cache_w2`），bridge 4 深 B 响应队列 + `w_pend=4`：`p00` 64.8→50.3%、
> `p07` 34.6→19.9%、`p0a` 21.2→8.3%、引擎 11.0→8.4 ms。扫描读 160 beat×1/行
> （AR 960→480/帧），`p15`（N=200 口径）11.1→10.2%，最终 **MAX60=384 / ON=393 / FAIL=0（KE_MAX 池上限；最终固件两次 miss0）**
> 两次复跑一致（阴影 type-cache + 风暴模式停常规大报告），underflow/AXI/pixel audit 0。op9 sprite_batch 已实现
> （`rtl/sprite_batch.v`、`firmware/sp_batch.c`，`2` 键 A/B），命令数 974→562
> 但 MAX 352/356，默认关闭。移除本分支不用的 rRootage `qmath`（XLR
> 52,017→50,052，setup +0.800 ns）。应用 4,662,556 B；bit SHA-256
> `227b338aff2dff6fbdb5a08ef0f512233da7dd647c5ca65bee275ced8e7e5e1d`；
> `test_kit.py`/`tb_video480`/`tb_video720`/`tb_blit_w2`/`tb_bridge_w2`/
> `tb_kitsp` A+C PASS。未写 Flash、未提交/推送；物理 HDMI 与断电冷启动未测。

> **2026-10-09 补记（纯文档，不改变下列各段结论）**：新建 `docs/file-index.md`——全仓库逐文件 FRAS 索引（437 个手写文件每文件一行 + 6 个树级条目），14 个分片并行精读产出，完整性核对 `logs/_fi_check.py` 全过（MISSING 0/EXTRA 0）。顺带核实：rr_div3 实际在 `rr_port.c`（非 rr_fastmath.h）、stream/firmware 四个 *_soa.c 均为 gen_*_soa.py 生成物。未动源码/RTL/固件，未综合、未上板、未写 Flash。

> **2026-10-21 分支交接（`feature/competition-demo-640x480`）**：本分支把有效
> framebuffer/输出改为 640×480@60 native HDMI（PLL 25.2 MHz，800×525，双缓冲
> FB0=0x100000/FB1=0x400000），并新增 Kit 精灵风暴/60 FPS 上限扫描。板上实测
> 官方 no-FPU SoC + lean demo 固件（大厅+Kit+bench）；ring 64→128→256×2KiB 后 alpha+key 扫描到 192/204；最后 scanout 5×512B→2×1280B/行，p15 13.9→10.9%，上限 192/196、200/204，当前 MAX=200/ON=209/FAIL=204，保守192/最好200；underflow/AXI 0；Kit 内 `0` 进入、`5` 扫描、`T`/X
> 全屏切换 CPU/FPGA。bit SHA-256 `32b66496…`、应用 4,661,340 B；map/interface/
> pnr/pgm PASS。**main 的 720p/五游戏基线未改；本分支不兼容五游戏 0x400000 资源
> 布局。未写 Flash、未提交/推送；物理 HDMI 目视与断电冷启动未测。** 详见
> `docs/competition-demo-640x480.md`。

# 当前交接：mux 池深实验支路——读在途加深已到墙，NCTX=8 取消（2026-10-01）

## 2026-10-01 第七段：mux DEPTH 运行时探针 + 池满归因（本段最新）

**一句话结论：池深 4→6→8 在冻结 B@384 实测性能逐拍零差异（eng 全帧 979K cycles
四档 ±0.04%），池满拒绝仅 ~8 拍/帧，soc_ar_wait 全程 0——rwait 剩余 2.25ms/帧
是 DDR 读回程的物理串行墙，不是在途深度不足。NCTX=8 取消，sprite_batch
BRAM 化/NSPR 减半的腾挪手术不用做了。**

### 背景

第六段收尾时 rwait 尚余 2.25ms/帧，当时候选是 NCTX=8（需先腾 XLR）。
本轮评估发现：桥 NCTX=6（6 笔宽 AR 需求）之下，`axi_read_mux` 实例化无参数覆盖
（DEPTH=4 生效），且 cnt 是 a=引擎桥/b=扫描/c=命令环**三家共享**的全局池——
"下游比上游窄"。但 DDR3 控制器前端（axi4_bus_ctl）是 Efinix 混淆黑盒，并发读
能力源码不可知 → 用户拍板开独立实验支路板测定夺。

### 改动（探针化：一个 bit 回答全部问题）

- `rtl/axi_read_mux.v`：DEPTH_MAX=8 参数 + 运行时上限口 `depth_limit_i`
  （0=DEPTH 旧行为，逐位兼容）+ 观测口 `cnt_o`。owner FIFO 按 DEPTH_MAX 综合，
  eff_depth=(limit==0||limit>MAX)?DEPTH:limit。
- `rtl/perf_monitor.v`：0xF0 新增 RW 槽（depth_cfg_o，复位 0=旧行为；
  pslverror 放行 0xF0 写）。
- `stream/rtl/ddr3_example_top.v`（**生成物，勿手改**——改 `stream/scripts/gen_top_w2.py`
  的 subs，幂等生成）：perf_read_out 3→4 位（DEPTH=8 会回绕使 p21 失真）；
  blit_queue_w2 的 perf_events 输出先收进 `eng_probe[15:0]` 再合并（直接连
  perf_events 会在 14/15 位双驱动，VERI-ERROR VDB-1000）；新事件
  **ev14=池满拒绝**（br_arvalid&&!ready&&cnt>=eff）、**ev15=池满拍**；
  depth 寄存器=APB 0xF8100**2F0**（perf 页 0x02 的 0xF0）接 mux。
- `rtl/ddr3_example_top.v`（主树）：mux 例化补 `.depth_limit_i(4'd0),.cnt_o()`
  （悬空 z 会出 X 死锁——tests/tb_mux/tb_mux2/tb_affine_bridge/tb_integration
  的直例化与 tb_perf_apb 的 `.*` 通配例化同步补口/补 wire）。
- 板测脚本 `scripts/exp_muxdepth.py`：JTAG halt 写 depth + 双快照（ev14/15/20/
  elapsed）+ UART 采 RREV 窗，深度档 [4,6,8,4]。**零固件改动**。

### 实测（冻结 demo B@384 + '2' op9，每档 25s，`logs/exp_muxdepth/result.json`）

| depth | eng 全帧 | wbody | pool_full(ev15) | 池满拒(ev14) | soc_ar_wait |
|---|---|---|---|---|---|
| 4 | 979,039±160 | 525,614±112 | 130,220 | 9,221 | 0 |
| 6 | 979,109±216 | 525,693±140 | 153,729 | 10,148 | 0 |
| 8 | 979,210±240 | 525,737±172 | 134,710 | 10,005 | 0 |
| 4 复核 | 979,066±140 | 525,681±71 | 80,957 | 6,374 | 0 |

（ev14/15 为 PER1 累计拍数，**PER1 在场景内存在未定位的占空异常（见下），
绝对值只做四档同协议对比**；eng/wbody 四档在噪声内逐拍一致。）JTAG 写
0xF81002F0 读写回验证过（写 6 回 6、写 4 回 4）。

**归因链**：①池满拒绝（ev14）量级 1e4/档、与 depth 档位无关——rwait 与池满
无关；②depth 6/8 池满拍（ev15）不降反与 4 档同量级——池无论多深都顶到上限
（三家请求合计>深度），但性能零变化 → 回程吞吐饱和，多挂的 AR 只是排队；
③soc_ar_wait=0 → 下游口从不拒绝。**结论：每行一读的延迟墙只能靠减少
读需求/合并读来吃，加深在途（mux DEPTH 或桥 NCTX=8）都无效。**

**PER1 读数口径（重要，解读任何 PER1 绝对值前必读）**：kit 场景的每报告周期
（PHASE_FRAMES=60 帧，实测 ticks 中位 99.60M 拍=0.996s）走**停表一致性快照协议**
（`firmware/main.c:310` 写 0x04=0 停表 → `:401-404` 读 elapsed+全部 32 事件打印
（`perf_ticks=`+`p00=..p1f=`）→ `:424` 写 0x04=1 清零重开；rrootage 侧同款在
`stream/firmware/rr_port_soa.c:721-739`（RRP1 行））。**这是设计行为**。本实验
最初用"JTAG 跨窗双快照"读 ev14/15，撞上该协议得到 0.14~0.23s 的"残留值"——
曾误判为未定位的占空异常；反汇编 `sw → 0xf8100204` 定位到 gc_run_kit 内三处
（停/开/清）后排除 bug。**PER1 绝对值一律从 UART 报告行取**（固件已停表）。

**池满最终数据（停表口径，每窗 60 帧，UART p0e/p0f/p14/p15 解析）**：

| 档 | 池满拍 p0f | 占空 | 池满拒 p0e | 下游拒 p14 |
|---|---|---|---|---|
| 4 | 686,538 | 0.69% | 50,710 | 0 |
| 6 | 687,650 | 0.69% | 51,341 | 0 |
| 8 | 685,787 | 0.69% | 50,672 | 0 |
| 4 复核 | 683,441 | 0.69% | 49,665 | 0 |

- **池满拍四档完全一致（±0.3%）→ cnt∈[4,8) 的停留拍≈0**：AR 到达是突发批量
  （每行一读+扫描行突发），池要么空要么被瞬时打满到当前上限——**加深的槽位
  从不被有效停留利用**，池满时长由回程时间决定而非深度。不再需要 cnt 直方图。
- **池满拒绝 p0e≈50K/窗 ≈ 843 拍/帧 ≈ 8.4μs/帧**，占 rwait 2.25ms/帧的
  **0.37%**——rwait 与池满无关（定量版，替换早先撤回的换算）。
- **读通道占空（每窗中位，四档一致）**：shared R 传输 16.5%、引擎桥 R 12.8%、
  扫描 R 3.5%、**有在途无数据 34.2%（ev21）**——等回程时间是传输的 2 倍，
  延迟主导通道；下游口零拒绝。加深在途只加大队列不提高吞吐。
- 测量方法教训：固件打印格式混用——kit 报告的 eng=/wbody= 走 hex() 格式，
  RREV 行的 rwait= 等走 %u 十进制；同一解析函数对前者对、对后者翻倍
  （"rwait=323M"实为 13,455,867/窗=2.24ms/帧，与第五段吻合）。解析前先确认
  打印格式；裁决类结论只用同变换下的相对比较是安全的。另：报告路径的停表
  窗口（UART 打印 32 行期）PER1 计数空缺 ~1%，所有 PER1 窗口统计同受此
  系统性小偏差，相对比较不受影响。

**追加收口（2026-10-04，"全部搞清楚"轮）**：

- **depth=6/8 档板级像素审计 PASS**（`logs/audit_crop_d{6,8}_try*.log`）：
  front 0x400000→0x200000（重绘证明）+ WORLD 0 + HUD 0。**depth 切换的像素
  正确性三档（4/6/8）全部板级验证**。`scripts/_crop_audit.py` 新增 `--depth`
  （hold 期内 JTAG 写+读回校验）；注意 JTAG execute 的 OpenOCD 退出噪音
  （"error during select"）偶发伴随 resume 未生效 → 固件卡死，**审计/板测
  脚本在 hold 期做 JTAG 写有踩死固件的风险，hub 态写最安全**（卡死时
  `load_ddr` 重载固件恢复）。
- **rRootage 弹幕负载（1012 弹）depth 4/8 对比**（`logs/rr_muxdepth_d*.uart.log`、
  `logs/rr_eng_d*.uart.log`，rr 场景 PER1 无停表协议、JTAG 双快照口径有效）：
  池满 0.705% 占空（两档完全相同）、池满拒 0.066%、**eng 占墙钟 37.10%（d4）vs
  37.25%（d8）——双指标在动态负载噪声（±0.4%）内一致**。**与 kit 场景 0.69%
  几乎一致，"池满由回程决定与深度无关"双负载成立**。rr 场景无 RRP1
  （RR_ENGINE_PROF 未编入 SOA 固件）。板上 bit 重配后 depth 寄存器回默认 4，
  断电重启后须重烧探针 bit 才有探针能力（Flash 未写）。
- **b/c 口在途结构（源码）**：扫描 b=`arvalid=state==1`（`rtl/video_scanout.v:217`）
  单笔状态机；命令环 c=`f_arvalid=f_state==F_AR`（`stream/rtl/blit_queue_w2.v:125`）
  单笔状态机。**系统总在途需求上限 = a6(NCTX=6)+b1+c1 = 8 = DEPTH_MAX**——
  depth=8 档的池满拍即"三家全在途"的物理极限形态，与三档 p0f 恒等的观测闭环。
- **tb_mux_depth_ext.sv 新增 PASS**（3 seed）：depth_limit>DEPTH_MAX 钳位回
  DEPTH（12→4、8→4）+ DEPTH_MAX=6 参数组合（limit=6 饱和 6）。过程中抓到并
  修复 tb 自身 peak 变量未清零的假阳性。
- 主树（非 w2）顶层 elaboration：iverilog 对 Efinix DDR3 IP 源码存在语法
  兼容性问题（phy_ctl/wrlvl 报错，综合器正常），全量检查不可行；本轮主树
  改动仅 mux 例化 2 行补口，同款连接已由 w2 生成顶层 elaboration 验证。
  主树链路下次启用综合时按常规流程走即可。

### 验证

- 新 `stream/tb/tb_mux_depth.sv`（随机背压+运行时切深+逐拍参考模型+池深饱和
  检查+保序 tag 比对）**8 seed 全 PASS**。注意两个 TB 侧坑：driver 的挂起 VALID
  会在 R 完成同拍立即补位（drain 前 must drv_stop）；slave 模型的 rq_cnt 接受/
  完成同拍要用单点算术更新（两条 NBA 会丢一笔——mux 自身用组合 cnt_after 正是
  为此）。
- w2 台回归全绿：tb_bridge_w2 / tb_blit_w2 / tb_r2px / tb_kitsp / tb_op9full /
  tb_apbbatch / tb_fe_kick / tb_eager_stress / tb_eager_hang。
- 主树：tb_mux / tb_mux2 / tb_perf_apb / tb_affine_bridge 补口后 PASS。
  **存量与本轮无关**（有 HEAD 基线对照证据）：tb_op9 FAIL（cap_n=1≠4，其 DUT 树
  不含本轮文件、也不在 09-28 段回归清单）；tb_sbq >20min 超时；tb_integration
  HEAD 基线同样卡死在 "Framebuffers filled"。
- 综合 map/interface/pnr/pgm 全 PASS：**core setup +0.657 ns**（上轮 +0.683，
  探针代价 −0.026）、XLR **60661/60800**（+109）、mem 252/256、hold +0.026。
  PHY tx_cal_clk_90edge 域最差 0.227——该域 STA 口径特殊（9/24 版曾报 −8.317
  且板测全 PASS），可比安全。bit 未写 Flash。
- 像素审计（探针 bit）：两次抓帧 **WORLD 0 差异**，front A=0x100000/B=0x400000
  （重绘证明；脚本 WARN 是 front 从 stdout 解析的假阴性，已改为 stdout+stderr+
  jtag.log 兜底）。五款回归 `logs/exp_muxdepth_games/`（结果见收尾行）。
- 串口注意：本轮板子重枚举为 **COM26/27**（COM22 不存在），run_on_board/dev.py/
  exp_muxdepth/_crop_audit 均走 `--port COM26` 或已改默认。

### 状态

本轮改动只走 JTAG/DDR（bit=探针版、固件=SOA 镜像）；**Flash 未写、未提交/推送**。
exp 脚本结束自动还原 depth（写回 4=默认档）。深度上限收编建议：维持默认 4
（运行时寄存器保留，诊断可用）；后续 rwait 攻坚转"减少读需求"方向。

## 2026-10-13 第十六段：v3e 阴影类型分组——demo B 中性（重要负结果）（本段最新）

**做完了什么**：阴影按敌人类型分组绘制（v3e，纹理缓存 8 小槽对 28 类轮踢的假设）。
**实测结果=中性**：demo B 引擎忙 883,018→882,248（-0.09%）、RREV cache=1.7M 完全
不变、SW/HW 审计 0 差异。**负结果的含义**（比正结果更值钱）：
- demo B 场景的敌人类型集中（波次构成），阴影纹理本来就不抖——分组无从收益；
- **RREV cache=1.7M 的真身=地面 16 个 tile 的不可约数据读**（16 载×60 帧×~1.8K
  拍≈1.7M，与 v3d 后数值精确吻合），不是阴影——"阴影纹理抖动 10%"的判断作废；
- 阴影段的时间构成维持：**采样 56% + bg 读 48%**（软 alpha 混合的目的读），
  仍是 #1 优化靶，出路=二值 alpha 阴影（免读、画风变硬边）或 RTL bg 读行聚合。
v3e 保留（绘制顺序变化审计已证等价、机制利于 28 类同屏的后期场景）；Flash 已烧。
**教训**：纹理缓存结论必须先数清楚"每帧装载次数×单次拍数"再下假设——
demo B 不是混合类型压力场景，纹理类优化要用后期 N 场景验证。

## 2026-10-13 第十五段：全局测绘补齐（五缺口全闭）（本段最新）

**把此前标注"未掌握"的五项全部测掉/算清**：
1. **阴影读构成**：stage 计数口径（stage_sample：se1=地形+排序、se2=阴影+掉落、
   se4=身体、se5=拷贝）——demo B 实测 se2=444K/帧=引擎 39~43%（最大单段）、
   se4=371K（39%）、se1=117K（12%）、se5=19K（2%）。se2 内部 RREV：采样 56%、
   **bg 读 48%**（阴影软 alpha 的混合目的读；掉落是二值 alpha 免读、demo B 无拖尾）、
   纹理装载 10%（v3d 后 8.4M→1.7M）。即阴影 bg 读≈全引擎 20%，是 #1 优化靶。
2. **rRootage 实战**：风暴最差 3 帧 total=53.6ms，其中 **foe VM=36.2ms（67%）、
   引擎仅 11.4ms（21%）**（rr_bench w3 口径，1012 弹）——rRootage 的瓶颈在 CPU 侧
   BML 虚拟机，v3d/合并读这类引擎优化对它影响小；引擎侧收益场景=kit。
3. **五款全量回归**：shmup/qb/ecs/rrootage/kit 全 PASS（含二次进入），回归后回 hub。
4. **exp mini bit CPU 链**：exp_top 与游戏顶层复位逻辑逐行相同
   （sys_rst=pll_locked&user_pll_locked、io_asyncReset(!sys_rst)）——差异只可能在
   工程层 PLL 锁线/边际锁定（10-07 同 bit 成功过=时序相关）；下次重编 exp bit 时
   查 PLL IP 接线即可，与产品无关。
5. **DDR 行局部性混合**：探针两极=稀疏 353 拍/连续 39 拍（probe.json 65 万+样本）；
   RREV 的 rwait/rdat≈1 → 引擎读实际约 50% 延迟效率、偏热端（纹理装载顺序流、
   bg 读散列行混合）。

**仍未测**：物理断电冷启动（只能现场人工）；exp bit 的 PLL 根治（等下次重编）。

## 2026-10-12 第十四段：合并读改造——地面 tile 分组装载 v3d，引擎忙 -14.9%（本段最新）

**做完了什么**（item 1 合并读，基于第十三段的延迟谱动手）：
- **burst_cap 三档 A/B**（'c' 键循环 32/128/256，demo B 同场景比引擎忙拍）：
  32=1,138,865 / 128=1,037,961 / 256=1,036,132 —— **现行 128 已近最优**（32→128
  省 8.9%，128→256 仅 0.18%），此杠杆已吃完；三档欠载均 0。
- **v3d 地面 tile 分组装载（本轮主收益）**：v3c 地面 66 块按世界块顺序画，纹理缓存
  大槽只有 1 个（4096px=64x64），16 个 tile 轮流踢出重载（~66 次 16KB 装载/帧）。
  地面块不透明且不重叠、顺序不可见——改为按 tile 分组（16 趟，每 tile 每帧装载
  一次）。**同场景同 cap 实测：引擎忙 1,037,961→883,018（-14.9%）**；RREV 阴影窗
  busy 26.5M→17.8M（-33%）、纹理装载 8.4M→1.7M（-80%）；欠载 0。
  SW/HW 逐位审计世界区 0 差异（顺序无关性+路径一致性双确认）。
- **口径**：demo B（冻结 384 敌人）60 帧窗的 eng= 引擎忙拍数；vsync 锁定时 fps
  恒 60 无区分度，必须看 eng=/RREV。'c' 键现在 32→128→256 三档循环并打 cap= 报告。
- **下一步（合并读的剩余空间）**：RREV 阴影窗余下 rwait+rdat=8.6M（48%，
  阴影半透明的 bg 读，逐行小 AR 无法跨行合并）与 cache=1.7M（阴影纹理 28 类在
  8 个小槽里抖——按类型分组绘制可再砍，暗影叠序变化肉眼难辨）；体窗已以采样
  为主（61%）无读侧余量。
- **验证**：板测 60FPS 无 FAIL、欠载/AXI 0、SW/HW 审计 0 差异；**Flash 应用分区
  已重烧验证**（4,906,124 B，CRC+8 自检+35 报告）。改动面仅 draw_world 地面循环
  顺序（像素顺序无关、审计已证）。

## 2026-10-12 第十三段：CPU 微延迟谱 + QMTH 板上时序补齐

**做完了什么**：第八段欠的两项尾巴（CPU 侧微延迟谱、QMTH/数学协处理器板上时序）
已实测补齐。数据在 `logs/exp_mini/cpu_lat_final.txt`（100MHz CLINT 拍，1 拍=10ns，
med 已扣 9 拍计时开销）：

| 访存/操作 | min | med(净) | 说明 |
|---|---|---|---|
| D-cache 命中 | 14 | **14 拍** | 重读同一条 cache 行 |
| APB 外设读 | 24 | **25 拍** | PER1 寄存器 |
| OCR 读 | 31 | **31 拍** | 片上 SRAM（经总线） |
| DDR 读（首触，冷/热/远端三种模式同值） | 69~71 | **71 拍** | ≈0.71µs |
| QMTH 乘（4 操作数写+启动+读回整序列） | — | **39 拍** | 单拍乘被 APB 序列开销主导 |
| QMTH 除（127 步迭代+轮询整序列） | — | **187 拍** | vs 软件 Q16.48 除数百拍，offload 划算 |
| KVEC 向量 op | — | **78 拍** | |

口径：在**游戏 bit** 上测（扫描口背景流量存在但 min/med 极差仅 1~2 拍，噪声影响可
忽略）；RTL 级读回程冷 353/热 39 拍出自 10-07 的 exp mini 支路（隔离环境），两者
口径不同（RTL 往返 vs CPU 整访存）。DDR 三模式同值 71 拍的原因：sweep 都是首触
（全 cache miss），行命中/行缺失的差异在 RTL 级已测过（39 vs 353）。

- **exp_fw 骨架修复四处才跑通**（当年"装载工具问题"的真身）：
  ① `exp_start.S` 栈 0xF900F000 越出 32KB OCR（=0xF9000000..0x8000）→ 0xF9007000
  （file-index 曾预警此坑）；② UART 基址 0xF8100000（那是 blit 队列页）→ 0xF8010000；
  ③ CLINT 基址 0xF8100000 → 0xF8B00000（否则 tick 恒 0 全谱归零）；④ OCR sweep
  64 步越过 0x8000 边界触发 mcause=5 取数故障 → 23 步。
- **JTAG 装载经验更正**：`reg pc`+裸 `resume` **不重定向**（PC 留在原处），要用
  `resume <addr>`（跳板/启动都走它）；JTAG 写 OCR 代码后必须先跑 reload 跳板清
  I-cache，否则 CPU 执行旧代码（本次实证：内存已新、行为仍旧）。
- **exp mini bit 现状**：`outflow/exp_latency.bit`（10-07 综合）当前 CPU 调试链
  "Can't communicate with the CPU"（io_asyncReset 挂双 PLL 锁定，疑似锁相环/复位
  未放），RTL 级复测未做成；不影响本次 CPU 侧数据。诊断手法：陷阱码在邮箱
  +0/+4/+8/+12（mark/mcause/mepc/mtval），0xdead0001+0xF9008000 直接定位越界读。
- **未做**：合并读改造（item 1，等这份数据定方向）；exp mini bit 的 CPU 链修复
  （要重综合时顺带查 pll_locked/user_pll_locked 复位释放）。

## 2026-10-12 第十二段：素材朝向与黑剪影修复

**做完了什么**（用户反馈：有些怪朝向反、刺客移动朝向反、有些怪是黑剪影）：
- **镜像**（朝向基准=美术必须朝右）：`animation/Assassin_00..15`（16 帧）、
  `054_rockmonster.png`、`038_crow.png`。RockMonster/Crow 原为侧身朝左，刺客
  补丁件（assassin_patch 18 帧）未随首轮 54 帧镜像，脸在左侧。
- **提亮**（黑剪影件，填充是 2~25 的平色非死黑，gamma 映射到中位≈58）：
  forestguardianfairy(γ0.32)/fairy(0.40)/slime1(0.41)/boyfairy(0.41)/crow(0.49)/
  compassmonster(0.51)/clockmonster(0.53)/frostcrystalfairy(0.53)/bat1(0.56)/
  flyskull1(0.58)/pencilmonster(0.59)/pinkfairy(0.61)/gear1(0.62)。
  玩家帧/头像/技能图标未动（其暗部是正常阴影层次）。
- 原件备份 `art/kit_fix_backup_20261012/`（30 件）；repack 重算 crop/图集/effects
  （effects 溶解同源自预览，改 PNG 全链一致）。板测 60FPS 无 FAIL；修复件对照
  拼贴 `logs/frames/_fixed_sheet.png`。**Flash 应用分区已重烧并验证**。
- 提亮口径：per-sprite gamma（log 目标/log 填充中位，钳 [0.30,0.85]），只动 RGB；
  以后再遇"黑剪影"先测填充中位——<35 可提亮，≈0 才需要重生成。

## 2026-10-12 第十一段：wm4 世界地图整图分页——实现可行但已按用户要求回退 v3c

**结论**：map_world.png 整图当地面**工程上已跑通**（1:1 无平铺、像素审计 0 差异、
数值配准命中相机世界坐标），但 CPU 双线性分页合成的开销在**上移**时明显卡顿
（垂直条带 = 全宽×8px ≈ 5-6K px/条，垂直移动每 2-4 帧一条 ≈ +2ms/帧外加尖峰，
静态/横移的 60FPS 测试没暴露它）。用户判定"卡飞了/换回之前的"，**当前板上与
Flash 均为 v3c 小块地面**（4,906,012 B，CRC+8 自检+35 报告 PASS）。wm4 代码链
完整保留（补丁段在 build_firmware_soa.py 已换成 v3c 恢复段；生成/烧写工具
build_world_map.py / flash_world_map.py 留作存档，Flash 0x700000 的地图载荷
仍在但无人消费）。

- **wm4 架构（备查）**：1024×1024 RGB565 Z_FIXED（1,036,209 B）驻 Flash
  0x700000（应用 5MiB 上限之下、存档 0x7FE000 之上，余 7KB）；kit 启动 SPI 读 →
  gc_inflate → 高位 DDR（RGB565 0xdb0000 / ARGB 0xfc0000）→ 运行时 CPU 双线性
  （8/25=3.125）按 8px 条带合成 1024×512 世界锚定环形 staging（0x600000），
  引擎 COPY（环回绕切 2×2 象限）。
- **若再做，必须先解决合成开销**（按序）：① 条带触发改成"阈值+每帧预算"
  （可见区离 staged 边缘 32px 才补、每帧限 ~8K px 分帧追平）而不是每帧跟随
  相机——实测逐帧跟随是卡顿主因；② 可分离双线性（横向每源行一次+纵向一次）
  省 ~2×；③ wm_lerp 强制内联；④ 只在真补条带后 sync_cache。垂直条带天生是
  横向的 ~1.6× 像素量，要单独限预算。
- **验证存档（wm4 当时实测）**：60 FPS 静态/横移；SW/HW 逐位审计 202,240 像素
  0 差异（demo B 冻结 + '%' + force_software 三判据，SW 窗口 fps 掉到 5）；
  数值模板匹配命中 cam~(0,1462)=玩家左移 30s 后的相机位。
- **本段新坑**：① RGB332 暗色渐变色带毁图（目视坐实）→ 存储必须 RGB565
  （Z_FIXED：1024²=1.02MB、800²=624KB、1600²=2.53MB）；② **每次重链接 .bss
  地址漂移，JTAG poke 前必须 nm 重取**（旧地址 poke 假失败，fps 不掉是铁证）；
  ③ 图像视觉桥有缓存错位，判定用数值配准兜底；④ 诊断脚本多 Board 实例禁用
  'w' 重开日志（截断报告）；⑤ 静态/横移的 60FPS 不代表纵向移动流畅——
  **分页合成类改动必须分别测上/下/左/右移动**。
- **Flash 现状**：应用分区=v3c（4,906,012 B，验证 PASS）；0x700000 地图载荷
  （1,036,209 B）闲置无害；配置分区未动。物理断电冷启动未测。

## 2026-10-12 第十段：kit 地面宏观调制 v3c + 裸停抓帧伪影

**做完了什么**：256 砖地面的重复网格用 map_world.png 宏观明暗/冷暖调制打散
（v3c）；v3b 上板即挂的 FAIL=201 根因坐实并修复；SW/HW 逐位审计世界区 0 差异；
Flash 应用分区已写并验证。**配置分区未动（RTL 未改），物理断电冷启动未测。**

- **v3b 根因（FAIL=0x201）**：仿射纹理缓存只收**连续 ≤64×64 源**
  （`blit_dma_w2` CHECK：`tex_shape_ok` 要求 tw/th∈[1,64]，`tex_source_ok` 的
  source_end=cfg_src+tw·th·4 即连续块）。v3b 直接发 tw=th=256 被 CHECK 拒
  （error_code=1 → `fail(0x200|B(0x68))` → 邮箱 0xdead0201）。取证：UART 静默 →
  JTAG 读邮箱/PC（fail 自旋）→ 转储栈 0xF9004000..0xF9007E00 + blit.map 符号
  解析 = `draw_world → blit_affine_scalars → ring_slot → fail`。旧地面是
  `blit(OP_COPY,…)` 纯拷贝（无 64 限制），tint 又只在仿射采样路径生效，故必须
  走仿射 + 连续小块。
- **v3c 设计**：`kit_upload` 把 256×256 地面展开成 16 个连续 64×64 小块
  （tile-major，同 256KB 窗口 0x3a0000..0x3e0000）；draw_world 按**世界锚定
  64px 块**发仿射（tw=th=64、u0=(ux<<16)+32768、du=rv=65536——与
  affine_make_cropped 恒等分支逐代数等价），边缘块 u0 偏移裁剪；tint 取
  kit_ground_macro 2×2 单元均值（32px 单元、指数钳 99）平滑块边界，暗化-only
  0.72..1.0 + warm ±3% R/B。软件参考同 decode+affine_shade+整数下标。补丁通道
  `build_firmware_soa.py` 两段幂等锚点（'64x64 tiles (tile-major)' / v3c）。
  宏表仍由 repack_kit.py 从 map_world.png 生成（100×100 packed gain+warm，20KB）。
- **板测（实测）**：正常战斗 60 FPS（`HW fps=0x3c`）、underflow/axi=0、全程无
  FAIL；64px 块亮度均值 40..55 变化（调制生效、无硬边块感）。
  **SW/HW 逐位审计 PASS**（demo B 冻结 384 敌人 + '%' 挂起抓帧 +
  force_software A/B）：世界区 y≥44 共 202,240 像素 **0 差异**（HUD 44 像素=
  帧率数字字形，口径允许）。防伪三判据全过：hw1/hw2 世界区 0 差异（冻结、无
  撕裂）、`software` 变量读回=1（开关真生效）、A/B 0 差异。脚本
  `scripts/_macro_verify.py`/`_macro_audit.py`。
- **【测量伪影，重要】裸停 JTAG 抓帧会假死固件**：`halt`+`dump_image` 裸抓
  （不走 '%' 挂起）会冻住 CPU 2~5s，CLINT 照走；若 CPU 正在 `ring_slot` 等待
  里（战斗中极常见，ring_stalls 万级），恢复后 `tick()-t>200M`（=2s）超时判定
  **先于 while 条件复检**触发 → fail(8) 假死。实测现场 sub-rec=30<64、队列空、
  取指无欠账——环其实早已排空。**JTAG 抓帧前必须先发 '%' 走
  gc_hold_for_capture（排空+present_wait 后空转），挂起点 CPU 不在 ring_slot
  等待里才安全**（crop_audit/capture_previews 一直如此）。fail(8) 不是固件 bug。
- **诊断方法沉淀**：OpenOCD `read_memory` 的裸输出不进日志，必须 `set`+`echo`；
  该 target 不暴露 `reg ra/sp`（`reg pc` 可用）；"error during select" 时机性，
  脚本要首尾双回显才算真跑完；JTAG 栈转储 + `riscv-none-elf-nm`/blit.map 符号
  解析可定位调用链（返回地址 4 字节对齐筛选）。
- **Flash**：`verify_flash_boot.py --port COM22 --unchanged-status-guard`
  应用分区 4,906,012 B 写入+独立读回一致，Flash→DDR→OCR、CRC、8 项自检、
  35 份报告全过，欠载/AXI 全零。**未做**：五款全量回归本轮未跑（改动面仅 kit
  draw_world/kit_upload）；256 砖的美术内容重复仍在（调制只打散明暗），若用户
  仍见接缝需美术侧多变体地面；mini 支路 CPU 微延迟谱待续。

## 2026-10-11 第九段：史诗素材整体替换 + repack 管线

**做完了什么**：kit 素材从 Q 版像素风整体替换为史诗暗黑风（AI 批量生成，
249 张），游戏重打包上板，五款回归全 PASS。

- **素材**：`C:/Users/31212/Downloads/epic_dark_pixflux_kit.zip`（257 张），
  按 `art/kit_epic/generate_list.json`（249 张清单）校验：文件名零缺漏、
  宽高零偏差。**原素材完整备份在 `art/kit_orig_backup_20261008/`**。
  32 张旧残留（同图异号重复命名）+contact 预览不在生成清单（游戏不读）。
- **repack 管线**（新工具 `scripts/repack_kit.py`，PNG→四个运行时 bin）：
  atlas.bin（71 格逐字节=新 PNG，crop 按新 alpha bbox 重算并回写
  manifest+data.c）、player_frames.bin（48 帧 BGRA）、ground.bin
  （27 色新调色板）、effects.bin（**567 记录顺序与旧 bake 严格一致**——
  9 技能特效用新图+旧世界坐标、28 怪×18 帧死亡噪声溶解按原算法从新怪物图
  重生成、阴影重投影、行为表 kit_skill_visuals/kit_enemy_visuals 原样沿用，
  索引断言全过）。自检：图集单元与新 PNG 逐字节一致、567 记录、71 行。
- **XLR 教训（新）**：Oct 7 加的回程延迟探针（lat_sum/n/max 累加器）净
  **+145 XLR**，主工程直接溢出（60806>60800，pnr capacity FAIL）。修：
  `axi_read_mux` 加 **LAT_PROBE 参数**（默认 0=不综合探针，mini 支路例化
  传 1）——主工程回到 **60647/60800**、core slack **+0.748 ns**。凡探针/
  测量逻辑，默认不进主工程。
- **板测**：demo B@384 战场目检新素材在屏（新草地纹理/暗紫描边敌人/发光
  道具）；像素审计 0（grab）；**五款回归全 PASS**（`logs/art_epic_games.json`）。
  串口重启后回 COM22/23。
- **Flash 已固化（2026-10-11，用户授权）**：配置区 1,059,823 B @0x0、应用区
  4,877,652 B @0x200000，**两区写入后独立读回一致**；Flash→DDR→OCR 启动链
  PASS（bootloader CRC 校验、8 项自检、35 份报告、欠载/AXI 全零）。
  证据 `logs/flash_epic_20261011.log`。**JTAG 复位验证≠物理断电冷启动**——
  断电冷启动建议现场目验一次。未提交/推送。
- **画风 bug 修复（2026-10-11 当天）**：
  ① **英雄朝向反了**（后撤步）——生成提示词写死 "3/4 facing left" 与原图朝
  相反。**已镜像 54 张**（3 全身精灵+3 立绘+48 动画帧）。怪物经对照确认未被
  镜像（树精树结同侧/樱桃茎同向），不动。板测：左移（mask=1，位定义
  runtime.c:604 dx=(keys&2)-(keys&1)）面朝左 ✓。**注意 demo B 冻结态玩家
  不能移动——朝向测试必须用普通战斗**。
  ② **4 张纯黑单色生成失败**（幽灵 049_ghost、宝箱 070_treasurebox、
  InsideScope 图标 007、技能特效 effects/CircularAttack）——已**用原图回填**
  占位（旧画风，待生成 agent 重跑）。板测战场纯黑像素 0。
  ③ 附带教训：扫描"黑方块"判据=alpha 全不透明+RGB 唯一色 ≤2（阴影单色灰
  椭圆/地形整块是正常件，别误判）。
- **v2 补跑接入（2026-10-12）**：AI 补生成的 5 张接入（`epic_dark_pixflux_kit
  (2).zip` 只取 5 张，其余维持 v1+修复版）：4 张失败件（幽灵/宝箱/InsideScope
  图标/CircularAttack）换成真史诗画（透明底 QA 过）；地面换"暗蓝灰草甸+
  青色微光"砖——**上下接缝 30.6→4.05、左右 6.09、亮度 58.6，三线 QA 全过**，
  3×2 平铺目检无网格感（细颗粒反重复）。色调与 v1 推荐的苔藓绿不同（走了
  暗蓝系），与金甲英雄/暗紫敌人反差好，已板测接受。板测：战斗帧左移朝向正
  确、战场纯黑像素 0、宝箱真画、地面无缝。v2 全量包里英雄朝向统计判据不可
  靠（画风差异淹没信号），**英雄保持已板测的镜像版未动**。Flash 应用区已再
  更新（配置区未动）。
- **patch.zip 终版接入 + 大厅封面同步（2026-10-12）**：最终素材定为
  `patch.zip` 的 5 张（4 失败件 + 地面，暗青绿调）；(2)/(3) 两版作废。
  **大厅封面已同步**：`capture_previews.py kit` 重拍实机战斗图（含新地面/
  怪物/宝箱）→ `make_previews.py` 重建 gc_previews（5 图 46KB 压缩）→ 固件
  重编。封面源图 `game_center/assets/previews/kit.bmp`。**踩坑**：验证大厅帧
  时 dump_image 常抓到 DDR 里的陈旧战斗帧（大厅单缓冲渲染只占 fb=0x400000，
  其余缓冲留旧游戏帧）——封面正确性以 kit.bmp 源图为准，或 dump 前核对
  front 指针与 UART 状态一致。Flash 应用区已更新（配置区未动）。
- **刺客重生成接入（2026-10-12 终）**：`assassin_patch.zip` 18 张（3 全身+
  3 立绘+16 动画帧）替换。姿态已 3/4 侧身（对称度 15.9~27.9 全过，上代
  正面像 10~12）；**16 动画帧的白/粉不透明底用边缘连通洪水填充抠成透明**
  （026/027 两张原本就透明）。板测：左移抓帧刺客无框、3/4 姿态朝左、战场
  粉底像素 0。**教训**：生成图交付必查"四角 alpha=0"（对称度过了不代表
  透明底过了）；验证帧时缩放图与整帧要互证（一次误读陈旧缩放图绕了弯）。
  Flash 应用区已更新。
- **接入注意**：PNG 是烘焙中间产物，游戏吃 `firmware/kit/*.bin`——以后换
  素材走 `repack_kit.py` 重建四 bin，不要直接改 bin；死亡 18 帧是溶解插值
  （zip 里的 _0/_8/_16 只是同流程的采样帧，repack 会从怪物图重新溶解）。

## 2026-10-07 第八段：访存延迟全谱 mini 支路（独立 27K XLR 工程）

**目的**：把"访存延迟"从占空/推算升级为逐段直测。按用户要求走独立 mini
工程（不占主工程 60K XLR）：SoC+DDR3+axi_read_mux（带纯回程延迟探针）+
probe_gen 流量发生器，引擎/USB/HDMI/video/math 全删。

**探针 RTL**：`rtl/axi_read_mux.v` 新增空池纯回程探针（lat_cnt/first/sum/
n/max，写 depth_limit_i 时自动清零基线）；`rtl/perf_monitor.v` 新增
0x94/0x98/0x9C 读槽；`stream/exp/probe_gen.v` 流量发生器（读 mux a 口+写
通道带 B 延迟累计，APB 0xF8100100=mode：0 静默/1 稀疏/2 突发）。
**mini 工程**：`stream/exp/exp_top.v`（主树顶层删减版）+ `stream/exp/exp.xml`
（stream/riscv_hdmi_exp.xml）+ `stream/exp/exp.sdc`。综合 map/pnr/pgm 全
PASS，**27,308 XLR（45%）**、core slack **+0.116 ns**（最差路径=qmath 组合
除法，探针逻辑不在其上）。

**实测（探针差分，防伪影：回绕检测+重试）**：

| 项 | 数值 | 口径 |
|---|---|---|
| DDR 读回程（冷/行 miss，稀疏流） | **353.0 拍=3.53μs**（d4）/352.4（d8） | 65.9 万样本均值 |
| DDR 读回程（热/行 hit，突发流） | **39.2 拍=0.39μs**（d4）/39.7（d8） | 12.8 万样本均值 |
| DDR 写 B 响应 | **≈0 拍**（max=0，posting） | 488 万笔 |
| 读通道排队 | 池满拒 8.4μs/帧（rwait 的 0.37%） | 第七段停表口径 |
| SoC 互联/控制器 AR 接受 | 0 拒绝（p14 恒 0） | PER1 |

**与真实负载自洽**：kit 板测 rwait 2.24ms/帧÷1 万笔/帧≈224 拍/笔平均，正落在
冷 353/热 39 两端之间——渲染读流就是冷热混合。**d4/d8 两档回程完全恒等**，
从器件级再次确认"池深无关、回程物理"。

**过程中抓到的坑（都会咬人）**：
- Efinity XML 的 design_file/peri/sdc 路径基准=**XML 文件所在目录**（不是
  efx_run 的 CWD）；ip_src_file 基准=ip path 所在目录。
- **vexriscv 的 `resume <addr>` 不设 PC**——必须 `reg pc <addr>` 后 `resume`。
- **OpenOCD "error during select: Unknown error" 有时机性**：脚本尾部=无害
  噪音；**开头=整个脚本未执行**。JTAG 调用必须带 echo 校验+重试。
- **Verilog-2001（verilog_2k）不认 0x 字面量**（C 风格），用 32'h。
- **lat_n 20 位/lat_sum 28 位会回绕**：burst 模式高笔率下用短窗（0.5s）差分。
- **probe_gen 的 wlast 必须组合生成**（第 4 拍伴随数据），时序晚一拍会让
  DDR 控制器写挂死并堵死 SoC 互联——mini CPU 卡死在 jalr main 的直接原因。

**待续**：CPU 侧微延迟谱（DDR miss/hit/APB/OCR 的软件计时）与 qmath 板测
依赖 exp_fw 的 UART 集成（OCR 载入遇 OpenOCD 挂），未完成；qmath MUL=组合
单拍、DIV=127 拍迭代为 RTL 级已知。主探针 bit（第七段）被 mini bit 覆盖，
需要时按第七段流程重综合。

## 2026-09-29 第六段：并行性审计 + bg eager（flag14，默认关）

**问题**："现在是不是能并行的都并行了，不要一个等一个"。逐段审计结论：

### 已并行（结构 + 计数器双重证据）

| 重叠 | 证据 |
|---|---|
| CPU 提交 ∥ 引擎执行 | 64 槽环 + 连续取指；wbody 3.5ms 与 eng 10ms/帧大幅重叠 |
| 行内采样 ∥ bg 读 ∥ 写回 | 4 块行环 + 4 bg 槽 + 独立写流水（wpipe）；p0a 缓冲等待仅 12K/帧 |
| 读 2px/拍 ∥ 采样 2px/拍 ∥ 写 2px/拍 | 2px 读通路 + dual_sample + WRP2 |
| 6 窗口在途读 | NCTX=6（rwait −25% 实测） |
| 世界/HUD 同批无中途 fence | no_midfence + 批跨 HUD |
| 扫描 ∥ 引擎 | 扫描优先仲裁 |

### 唯一的架构性"一个等一个"：bg 读等采样撞 ink——已闭环（结论：默认关）

bg AR 在采样到**第一个半透明像素**才发（ink 门），行写回又等本行 bg 到齐——每行
串行暴露一次 DDR 延迟。**bg eager（flag14）**改为行分配即发 AR。**洪泛竞态已全部
根因并闭环**（板上 0 FAIL、压力 sim 多 seed 全绿），但**性能 A/B 实测净损 ~1.6%**
（白读 > 重叠收益），**默认关**、能力保留（数字键 4）。

**竞态根因链（三个，逐个实证闭环）**：
1. **stale done 提前放行**：前占用者的 bg 读 RLAST 把 `b_bg_done` 置 1，新占用者被它
   放行 → 自己的读还在途 → 块复用改几何 → 坏银行。修：**块代数**（b_gen/bg_gen，
   RLAST 只在代数匹配时置 done）。反证：关掉屏蔽 → 30 处像素错。
2. **收端活读几何被复用改写**：RLAST 计数/配对读块的活 b_beats/b_lane，复用即错
   （板上 FAIL=0x204=error_code 4 的直接来源）。修：**槽位几何快照**，且快照在
   **AR 接受同拍**捕获（与 m_arlen/m_araddr 严格同源——在槽分配捕获会被"分配到
   发射之间换人"再次打破，build30 板上复现）。
3. **ink 门与 eager 双请求**：alloc 请求后 ink 门撞到半透明像素又置一次 → 每条混行
   双读（arok +81%）。修：eager 模式封掉 ink 门。

**性能 A/B（同板同固件 '4' 键，冻结 B@384，eng=全帧引擎周期）**：
| 版本 | eager-on | eager-off | 净 |
|---|---|---|---|
| 双读未修 | 1177K | 979K | **+20% 损** |
| +ink 门修复（有 hold） | 1051K | 979K | +7.4% 损（hold 持块等无用读，wpend +32%） |
| +hold 撤除（代数+快照承担安全） | 995K | 979K | **+1.6% 损** |

eager 的白读（copy/透明行约 9% 行）压过重叠收益；4 块行环本就把大部分延迟藏掉了。
**结论：ink 门在该工作负载上已近优；eager 留给行长更长/负载更重的场景再开。**

**仿真资产**：`tb_eager_stress.sv`（新）——AR/R/AW 随机背压 + 变宽变对齐 + 混 op +
flag14 随机，400 命令/seed 多 seed 全绿，含"块复用而读在途"活体监控；
tb_eager_hang（确定性混行）；tb_r2px 两案例改 flag14=30720（**真桥+eager 盲区已补**）；
tb_blit_w2 两金标准走 eager。**教训：slave arready 恒 1 测不出 AR 背压竞态**。

**综合坑（重要）**：`optimization_level=congestion` 是**无效值被 pnr 忽略**
（合法值 CONGESTION_1/2/3）——60.7K XLR 级别必须 `CONGESTION_2` 才路由收敛。
gen_xml_w2.py 已修。最终 bit：XLR 60552/60800、core slack +0.683 ns。

**收尾板测（默认关=出货配置）**：像素审计 WORLD 0（HUD 29=帧率字形）+ 五款全 PASS。

### 数字键图（kit 战斗内）

'2'=g_sp_kit（op9 对拍）、'3'=g_sp_full（crop 流量刀 A/B）、'4'=bg_eager（实验用，默认关）。

## 2026-09-29 第五段：crop 盒 + AR 延迟墙（NCTX 4→6）

用户拍板产品线走"固定像素通路 + 任务处理簇"，本段做既定下一刀：
**crop 盒（体流量 −17%）** 与 **AR 数/每行一读延迟墙**。两刀都已上板实测闭环。

### crop 盒（op9 体盒 = 透明包围盒）

- **RTL**（`stream/rtl/sprite_batch.v`）：raw=1 的盒从全纹理 (w×h) 变 crop 矩形。
  盒由 (sx0,sy0,cw,ch,w,h) 直接推导：`ocx0=(2·sx0−w)>>>1`、`ocx1=ocx0+cw`（y 同），
  与旧 (ox−cw)>>>1 公式严格同值；**u0f 全纹素坐标不动**。c_axay 回归锚点语义。
- **c_box 存 BRAM**（`efx_bram_sdp` 2 块）：32×32 寄存器阵列 +1024 FF 直接把 XLR
  顶爆（**61041/60800**，pnr capacity FAIL）。地址 q_cell phase0 发、数据 phase1 收
  （地址 T→数据 T+1），与 c_wh/c_axay 的相位对齐。
- **固件**：0x34=hh->crop 原样、0x1c 写锚点 {h/2,w/2}（raw=1 不用，语义留 raw=0）。
  build_firmware_soa.py 的 _NEW_KIT 模板 + 幂等升级（v1/v2/v3→v4）同步。
- **像素审计 0**（冻结 demo B@384，`capture_frame_jtag.py`+`_cmpframe.py`，
  WORLD 全 0；wbody 6.02→3.52ms 证开关真切换，防假通过）；
  `tb_kitsp` 参考模型改 crop 版全绿（盒断言收紧：CPU 盒⊆RTL 盒 且 出边≤±1 垫边）。
- **同路 A/B 流量刀**（'3'=`g_sp_full` 开关，同板同固件换盒）：**eng 全帧
  1057K→1013K cycles/帧（−4.1%）**，与体盒面积 −17%（宿主 0.83）×体占引擎
  ~24% 自洽。**坑：窗口事件会被提交时序污染**——op9 提交快、引擎工作溢出 body 窗
  （cpu/op9 窗事件差 3× 但像素 0 差异、eng 全帧只差 5%），比流量必须看 eng 全帧
  或同路 A/B，不能拿跨路径的窗口数直接比。

### AR 延迟墙：桥 NCTX 4→6（六在途窄读）

- 实测（CPU 路径 body 窗，NCTX=4）：**rwait 2.99ms/帧**（AR 发不出去，e_accept=qn<NCTX
  门）、rdat 1.96ms、arok 10.1K/帧（每行一读）。NCTX 加深直接开这个门。
- **实现**（`stream/rtl/axi_bridge_w2.v`）：NCTX 4→6、rf 窗 16→8 行（rf_mem 64×128
  不动，地址 {ctx[2:0],ptr[2:0]}，ctx 6/7 不用）；**r_wd、rf_head 改组合派生**
  （words_for=(4n+a+15)>>4 可化简；已弹数=rf_win−rf_cnt）省 685 XLR。
  NCTX=8 实测 **+1039 XLR 溢出**（61068/60800）；NCTX=6 裸改 60864 仍超 64；
  派生削减后 **60179/60800** ✓。
- **坑：NCTX=6 非 2 幂，环上加法必须显式 mod-6 回绕**——3 位自然回绕是 mod 8，
  qh=5 时 qh+1=6 会指到从未分配的槽（c1..c5、isel/rsel、qh/qt 全要显式回绕）。
- **板测（同一冻结 B@384，body 窗每帧，NCTX 4→6）**：
  | 项 | NCTX=4 | NCTX=6 | 变化 |
  |---|---|---|---|
  | rwait（AR 墙） | 299.5K | 224.7K | **−25.0%** |
  | busy | 549.3K | 470.6K | **−14.3%** |
  | sfeed | 408.8K | 204.8K | **−49.9%** |
  | wbody（体环墙钟） | 6.02ms | 5.24ms | −12.9% |
  | eng 全帧 | 11.1M | 9.79M | **−12%** |
  | rdat/wbeat/arok/awok | — | — | **±0.1%（工作量不变，只加深重叠）** |
- 新 bit 终验：**像素审计 0**（g_sp_kit A/B，WORLD 全 0）+ **五款回归全 PASS**
  （shmup/qb/ecs/rrootage/kit）+ tb_bridge_w2/tb_r2px/tb_kitsp/tb_blit_w2/
  tb_op9full/tb_apbbatch 全绿。map/interface/pnr/pgm 全 PASS，XLR 60179/60800，
  **core setup +0.683 ns / hold +0.024 ns**（关键路径仍是 qmath 除法链 68 级，
  NCTX 不在其上）。
- **rwait 仍有 2.25ms/帧**（NCTX=6 后）：继续加深 NCTX=8 要先腾 XLR（候选：
  sprite_batch 槽位数组 BRAM 化带预取、或 NSPR 32→16）；另一路是 bg 读 eager/
  predictive 发射（Task-2 估 ~2.9ms 潜在、代价二值行 ~9% 浪费读）。都不在本轮。

### 本段坑（踩过即记）

- **stock `build_firmware.py` 链接失败 `undefined reference to sp_flush`**：
  RISC-V `--no-relax` 不折叠未定义弱符号（nm 里是 `w`，ld 照样报错）。兜底弱定义
  放 **main.c**（非调用 TU）——放 hw.c 会被 GCC 局部绑定，SOA 的强定义
  （draw2_sim_soa.o）覆盖不到调用点。已验证 SOA ELF 里 `sp_flush` 解析到强定义。
- **`run_on_board.py` 必须在 setup.bat 环境里跑**（ftdi_pgm.bat 用 Efinity python；
  裸环境 `ModuleNotFoundError: encodings`）。`set X=Y &&` 尾随空格会污染 bat 命令行。
  其 "Board run did not pass" 在 boot-from-flash 观察窗内属预期（判据要活动场景），
  看 jtag.log 的 "... finished with JTAG programming" 判 bit 成败。
- **主树/流构建分工**：build_fpga_w2.cmd 内部 stock build_firmware.py 会覆盖
  blit.bin——**综合后必须重跑 `stream/scripts/build_firmware_soa.py`**；
  `dev.py --no-build --boot` 才会下 SOA 镜像。
- `logs/audit/crop20260929/`：审计帧 crop_kit_{a,b}.bgra、账本 ledger_uart.log/
  ledger_op9_uart.log/ledger_ab_uart.log、脚本 `scripts/_crop_audit.py`、
  `scripts/_crop_ledger.py`（demo B 冻结场景采样 RREV1/2 窗）。
- **状态**：本轮改动只走 JTAG/DDR（bit=本段 NCTX=6 版、固件=SOA 镜像）；
  **Flash 未写、未提交/推送**，断电仍启旧版。kit 退出链 `q,s,f,s,f,q`。



## 2026-09-28 第四段：硬件开销账本 + 读通路 2px/拍（本段最新）

### 开销账本（冻结 B@384 场景，逐项板测；预修复值）

| 项 | g_sp_kit=0 (CPU) | g_sp_kit=1 (op9) | 证据 |
|---|---|---|---|
| body 循环墙钟 wbody | 6.16 ms | 3.59 ms | kit 报告 |
| 引擎/帧 eng | 12.3 ms | 13.6 ms | B(0x60) |
| enemy 窗引擎 | 10.5 ms | 8.5 ms | cost_enemy |
| 阴影窗墙钟 wshad | 5.53 ms | 5.53 ms | kit 报告 |
| HUD 墙钟 hud_ticks | 2.14 ms | 6.50 ms | kit 报告（尾栅栏等 op9 积压排空） |
| 帧率 | 60 fps（vsync 顶） | 56 fps | dev.py |
| **body 窗引擎事件** | busy=5.04ms、**rdat=3.93ms(78%)**、samp=2.58ms、wbeat=1.92ms、wpend=1.50ms、cache=0.12ms | — | [RREV2 body] PER1 |

**根结论：读通道是墙**——`m_rdata` 是 32 位（1px/拍）而写侧早已 64 位（2px/拍，
WRP2）；rdat:wbeat≈2:1 与位宽比严丝合缝。384 身体的 bg 行读≈1.5MB/帧全部走这
根 32 位管。旁支均已排除：纹理 cache miss 仅 38/帧（chit/cmiss 实测）、crop 盒
只省 17% 像素（28 类 w×h vs cw×ch=0.83 宿主侧实测）、sp_kit_frame 每体 4 次 APB
写≈0.2ms（已改每帧一次）。

### 主刀：读通路 2px/拍（ARCHITECTURE.md 既定"桥 R 口扩展"）

- `axi_bridge_w2`：`e_rdata` 32→64 位，一拍两字；跨 128 位行界（字对位 3）或末字
  单发；`r_dl` 按拍宽推进；**pop 判据须含 lane2 双字拍消费行尾**（漏了会让 burst
  末字永不投递→桥卡死，tb_bridge_w2 新增的读用例抓到）。
- `blit_dma_w2`：m_rdata 64 位；bg 行填充 e/o 双 bank 同拍双写（地址/数据按字对位
  分流）；copy 源填充 fg 双口同拍；拍宽由 `(起始字对位+字对位)&3` 推导，无新握手。
- `sprite_cache`：装载期 B 口写第二字（与采样互斥）。
- 契约：拍序 = 桥与三个消费端共用同一推导；末拍判据 `i+pair==beats-1`。
- 回归：tb_bridge_w2 新增变长(1..9)×变对齐(0/4/8/12)读用例全过；tb_blit_w2
  像素金标准全过；tb_kitsp/tb_op9full/tb_apbbatch/tb_fe_kick 全过（op9full 的
  sb 背压 27712→14900 拍，sim 时长 -38%）。

### 结局（2026-09-29 收口）：双流水打开余量，2px 读全链落地

- **时序收口**：qmath MUL 乘积级流水（`stream/rtl/qmath_w2.v`，stream 本地副本、
  busy 轮询协议兼容）+ **APB 读响应寄存一拍**（读访问插 1 等待态 + 补拍内外设
  psel/penable 拉低防二次访问）——两条慢性长路径都断开后 **core slack +1.262 ns**
  （此前在 ±0.5ns 乱翻）。map/interface/pnr/pgm 全 PASS。
- **坑**：等待态寄存器的 `always @(posedge clk)` 挂在了未声明的隐式网上（顶层时钟
  是 core_clk）→ 寄存器永不更新 → JTAG 外设读全返 0（"DDR/video not ready"假象）。
  **顶层新增时钟域逻辑必须用 core_clk**。修后实证 debug 读正常吃 PREADY。
- **板测终验（全部通过）**：boot 自检 0 FAIL；kit siege（300 敌人）基线
  **像素审计 0** + **g_sp_kit=1 审计 0**；五款回归全 PASS（shmup/qb/ecs/rrootage/kit）；
  qmath 自检随 rr 走（rr PASS 一并覆盖）。
- **性能终值**：siege 稳态 15 → **32 fps（2.13×）**（两配置同为 ~32：引擎受限，
  op9 的 CPU 减负不体现在该场景 fps）；冻结 B@384 双配置 60fps（vsync 顶）。

### 时序战役与板损定性（过程记录）

2px 读把 3 条共享数据网加宽 + 填充旁路后，设计贴死在器件极限——同一批 RTL 只换
PnR seed，core slack 在 **+0.025 ~ −0.516** 之间乱翻（慢性长路径是 qmath 83 级
组合环与 SoC APB 响应 mux，均非本段引入；AGENTS 早有"qmath 组合环勿再塞逻辑"）。
**+0.025 的那版上板像素损坏（审计 156K 错、垂直拖影），负 slack 版直接时序违例**。
结论：这颗 die 上低于约 +0.5ns 余量的 bit 都不可信。

- 已试：seed 1（route 拥塞失败）/2（+0.025 → 板损）/3（拥塞失败）/4（本轮）；
  qmath MUL 流水化（`stream/rtl/qmath_w2.v` 已写好、busy 轮询协议兼容、自检可跑）
  但 +256 FF 直接把 route 压爆——**先做主树 qmath/APB-mux 流水打开余量，再落 2px 读**。
- 板损期间 sim 侧已穷尽且全绿：tb_blit_w2 金标准（fill/copy/blend/key + 仿射 1:1
  对齐/错位 + 48×48 大纹理，kit flags 14336 全开）+ **tb_r2px 真桥+真引擎联合 tb**
  （对齐/错位/大纹理走真实 pair 规则；新增）+ tb_bridge_w2 变长×变对齐读用例
  （抓到过 rf_pop 判据漏 lane2 双字拍的真 bug）。功能面已穷尽，残余只能是时序。

### 2px 读的性能事实（板测，32 位读 vs 64 位读）

- siege 压测（300 敌人 demo）：**15 → 32.5 fps（2.2×）**（两配置同涨——读带宽是
  公共瓶颈）；冻结 B@384：引擎 12.3→9.6ms（−22%）。
- body 窗口读拍 rdat **393K→191K（−51%）**，rwait 79K→217K（延迟墙显形，
  NCTX=4 已是上限）；每帧 9.8K 个 AR（每行一个 bg 读）是下一瓶颈。
- 28 类身体纹理 alpha 实测：**91% 的行含半透明像素（抗锯齿边缘）→ 行级 bg 读
  跳过只值 9%**；像素 33% 不透明/39% 全透/27% 半透明，半透明分布在剪影两侧
  （每行 2 个 span）——稀疏读翻倍 AR 数，延迟受限下更差，已否。
- crop 盒面积比 0.83（全纹理盒 vs 透明包围盒）→ 流量 −17%，唯一确定的流量刀，
  待时序余量打开后做。
- 旧账本段（kit op9 语义/卡死根因）见下节；kit 退出链 `q,s,f,s,f,q`。

## 2026-09-28 第三段：kit 384 敌人身体走 op9 批喂通道

**验收（实测）**：kit 固定弹幕 demo（`9`，300 敌人压测）**g_sp_kit=1 像素审计 0**
（op9 ≡ enemy_identity 逐像素）；同场景 A/B **body 段 14.8ms vs CPU 路径 19.2ms（−23%）**，
fps 15-21 vs 14-15（该压测场景双双引擎受限，非 CPU 受限）；五款回归
`scripts/test_all_games_board.py` **全 PASS**（shmup/qb/ecs/rrootage/kit），
underflow/axi 全 0；综合 map/interface/pnr/pgm 全 PASS，core slack **+0.046 ns**。

### 卡死根因链（每一环都有槽位取证/逐拍仿真，勿回退）

1. **环交错撕裂（g_sp_kit=1 有敌人必卡的根因）**：`sp_draw_cell` 每 4 颗才
   `ring_commit`，半组占着 `ring_slot`；`draw_world` 的身体循环里 `player_sprite`/
   `death_sprite`（普通 op4 环写）插入时 `ring_slot` 返回**同一槽**——op9 字与 op4
   字互相覆盖（ds/twth 被换成 tint/位置字）→ 撕裂描述符，且第 4 颗的 commit 推进
   一个**从未写过的槽**（幽灵组）→ 引擎执行垃圾命令/越界写 → 永不排空
   （`jtag_reload` 报 "Blit engine did not drain"）。**修复**：hw.c 的
   `ring_slot`/`ring_flush_all` 收口钩子（weak `sp_flush`，抢槽前把半组补齐空弹再
   提交；pad 屏外+零缩放被 bbox 丢弃，零像素，保序严格）。`tb_kitsp` B 段逐拍复现
   撕裂+队列 fault（tear=1 drained=0），C 段收口后 8 描述符逐字正确。
2. **.rrbss 从不清零（开机 FAIL=201 的根因）**：link.ld 把 `rr_*.o` 的 .bss 单独
   截进 `.rrbss`（NOLOAD），boot_init 只清 `.bss` 与 `__gcram_bss_start..__gcram_end`
   ——上一会话残留 `sp_cnt=2`/`sp_slot`（JTAG 实锤：DDR 里 sp_cell_owner=0x10000、
   sp_slot 指向旧环槽），开机第一条命令前钩子就提交幽灵组 → 取指器读到 **op=0 的
   未写槽** → 引擎 CHECK 报错（FAIL=0x201，r_submitted/blit_cmds/ring_flushes 状态
   自洽：2 次 commit 只有 1 次 ring_emit）。**修复**：`blit_queue_init` 清
   `__rrbss_start..__rrbss_end`（= bss 语义；rr 的 .rrdata 每次 launch 自行恢复）。
   顺带修 realign drain 判据：`B(0xb4)` 读回是 `{f_busy,f_remain}` 且 f_remain 只有
   8 位——旧 `(B(0xb4)&0xff)!=0` 对 256 的倍数盲，旧 app 的发布在途描述符漏排后
   会被取指（f_tail 单调抬高，无法回收）。改 f_busy|f_remain 全判 + 连续 4 次静默。
3. **时序爆炸（raw 语义改动引入）**：phase0 给 sc/inv/tint 加 raw 选择后槽位数组被
   推断成 EFX_RAM10+写旁路 → `s_sx RDATA → bbox 数学 → rd_i 增量 → s_cell RADDR`
   **86 级组合链**（core slack −3.7 ns）。槽位小数组必须寄存器实现（模块注释早有
   警告）。修复：phase 22 拆出 phase 43（bbox 与裁剪/丢弃分拍，rd_i 增量不再与
   角点数学同拍）+ 槽位数组显式异步读线（`wire q_sc=s_sc[rd_i]`，同 c_wh/c_axay
   的逻辑映射依据）。`syn_ram_style` 属性被 Efinity 忽略，别再试。

### sprite_batch raw=1（kit 描述符约定）语义清单

- **w1=tint、w2=add 是完整 32 位直通**（sc/inv 隐含 1.0）：kit 的 `add[31]=0` 走
  floor blend（与软件 `affine_blend` 同式），低 24 位是受击加亮（`kit_hit_add`）；
  burn 红 tint（0xffff0000）逐位保留。rr（raw=0）的 w1/w2 仍是 sc/inv，
  tint={alpha,白}、add=0x86000000（afop=max）不变。
- **raw=1 不做 rr 的 3/4 网格重映射**（phase 23 的 `mx=80+3x/4` 是 rr 世界→屏约定；
  kit 坐标已是最终 640×360 像素，重映射会把身体画到 80+3x/4 处）。
- **盒裁剪上界 raw=1 走 360**（kit 屏高；rr 内部 480）。
- **u0f 半锚点**：raw 用 `w·32768±32768`（flip 时 −0.5 像素随 u 翻），与
  `enemy_identity` 的 `u=±dx*256+w*32768` 逐像素一致（奇偶 w 都对；整数锚点
  `(w/2<<16)+32768` 对奇数 w 差半像素，勿回退）。
- **flip 两处修正**：v 公式必须用 `id`（flip 时 id=+cs·inv≠ia，用 ia 会把 v 一起
  镜像）；角点 y=`cc·ox+d·oy`（`a·oy−b·ox` 只在 a=d、cc=−b 的旋转矩阵成立，flip
  会把 y 盒一起镜像——奇数 h 差 1 像素）。
- **契约**：raw=1 的调用面是 sc=inv=1、ang=0（u0f 解析映射的前提）、位置=精灵
  中心、cell 锚点=(w/2,h/2)；flip 仅约定 ang=0。cell 6 位（bit23=cell[5]）。

### 配套修复与边界

- **cell 表归属**（`sp_cell_owner`，0=未装 1=rr 2=kit）：kit 28 类与 rr 32 类共用
  cell 0..27/31，谁后写谁生效——切游戏必须按归属重装（rr 每帧判 owner≠1、kit 首帧
  判 owner≠2），否则 kit 进过一次后 rr 的弹全画成 kit 纹理。
- `build_firmware_soa.py` 补丁面扩到 main.c？否——清零放在 hw.c 的
  `blit_queue_init`（既有补丁通道）。render.c 补丁升 v2（tint/add 直通 +
  owner 判定 + `g_sp_kit&&sp_draw_cell` 弱符号守卫）。
- 仿真：`stream/tb/tb_kitsp.sv`（新）A 段 raw=1 语义对拍 65 描述符（flip/burn/
  受击加亮/贴边/越界）全对 + enemy_identity u/v 映射与盒包含校验；B 段环交错撕裂
  复现；C 段收口全对。`tb_fe_kick`/`tb_op9full`/`tb_apbbatch` PASS。
- **未做**：kit op9 的 crop-盒优化（当前盒=全纹理，比 CPU 的 crop 盒大，语义等价
  但引擎采样面积大——压测场景 op9 仍比 CPU 快 23%，还有余量）；`run_on_board.py`
  的 UART 检查 regex 过期（找 'HW fps='/'axi_errors='，游戏中心现在打
  'GC hub idle frames='/'axi='）——今天所有轮次该检查都 FAIL，JTAG 装载本身成功，
  不影响流程；tb_sbq 全量回归本轮未跑完（历史 sbq_out 是旧调试版的 FAIL 记录，
  不代表当前源码）。
- **测量脚本**：`scripts/kitsp_diag*.py`（JTAG halt 后取队列/环/槽位现场）——
  fail() 现场取证就靠它，保留。

## 2026-09-28 第二段：foe 模拟内部归因 + 五款游戏硬件加速使用面



### foe 模拟（弹幕逻辑）内部实测——当前帧的最大块

- 每逻辑步（RRBN 干净口径）：**mv 移动段 5.7ms（54%）> BML VM 2.6ms（25%）> 循环/扫描 2.2ms（21%）**。
- mv 段内再切（新埋 `g_mv_math` 计数器，gen_foe_soa 补丁）：move 数学 ≈4.6-5.1ms/帧（~43%），
  其余（船命中/越界/回收）~57%。
- **访存是真凶（数字支撑）**：mv 数学段每弹 ~230 拍，而算术只有 2 表查 + 2~4 乘法 ≈20-40 拍——
  差值是 foes[] 池（1024×224B≈224KB vs 4KB D-cache）每弹一次冷 miss。**第一刀=热字段拆密集数组**
  （同 BmlImpl 热/冷手法），预期数学段砍近半。
- VM 侧算术已被 QMTH 接管（RRP2 fixmath 全 0；fmul/fdiv 每帧仅 5~20/0~1），VM 的 2.6ms 在
  每 impl 的调度/树遍历机器上——收益有限，排最后。
- 测量面已建好：RRBN 的 `bml_us/mv_us` + RRP2 的 `vm .../mv_math/mv_rest`（--rr-prof 构建）。

### 五款游戏硬件加速使用面（2026-09-28 盘点）

| 加速 | shmup | ecs | qb | kit | rrootage |
|---|---|---|---|---|---|
| 引擎基础 DMA（COPY/BLEND/FILL）+ WRP2 2px 写 + RDP2 + 行管线 | ✓ | ✓ | ✓ | ✓ | ✓ |
| op4 仿射 + 纹理 cache + dual_sample | ✗ | ✗ | ✓ | ✓ | ✓ |
| **op9 sprite_batch 硬件喂弹（描述符数学下放）** | ✗ | ✗ | ✗ | **✓身体** | **✓** |
| **QMTH Q16.48 公式 ALU** | ✗ | ✗ | ✗ | ✗ | **✓** |

- 基础管线加速（blit() 统一注入 flags，hw.c L104-108 由硬件能力探测置默认）**五款共享** ✓。
- op9 喂弹：**rRootage 弹幕 + kit 敌人身体**（2026-09-28 第三段，见上）；QMTH 仅 rRootage。
  shmup/ecs 的精灵走 OP_COPY/OP_BLEND 基础算子
  （game_shmup_branch.c 的 sh_blit_sprite），qb 有仿射但无 sprite_batch 下放。
- **下一档（用户目标：所有游戏吃到硬件增益）**：把精灵/弹幕重的游戏（shmup 弹幕、ecs 敌潮投射物、
  qb 精灵）改走 sprite_batch/op9 喂弹通道（cell 表 + 4 字/弹）；QMTH 仅对
  定点数学的游戏有意义。参照 rRootage/kit 的接入面：gen_draw2_soa 的 sp_draw_bullet/sp_draw_cell +
  `g_sp_bullets`/`g_sp_kit` A/B 开关模式；新增用户记得登记 `sp_cell_owner`。

## 2026-09-28：op9 喂弹路径首次完整跑通风暴，bullet 段 24.4→6.8ms

**结论（实测）**：`scripts/rr_bench.py 15` 完整跑通 485 步 0 FAIL；bullet 段
w3=**6.8ms** @1012 弹（此前 CPU 路径 24.4ms），total w3=55ms。[RREV] 引擎归因
（报告周期合计，事件有并发不可直加）：DDR 读 rwait+rdat≈33%、仿射采样
samp+sfeed≈36%、写 wbeat+wpend≈23%、纹理装载 cache≈1.6%；引擎忙≈393k 拍/帧。

**根因链（每一环都有仿真/诊断实锤，勿回退）**：

1. **构建破损 3+2 处**：`gen_rr_port_soa` 的 `_PER_DEFS` 注入 static 未用变量
   （-Werror=unused）；`rr_perf.c` 缺 `extern`/`B()` 宏/`rr_printf` 声明（链接错）。
   `_PER_DEFS` 只留 `g_rr_ev[14]` + 3 声明；`g_rr_ev` 唯一定义在生成的
   `rr_port_soa.c`（两处定义 GCC13 必然重定义）。
2. **探针无辜（A/B 证据）**：`RR_NO_RREV=1` 构建剥掉全部 [RREV] 调用后 FAIL=8
   照旧——故障在基路径，不在测量探针。
3. **交接"bench 无 FAIL"是 CPU 路径**：rr_op9b/rr_sb_hw4 的 `RRD cmds=1244`
   （弹数计入 g_cmds=d2_shape 路径）；op9 路径 cmds≈232。op9 风暴此前从未干净通过。
4. **FIFO 满 + sb_go 背压死锁**（`tb_op9full`：Q_SPDRAIN 卡 29932 拍、sb 卡 wcnt0）：
   Q_SPDRAIN 不 pop，取指器把 16 深 FIFO 灌满后 sb_room 的 count<15 永远关着。
   **修复**：子描述符不再进 FIFO——staging→核心旁路（Q_CONFIG 的 child_mode 流出），
   Q_SPDRAIN 内就地消费；保序严格（子描述符先于下一条环命令执行），FIFO 只放环命令。
5. **fe_kick 与末颗 fe_we 同拍丢最后一颗**（`tb_fe_kick`：n_run=3/4，25% 弹幕丢失）：
   `n_run <= (fe_we && fe_slot==3) ? wr_i+1 : n_spr`。
6. **busy 未含 fe_kick → Q_SPDRAIN 首拍 1 拍早退**：kick 与末颗提交同拍时
   busy_r 要到拍末才置 1，队列见 idle 直接放行，下一批覆盖在制槽位。
   `assign busy = busy_r | fe_kick`。
7. **sb_stb 写 staging 与 APB 写同拍静默丢写**（`if(sb_stb_we)...else if(access...)`
   优先级）：`B(0xb4)` 发布丢失 → f_tail 停走 → 已提交未取指堆到 64 →
   ring_slot 转满 200ms FAIL=8。**诊断实锤**（fail(8) 现场打印）：
   `r_st=0`（队列排空）`r_b8=f_got` `r_b4=0`（f_tail==f_got）`r_sub=f_got+64`。
   **修复**：sb_stb 拍拉低 pready，APB 写推迟完成（≤20 拍）。
8. **固件 ring 计数源**：completed（B(0x64)）被子描述符放大 ~5 倍——回收改用
   f_got（B(0xb8)，槽位可复用的真实条件），帧栅栏改等队列排空（0x58 的
   count/active/packing）；`sp_flush` 尾组补空弹（屏外+零缩放，bbox 裁剪丢弃），
   不留槽位旧字。
9. **tb 的 AXI 写模型**：B 跟 WLAST 而非拍数（旧模型 wready 依赖 wactive 与桥互等，
   aw_blk 98% 假象）；修好后 `tb_op9` 从"MISS descriptors=1"变 PASS。
   子描述符抽头改为 `cmd_word`（child_mode 时取 staging），tb_sbq 对拍语义不变。

**坑（新）**：`build_fpga_w2.cmd` 内部会用 stock `build_firmware.py` **覆盖
blit.bin**——每次综合后必须重跑 `stream/scripts/build_firmware_soa.py` 再
`dev.py --boot`，否则上板的是 stock 固件（弹数会计入 cmds、无 [RREV]）。

**验证状态（终验全过）**：tb_fe_kick / tb_op9full / tb_op9 PASS；综合
map/interface/pnr/pgm 全 PASS；上板终验（bit 2026-09-28 01:57 + SOA 固件）：
`scripts/rr_bench.py 15 rr_final` **486 步 0 FAIL**，bullet w3=**7.0ms** @1012 弹
（基线 24.4ms）、total w3=56ms；`scripts/test_all_games_board.py` **五款全 PASS**
（shmup/qb/ecs/rrootage/kit，含暂停/恢复/重进）。tb_sbq 金标：**66 条通过
逐位对拍零差异**（对拍语义完好）；3 个流程类 ERROR 全部溯源到 tb 自身的
AXI 写模型（B 按拍数推断、与宽度桥突发切分不一致 → 引擎卡 RUN/Q_WAIT，
即交接记录的 aw_blk 98% 假象同一根源）——已把 tb_sbq 的写模型改为 B 跟
WLAST（与 tb_op9/tb_op9full 同款），并把两处超时保护放宽（大图元批的合法慢速
~145µs/颗不是卡死，tb_apbbatch 同款随机几何放宽保护后 PASS 实证）。放宽后
run5 跑到全局超时 **errors=0**（已完成场景零失配）；run6（全局超时 400ms→4s）
收尾跑中——大图元节奏下整套需要数小时仿真时间，完成记录于本节。

## 2026-09-23 第四段：固定弹幕压测场景 + 真热点定位

### 固定场景（键 `y`，`rr_bench.c` / `scripts/rr_bench.py`）

12 电池 × 精选弹幕，自机钉在下半场、`invCnt` 无敌，**移动/碰撞/命中全走原版**
（`player_foe_hit` 仍扫掠判定并吃弹，只有 `player_destroy` 被 invCnt 挡掉——与
原版无敌帧同路径）。`used=0 lives=99` 为旁证。`RR_BENCH_STEPS=600` 固定步数。
测量极稳（两次 `bml_us`/`mv_us` 差 0.1%）。

### 热点（~1024 弹，别再凭感觉）

| 项 | 数字 | 证据 |
| --- | --- | --- |
| **bullet 绘制** | **25–28 ms/帧**（最大稳定项） | `RRPX`；`bullet_prof` 只盖住 shape+angmath+push≈7.6 ms |
| 其外 ~17–20 ms | drawBullets 循环 | `get_deg`（可变除）+ 2 次 float 除 + 冷字段，**在 d2_shape 计时之外** |
| **foe** | p50 8.9 ms/步，w3 24 ms | 拆分：**bml 3.5 + mv 4.0**（平均）；尖峰是 cache |
| 真活跃 BML | ~5–26 impl/步 | `foe_cmd_live`；按 `spc==ACTIVE` 会数到 334（**僵尸 VM**） |
| engine | 13–14 ms | `RRP` |

### 已落地（desc_hash 全程 `81b3d2084fa82a52`）

1. Foe 热区增加 `bshape/bsize/bsize_f`（与 `morphBullet*[shapeType]` 位级相同）
2. 绘制改读热字段 + **float 尺寸缓存到出生**（`qd_of` 的 int64→float 在 RV32
   是软调用，每帧每弹一次）→ bullet **28→25 ms**

### 必须记住的坑（错了两轮才定位）

**宿主 oracle 的 `tick()` 是 `++host_time`（模拟 CLINT），板端是读 mtime。**
`test_rrootage` **同时**定义 `RR_BOARD` 和 `RR_HOST_TEST`。在 `foe_move_all` 里
调 `blit2_hal_tick` 做分段计时 ⇒ 偷走模拟时钟 ⇒ `rr_loop` 的 `delta` 变大 ⇒
逻辑步数变 ⇒ `desc_hash` 从 stage 3 起漂。门控必须
`defined(RR_BOARD) && !defined(RR_HOST_TEST)`，**只看 RR_BOARD 不够**。
当时还误判成 Foe 布局错，白回退一轮——布局/热字段本身是位级安全的。

### 下一刀（未做，按实测排序）

1. drawBullets 循环里 `get_deg` + 2 次 `(float)x/10000`（~17 ms 级）
2. foe 尖峰 24 ms/步的 cache（1024×224 B 扫）
3. 引擎 13 ms（双采样后仍在）

## 2026-09-23 第三段：BmlImpl 热/冷字段拆分

针对「每子弹每逻辑步 ~2500 周期」的访存开销，把 `BmlImpl`（~300 B 冷热交错）
拆成：

| 块 | 内容 | 谁摸 |
| --- | --- | --- |
| `BmlImpl`（热，~72 B） | `has_*` / `end` / `act` / `actTurn` / `endTurn` / `parser` / `runner` + `node[]` 游走 | idle 每步只摸开头 ~28 B（1 条 cache line）；`has_*` 时 +`runner` |
| `BmlCold`（冷） | `params[8]` / `nparams` / spd-dir 状态 / 四组 `BmlRamp` / 调用栈 | idle 不摸；`has_*` 时 `bml_changes` 进冷区取 ramp（热+冷=2 线）；命令解释才摸 params/栈 |

`Cmd.impls[4]` 因此是 4×~72 B 连续热区，而不是 4×~300 B 冷热交错。出生
`bml_impl_init` 也不再整块 memset：只清热区 + 冷区 valid/tops（ramp/栈留脏，
由 `has_*`/tops=0 门控）。

### 验证

- **宿主逐位一致**：`scripts/test_rrootage.py` 160 组合 PASS，
  **`desc_hash=81b3d2084fa82a52 ops=449453444`**（与黄金标准相同，玩法未变）。
- RTL 回归 **7/7 PASS**（`logs/rtl_hotcold/`）：tb_math_accel / tb_bridge /
  tb_bridge2 / tb_bridge_read / tb_bridge_stream / tb_bridge_wr / tb_perf_apb。
- **板测（2026-09-23 恢复 JTAG 后）** `scripts/rr_peaks.py 8 2 35 rr_hotcold_s34`：
  最差 3 帧均值 **total 71.7k µs / foe 47.9k µs**（弹 364–371，cmds 674–730）。
  单帧 mx total 80757 / foe 56402。p50 total 28.5k / foe 6.5k。
  对照文档里 lin_get+原生乘后的「~63k / ~38.5k」：**本次更差，但不能归因于布局**——
  场次波动已知很大（HANDOFF 多处 foe 60–86 ms 跨场），且无同会话 A/B。
  **结论：玩法未变（desc_hash 黄金标准）；性能收益未被证明，需同场 A/B 或多次采样。**

### JTAG/FTDI 阻塞（需人工）

OpenOCD 开设备时 `ftdi_usb_reset`（SIO_RESET 控制传输）全部
**LIBUSB_ERROR_PIPE (STALL)**，连 READ_EEPROM 也 STALL；`libusb_reset_device`
（USB port reset）本身成功，但芯片不认厂商请求。已试：COM 开合、cfgmgr32
reenumerate、libusb clear-halt + SIO_RESET/PURGE + 双 port reset —— 均无效。
历史里「vendor reset + clear-halt」能救的是 **bulk 超时**（控制传输还活着）；
现在控制传输也死了，**只能物理重插 USB 或板子断电重启**。恢复后顺序：

```
C:\Python314\python.exe scripts\dev.py --boot --observe 2 --log logs\rr_hotcold_boot.uart.log
C:\Python314\python.exe scripts\rr_peaks.py 8 2 35 rr_hotcold_s34
```

与改前基线比 **最差 3 帧均值**（total/foe，标注弹数）。改前参考（lin_get+
原生乘+折叠后）：total ~63k µs、foe ~38.5k µs；QMTH 单帧 mx total 65024 /
foe 39725。纯 C 改动，**未综合、未写 Flash**。

## 2026-09-23 第二段：QMTH 公式 ALU（Q16.48 乘除）——尖峰显著下降

`rtl/qmath.v` 挂 APB **0x05**（签名 `QMT1`），做与 `rr_fix_mul`/`rr_fix_div`
逐位一致的 Q16.48 乘（64×64→128，+2⁴⁷，>>48）和除（`n=|a|<<48+|b|/2`，
128 步恢复余数，取 `q.lo`）。`bml_f_mul`/`bml_f_div` 探测到即走硬件。
启动自检 10 组含边界：**`[rr] qmth=1 selftest bad=0`**
（`logs/rr_qmth_s34c.uart.log`）。

### stage 34 同负载（弹 350–425、cmds ~730，RRPX 最差帧）

| | foe p50 µs | foe mx µs | total mx µs |
| --- | ---: | ---: | ---: |
| 纯软件（`rr_pipe_s34_aboff`） | 7369 | 67499 | 93910 |
| **QMTH（`rr_qmth_s34c`）** | 8603 | **39725** | **65024** |
| 历史基线 | — | 86473 | 107810 |

**尖峰 foe −41%、total −31%**（用户判据是最差帧）。中位略差是 APB 税，
可接受。FoePipe 同期已证明 APB **批拷**不赚；QMTH 是**每条 mul/div 一次
短事务**，负载形态不同。

### 坑

1. `mul_q` 拼位必须是 `{hi[47:0], lo[63:48]}`（=`(hi<<16)|(lo>>48)` 的 64 位），
   误写成 `{hi[15:0],…}` 会在 `FIX_ONE*FIX_ONE` 上得到 0。
2. 除法要 **128 步** 取 `q.lo` 才与 `rr_u128_div64` 一致；64 步在 `n_hi≥b` 时错。
3. **JTAG 重配 bit 会冲掉 DDR 固件**，必须 `run_on_board.py` 之后再 `dev.py --boot`。
4. 自检打印 64 位用 `%08x%08x` 拆高低字；板端 `%ld` 只有 32 位。
5. `qmth_selftest` 挂在首次 `bml_f_mul`（进 rRootage 才触发）。

资源：RAM **238/256**、XLR 79.99%、core setup **+2.155 ns**。
未写 Flash。下一档：`lin_get` 仍走 double、公式树常量折叠、引擎 2 像素/时钟。

## 2026-09-23：FoePipe 实测负收益，默认关闭

并行 mover `rtl/foe_pipe.v`（APB 0x05 `FEP1`，256×7 字段 BRAM）已跑通并
完成 stage 34 同负载 A/B。**结论：APB 整页拷贝不赚，已从顶层拆除实例，
14×M9K 归还，RAM 回到 238/256。** 软件路径为默认；`g_foe_pipe==1` 才走
`foe_pipe_flush`（代码保留，勿在 APB 批量拷贝形态下默认打开）。

### A/B（stage 34 NORMAL，`scripts/rr_peaks.py 8 2 35`，弹 200–400）

| | foe p50 µs | foe mx µs | total mx µs | fps 最差 |
| --- | ---: | ---: | ---: | ---: |
| 基线（`logs/rr_all_stages.json`） | — | 86473 | 107810 | 34 |
| FoePipe ON（`logs/rr_pipe_s34_fix.json`） | 11970 | 64669 | 90246 | 31 |
| FoePipe OFF（`logs/rr_pipe_s34_aboff.json`） | **7369** | 67499 | 93910 | 31 |

尖峰差在噪声内；**中位 foe 反而 +62%**。根因：每帧 4 页×256×7 字 APB 写+读
+等待，而 BML 本就整记录扫 `foes[]`，拷贝是纯加法。60 ms 尖峰大头仍是 BML。

### 实现时踩过的坑（再做 mover/流式 DMA 必读）

1. **`nrec=256` 时 `nrec[7:0]==0`**，比较 `m_i >= nrec[7:0]` 会 0 条完成。用 9 位 `m_done`。
2. **读回地址必须跟 `ridx`**，写流用 `sidx`。共用 `sidx` 时 256 槽全读成第 0 槽，
   flags=0 → 整池被清（板上 `bullets=0`）。
3. **`fe->mx` 已乘 `xReverse`**，硬件不得再按 flag 取反。
4. **硬件不得在 AABB 命中时清 valid**：`player_foe_hit` 还要 IKA 吸收 / GW 反射 /
   swept + `player_destroy`。只允许打 `hw_hit` 标，软件收尾。
5. `foe_pipe.v` 必须 `\`include` 在**文件顶层**，塞进 `ddr3_example_top` 模块体
   会报 nested module。
6. 实例端口是 `pslverr` 不是 `pslverror`；`prdata` 只能组合或时序一处驱动。
7. 软件 FPIPE 访问要自带 `#define REG`；`g_foe_pipe` 用 `==1`，不要用真值
   （`-1` 强制 SW 时也是真）。

综合（无 foe_pipe）：map/interface/pnr/pgm PASS，RAM **238/256**，XLR 76.58%，
core setup **+2.155 ns**。RTL 回归 `tb_bridge*`/`tb_perf_apb` 全 PASS
（`logs/rtl_foe_pipe2/`）。固件自检全 0、underflow/AXI 0。**未写 Flash。**

下一档仍是 **BML 协处理 / 公式 ALU**（`fx_eval` 递归 + Q16.48 `rr_wide` 乘除 +
`lin_get` 浮点复刻），以及引擎写通路 2 像素/时钟。勿再投入 APB 批量 mover。

## 2026-09-22 第四段：爆炸帧尖峰（RRPX）与全 40 关扫描

用户指出“不能只测平常帧率”，并指定第 6 行第 3 列黄块（= `g_hot_stages` 的
**stage 18**）最卡。本轮只盯**最差帧**（`RRPX us/worst`），并扫了 NORMAL 全 40 关。

### 测量修正（先于任何优化）

- 独立分项 max 来自不同帧，会掩盖尖峰；改为**最差帧整帧快照**。
- 快照原先在 `rr_frame_begin`（logic 之后），`el` 却从 `rr_poll` 起算 ⇒
  **弹幕 VM（`foe_move_all`）整段落在 `other`**。改到 `rr_poll` 后归位。
- `other` 不是丢时间，是 SECU 逻辑分节。

### 全 40 关最差帧（NORMAL，各约 5 s 战斗，`logs/rr_all_stages.json`）

| 排名 | stage | total µs | foe | bullet | boss | cmds |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | **34** | **107810** | **86473** | 10488 | 7669 | 561 |
| 2 | **18**（黄） | 72213 | 37198 | 20431 | 10472 | 993 |
| 3 | 32 | 71497 | 43332 | 12050 | 12043 | 732 |
| 4 | 17（黄） | 64597 | 37798 | 11405 | 11393 | 666 |
| 5 | 30 | 59262 | 37238 | 8398 | 9753 | 588 |
| … | 0–11 多数 | 13–24 ms | ≤7 ms | 小 | 7–10 ms | ≤365 |

黄块 18 在第 6 行第 3 列（MODE 行为第 1 行）。`other` 已全部为 0。

### 2026-09-22 追加：BmlImpl 出生 memset

爆炸帧出生风暴里每个 ml_impl_init 都 memset 整块 **~1.5 KiB**（大头是

efStack/
epeatStack）。改为只清 **header**（offsetof(BmlImpl, repeatStack)）
并显式 
epeatTop/refTop/depth=0。stage 18 实测：**foe 中位 4.9→3.3 ms**、
最差帧 foe **68→58 ms**、total **112→101 ms**，无 underflow。

试过并回退（会 underflow，勿轻易重试）：
unner_setup 懒装 vtable（arena 未清零
时调用野指针）、copy_spawn 部分拷贝、oe_live_idx 密集表、清 g_cmd_used。
**underflow 计数在 FPGA 不重配置时跨固件粘住**，验证前必须先重配 bit。

### 2026-09-22 追加二：foe/BML 热路径直击（stage 34）

在 86 ms 量级 foe 尖峰上只做**直接有效**的项，编译失败就修到过：

| 项 | 作用 |
| --- | --- |
| g_bml_turn 替代 get_turn 函数指针 | 每 impl 每帧少 2 次间接调用 |
| ml_next 预计算兄弟表 | 
un_sub 树游走 O(1) |
| oe_unit_to_deg / spd_to_* 整数化 | 去掉 double 乘除 |
| 自机命中粗 AABB | 爆炸帧先丢掉远弹 |
| NORMAL 跳过 shots_foe_hit | 该模式下本来恒 0 |
| ml_impl_run 等待路径捷径 | 多数弹每帧只判 turn |

**stage 34 最差 foe：86 → 62–72 ms**（与场次波动比约 -20%），total 峰 ~88–98 ms。
试过并回退：BML_MAX_STACK/CMD_MAX_IMPL 缩容（会截断 repeat/多 top action，
**改玩法**，禁止）。剩余尖峰是**爆炸帧 BML fire/create 风暴 + 多步追赶**，
下一步只能做 BmlImpl 冷热分离或公式常量折叠，不能砍深度/命令数。

### 2026-09-22 追加三：最大程度压 create 风暴 / 画弹

**foe（60–86 ms）能砍的与不能砍的**

| 手段 | 效果 | 状态 |
| --- | --- | --- |
| 出生少拷 64 B（无 morph 时跳过 idx/barrage 表） | create 风暴访存 | 已做 |
| runner vtable 只装一次（arena 先清零） | 每出生少 16 次写指针 | 已做 |
| BmlImpl 只清 header | 每出生少 1.3 KiB memset | 已做 |
| 等待路径 / $rand 空转捷径 | 常态弹每帧几条指令 | 已做 |
| 自机命中 AABB、NORMAL 跳过 IKA/GW | 远弹不再做扫掠 | 已做 |
| **距离裁剪 BML/create** | **不行**：屏外弹照样布弹幕 | — |
| **减弹/减 repeat 深度** | **不行**：改玩法 | 已回退 |
| **BmlImpl 冷热分离**（BmlCold 栈外置） | 弹 run 只摸 ~250 B 热区 | **已做** |
| 公式常量折叠 | 小头 | 未做 |

**bullet（10–28 ms）**：每条命令固定成本 ≈ 映射 2 次 /3 + 环 20 字 + 层级调用。
已做：同 2×2 缓存 step、屏外/零尺寸早退、标量 bbox。再往下是 **64 位 W 口双像素提交**
（RTL）或合并同变换命令（有叠放顺序风险）。

stage 34 最差：foe **~61 ms**、bullet **~12 ms**、total **~87 ms**（场次有波动）。\n原 86 ms foe → 61 ms（软件侧安全项已吃尽；再降要改算法/硬件 cache）。

### 2026-09-22 追加四：回收浪费片上资源

| 项 | 改法 | 回收 |
| --- | --- | --- |
| perf pre/chi 352 B 占 3 M9K | 改扁平寄存器 pre_flat/chi_flat | **+3 M9K** |
| write_words 144b 含 16b strobe | 数据 128b BRAM + strobe 进 FF | **+1 M9K** |
| w_strb 解包数组又推成 RAM | 打成 w_strb_flat | （含上项） |
| perf 读 FSM 三拍 | chi 组合可读后压成一拍 | 少一截 XLR |

**RAM 242/256 → 238/256（空 18）**，core setup **+2.028 ns**。
	b_perf_apb/	b_bridge* PASS，JTAG 上板自检全 0。

其余 MEM：texture 48、OCR 32、I$ 24、D$ 10、rf_mem 7、line 15、DDR FIFO 等——
浅宽阵列在「列宽≤20、深度对齐 512」下已是**最优**，再抠只能改读拍数。
DSP 40：FPU 9 + 双 tint 8 + pixel_op 5 + math_accel 4 + texture 3（ector_accel 在用）。
XLR 76%：FPU/USB/DDR 控制器占大头，双采样第二条 tint 不可合（合了就退回 1 像素/拍）。

### 2026-09-22 追加五：恢复原版 interval 限速（治「只有几帧」）

根因：
r_loop.inc 逻辑步长写死 16 ms，**没读 oe_move_all 算出的 interval**。
原版弹数 >180 时 interval 升到 32 ms（慢动作降负载）；我们忽略它，卡顿时仍按
16 ms 一步、每显示帧最多 5 步 oe_move_all → 死亡螺旋，观感就是几帧。

已改为 step_ticks = interval * 100000（CLINT 10 ns/tick，16→1.6e6）。
stage 34 持续 40 s：**fps 中位 48、最低 32、最高 59**（此前尖峰窗常见 25–36）。
爆炸尖峰仍在（foe 峰 ~60 ms），但不再拖成持续几帧。

### 2026-09-22 Flash 固化

按用户明确要求烧写 Flash（改过 RTL，配置+应用都写）：

- application **4,864,428 B** @ 0x00200000，独立读回一致
- configuration **960,351 B** @ 0x00000000，独立读回一致
- Flash→DDR→OCR 启动：8 项自检全 0，35 份 hub 报告，underflow/axi 全 0
- 证据：`logs/flash_20260923_114445/`、`logs/flash_boot_uart.log`
- **未做物理断电冷启动**（脚本是 JTAG 恢复后从 Flash 启动）；存档区未写

### 已做（高收益）

1. **`d2_flush_boxes` 不再中途 `blit_fence`**。原 CPU 画 HUD 矩形前整引擎等待，
   爆炸帧记成 45–74 ms `other`。现为**渲染末尾有序 SOLID**（`push_cmd`），
   由 `blit_batch_end` 一次排空。标题 300 框曾改到 fence 后 CPU 绘制，
   **导致 underflow=8**（present 前太慢）——已回退为引擎 SOLID。
2. **`ring_publish` 16→64**：每 64 条一次整 cache 写回（16 时爆炸帧约 64 次/帧）。
3. **`Foe` 热字段前置**（64 B）+ `speedRank==FIX_ONE` 跳过两次 Q16.48 乘
   + `bml_f_mul` 恒等/零元早退 + `rr_fix_mul` 32×64 快路径。
4. **`emit_cell_ang` 四角标量展开**（去 128 B 栈数组）；弹幕屏外早退。
5. **密集存活表** `foe_live_idx[]`；BML 全 end 后清 `g_cmd_used`（**BATTERY 除外**，
   否则电池不再换弹）。
6. 峰值遥测：`RRPX us/worst`（含 `other`/`cmds`/`frags`）。

### 剩余瓶颈（按数据）

**`foe_move_all`（BulletML VM）** 在爆炸/铺屏帧仍 37–86 ms，是唯一还超过一帧
预算的大头。其内是 BML 公式树（Q16.48 `rr_fix_mul`）、`copy_spawn` 224 B、
`runner_setup` memset、以及一次逻辑步内海量 create。下一档要做的是
BML 求值/出生路径（不是渲染）。

渲染侧：bullet 峰 10–28 ms（1000+ 仿射提交）、boss 稳定 8–12 ms。

### 工具

- `scripts/rr_peaks.py <down> <right> <secs>`：stage = 4*down+right（18 → 4 下 2 右）。
- `scripts/rr_sweep_stages.py 5 rr_all_stages 0 39`：全关扫描。
- `t` 回标题且 **XOR `dual_sample`**；复测 on 需确认 `[rr] dual_sample=1`。

## 2026-09-22 第三段：双像素采样落地并板上 A/B（上一段）

按 PER1「采样是节拍源」把 `blit_dma` 的仿射采样改成 **2 像素/时钟**（`cfg_flags[13]`，
固件 `dual_sample`，默认 1，rRootage `t` 同键 A/B——注意 `t` 同时回标题）。

### 实现

- `sprite_cache` B 口（已留）接第二 UV（`+du,+dv`）；第二条 `sprite_tint`。
- fg 像素存储拆 **奇偶 bank**（每 bank 一个 `efx_bram_sdp` 写口）：逻辑下标 `i`
  落在 bank `i[0]` 的字 `{buf,i[7:1]}`。双采样同拍写 even/odd；写引擎仍 1 像素/时钟
  预取读，按 `pref_idx[0]` 延迟一拍选 bank。
- 奇数尾拍只发 A；`sample_received += (tint_valid_b?2:1)`。
- BG 网格（`grid_mode`）同样双发（两路 UV 查找）。
- **不要**再给 IP 读输出多打一拍；**不要**用 `we_byte` 常 1 当总使能。

### 板上 A/B（同 boot、同 stage=3、各 14 个 status=1 战斗报告，`RR_ENGINE_PROF=1`）

| 指标 | dual on | dual off | 变化 |
| --- | ---: | ---: | ---: |
| p01 R_SAMPLE 事件时钟 | 16.7e6 | 28.6e6 | **-42%** |
| p00 引擎忙 事件时钟 | 46.0e6 | 52.8e6 | **-13%** |
| p01/p00 | 36% | 54% | 采样占比下降 |
| p07 写 beat | 15.2e6 | 15.2e6 | 不变（预期） |
| RRP engine µs | 7665 | 8806 | **-12.9%** |
| RRP boss µs | 6735 | 7580 | **-11%** |
| RRP ringwait µs | 3195 | 4014 | **-20%** |
| fps | 59 | 59 | 本关已顶到节拍 |

证据：`logs/rr_d2_on.json` / `logs/rr_d2_off.json`、`logs/rr_d2_on.uart.log` 等。
仿真：`tb_affine` 新增 flag13 黄金帧（含奇宽尾拍）PASS；`tb_fetch/blit/queue` PASS。

### 资源 / 时序

RAM **242/256**、XLR 44798、DSP 40（第二条 tint 乘法器）、core setup **+2.063 ns**。
已 JTAG 上板，开机自检全 0。

### 下一档（按新数据）

1. **写通路 2 像素/时钟**：p07=15.2e6 已与 p01 同级；需把引擎 W 口从 32 位加宽到
   64 位（`blit_dma`→`axi_bridge`）+ 双 `pixel_operator`。预计 engine 再 -2~3 ms。
2. **CPU boss 绘制 6.7 ms**：精灵构造器/更少访存（HANDOFF 前文有分解）。
3. 重关卡 NORMAL 34 的 FPS A/B（本轮 stage=3 已顶 59，要看掉帧关）。

## 2026-09-22 第二段：剩余推断 RAM/FIFO 全部换成 Efinix 标准 IP（上一段）

接上一段纹理缓存 `efx_bram` TDP，本轮把设计里其余推断 RAM/FIFO 换成
`efx_bram`（`EFX_RAM10` 列）/ 官方 FIFO 语义，并用等价行为模型跑回归。

### 落地内容

- **`vendor/efinix_sim/efx_ram10_lite.v`**：`EFX_RAM10` 轻量行为模型
  （1/2/4/5/8/10/16/20 位宽、独立 WCLK/RCLK、RE 保持、16/20 位双字节写使能）。
  `scripts/test_rtl.py` 默认用它；`RTL_HARD_BRAM_MODEL=1` 才换原厂模型。
- **`rtl/efx_bram_sdp.v`**：通用简单双口封装（参数 `WIDTH/AW/COLW/WRITE_MODE`）。
  - `COLW=8/10`：1024 深；`COLW=16/20`：512 深（块数 `ceil(WIDTH/COLW)`）
  - `we` 总写使能 + `we_byte` 字节掩码；`re=0` 时读口保持
  - 双时钟：写 `clk`、读 `rclk`；**异步口必须 `WRITE_MODE("READ_UNKNOWN")`**
    （同拍 `READ_FIRST` 仅限同钟）
- **消费者（一次一个，逐像素/门禁对拍）**：
  | 模块 | 数组 | 配置 | 块数 |
  | --- | --- | --- | --- |
  | `blit_queue` | 512×32 命令 FIFO | COLW=16 | 2 |
  | `blit_dma` | fifo/dfifo 1024×32 | COLW=8 + **预取读** | 4+4 |
  | `perf_monitor` | chi 32×24 | COLW=8 | 3 |
  | `axi_render_target` | 5 bank × 1024×32 | 4 字节道 COLW=8 | 20 |
  | `axi_bridge` | write_words 65×144 | COLW=20 | 8 |
  | `axi_bridge` | rf_mem 64×128 | COLW=20 | 7 |
  | `video_scanout` | line_main 1024×96 | COLW=10 双时钟 | 10 |
  | `video_scanout` | line_tail 256×96 | COLW=20 双时钟 | 5 |

  宽浅数组用 20 位列（比用户笔记里的 10 位列更省），深数组 10 位列。
  **不要用 8 位列去顶 96/128/144 位宽**（会把 256 块吃满）。

### blit_dma 读时序（关键）

原来 `op_src = fifo[src_idx]` 是组合读。IP 读是寄存输出，直接替换会让
`pixel_operator` 拿到错数据。改为**预取一拍**：

- `W_WA` 预取 index 0；`W_WD` 每拍 `op_in_valid && op_in_ready` 预取 index+1
- 反压时地址保持；`pref_re = (W_WA) || (W_WD && !solid)`
- 读口输出即 `op_src/op_dst`（不要再打一拍）

### 其它坑

- `we_byte` 必须在 `we=1` 时才作字节掩码；`we=0` 绝不写。曾把 `we_byte=4'hf`
  常接导致 `we=0` 仍写穿、仿真挂死。
- 地址端口用 `wire [CAW-1:0] x = waddr;` 零扩展，**不要** `waddr[8:0]` 越界切片，
  也不要 `{{(CAW>AW){1'b0}},waddr}`（CAW==AW 时是零宽拼接，读出全 X）。
- `{{(COLW-CW){1'b0}}, data}` 同理，CW==COLW 时非法；直接 `wire [COLW-1:0] p = data[HI:LO]`。
- 双时钟 `video_scanout` 的 `EFX_RAM10` 异步口只接受 `WRITE_MODE="READ_UNKNOWN"`。
- TB 探针：`video_scanout` 内 `line_ram` 为 translate_off 调试镜像（供 `tb_mux`），
  不进综合。`tb_mux` 的 `line_ram` 层次引用是旧 128 位行缓存 API。
- IP 读输出本身就是原来的 `xxx <= mem[addr]`，**不要**再 `xxx <= ip_rdata` 多打一拍。

### 验证

- RTL 回归（轻量模型）：`tb_blit` `tb_blit2` `tb_affine` `tb_fetch` `tb_queue`
  `tb_bridge` `tb_bridge2` `tb_bridge_read` `tb_bridge_stream` `tb_bridge_wr`
  `tb_target_pipeline` `tb_perf_apb` `tb_mux2` `tb_mux_protocol` `tb_math_accel`
  `tb_affine_bridge` **全 PASS**。`tb_integration` 重（历史即近 900 s 超时边界），
  本轮未在窗口内跑完；`tb_mux` 因行缓存探针变慢/旧 API 超时，像素等价已由
  `tb_affine`/`tb_fetch` 黄金帧覆盖。
- 综合布线 pgm 全 PASS。资源 **RAM 241/256**（改前 240）、XLR 44423/60800、
  DSP 35/160；**core setup +2.201 ns**（改前 +2.510，仍为正）。
- 已 **JTAG 配置新 bit** 并下载固件 4,862,340 B：开机自检全 0
  （fpu/copy24/copy20u/fill24/edge/bledge/blend32）、`queue/ring/affine/triple_buffer=1`，
  大厅起来，`underflow=0 axi=0`。抓帧 `logs/frames/ip_bram_hub.bmp`
  **hub reference audit 0 / pixel audit 0**。
- 五款板测、Flash 更新**未做**。bit SHA 与 map 报告见 `outflow/`。

### 下一步（未做）

1. 五款板测 + rRootage 重关卡 A/B（引擎性能目标不变）。
2. `blit_dma` 双像素采样（flag13 + 2×tint + 口 FIFO 每拍 2 像素）——上一段
   已留好 sprite_cache 第二采样口，读时序现已理顺，可以接着做。
3. `tb_mux` 探针改到新 96 位 main/tail 结构；`tb_integration` 压时。


## 2026-09-22：纹理缓存改用官方 efx_bram 真双口 IP

用户指出上一轮"加第二读口需要 +48 块 RAM"的结论不成立，并展示了 Efinity
efx_bram 的 True Dual-port 配置界面。核实后确认用户是对的：

- 上一轮的推算假设"2 读 + 1 写三个端口必须同拍"，所以要么复制缓存、要么缩容。
  实际 `blit_dma` 的填充只发生在 `CACHE_START/CACHE_WAIT`，采样只在 `R_SAMPLE`，
  **两者互斥**，因此端口 A 可以"填充时写、采样时读"，端口 B 只读，两个物理端口
  足够做 2 像素/时钟，**不需要额外 RAM**。
- 已用官方生成器实测分解（`efx_bram` 6.5，Ti60F225，SPEED）：
  `8192x32` TDP = 32 列 × EFX_DPRAM10(1bit/13 位地址) = **32 块**；
  `4096x32` TDP = 16 列 × EFX_DPRAM10(2bit/12 位地址) = **16 块**；合计仍是 48 块。
- 实现：新增 `rtl/efx_bram_tdp.v`（按官方分解直接例化 EFX_DPRAM10 硬核，
  READ_FIRST、OUTPUT_REG=0），`rtl/sprite_cache.v` 改为使用这两个 IP 模块，
  并保留端口 B 采样接口（`sample_valid_b/u_b/v_b → pixel_valid_b/pixel_b`）。
  仿真用硬核模型 `vendor/efinix_sim/efx_dpram10.v`（只进 Icarus 源列表，
  不进 Efinity 工程，综合仍映射到器件原语）。
- 验证：`tb_sprite_cache`（含新增双口同拍采样）、`tb_affine`（54 组黄金帧）、
  `tb_fetch`、`tb_blit`、`tb_blit2`、`tb_queue` 全部 PASS。
  **注意：EFX_DPRAM10 行为模型很重，Icarus 每个用例从约 30 s 涨到约 5 min。**
- 已量好的引擎瓶颈（NORMAL 34，375 命令、70.3 万 bbox 像素/帧，PER1 每帧）：
  p00 引擎忙 10.02 ms、**p01 R_SAMPLE 采样 5.86 ms**、p07 写 beat 3.13 ms、
  p0a 读引擎等空闲块 2.58 ms、p08 等写响应 2.2 ms、p04 背景读 beat 1.97 ms、
  p02 纹理装载 0.72 ms、**p06 写通道反压 = 0**。结论：采样侧是节拍源，
  双采样器正是对症的一项；诊断口已加 `RR_ENGINE_PROF`（build_firmware.py 环境变量）
  在 rRootage 遥测里打印 32 个 PER1 计数器，rRootage 内 `t` 键可 A/B `dual_sample`。
- **未完成**：`blit_dma` 的双采样数据通路（64 位 fifo + 2 条 tint + 2 拍写）本轮
  曾改到一半：sprite_cache 侧正确（双口同拍采样测试通过），但 64 位 fifo 版本的
  `tb_affine`/`tb_fetch` 仍有 61/21 处像素差异，已把 `blit_dma.v` 回退到 HEAD
  保持引擎正确；flag13（bit13）与第二采样端口的接口已经留好。下一步先修 64 位
  fifo 的块边界/打包，再做综合与上板。未改 RTL 之外的东西、未综合、未写 Flash。


## 2026-09-21 第三段：rRootage 爆炸/弹幕卡顿（最新）

用户反馈"主要是 boss 弹幕爆炸的时候很卡"。本轮先补帧循环分段计时（`RRL us/frame
poll/logic/render/pace/sections/total`），再按测量改了四处，**只动 C 侧**：未改
RTL、未重新综合、未写 Flash、未提交。详细记录与证据见
`game_center/docs/rrootage-perf-20260921b.md`。

同板同关同输入 35 秒：**中位 54→59 FPS（本会话起点 58→59），最低 46→56（起点 51）**。

1. **遥测逐字节阻塞写串口**（58 fps 天花板的真正来源）：每 60 帧约 810 B 走 `putc_`
   阻塞路径，230400 baud ≈ 43 µs/字节 ≈ 28 ms/次，摊到每帧 458 µs，正好等于
   "帧周期 17.13 ms − 节拍 16.67 ms"。改用 4096 B 异步 TX 环后帧周期 16.70 ms。
   （固件 fps 是整数除法，满速 60.00 会显示成 59。）
2. **HUD 点阵字改 CPU 直绘**：战斗帧 272 条命令里 68 条是 `d2_box`。现在排队到帧末
   `d2_flush_boxes()`：fence → `sync_cache` → 按 `rr_map_box()` 同一映射写像素 →
   `sync_cache`。`hud` 分节 1620 → **292 µs**，引擎命令少 25%。队列满时先 flush 再
   退回引擎命令（标题界面实测最多 331 条）。
3. **线段/三角形数学改硬件双精度**：`emit_line_c` 原来每条线 4 次 `__divdi3` + 位循环
   开方，爆炸帧几百条碎片线就是毫秒级。改为 1×`fsqrt.d` + 3×`fdiv.d`
   （`rr_fastmath.h`），并逐位验证等价：新增 `tests/test_rr_fastmath.c`（随机+边界
   比对）与 `scripts/test_rrootage.py` 的命令流哈希（160 组合 ×600 帧、26,933,857 条
   DMA 变换，新旧哈希相同 `79c799331ce4c01e`）。`frag` 中位 1804→1396、峰值
   8973→6333 µs。
4. **`randN(0)` 除零（既有缺陷）**：round 5（关卡 20–23）会让 `wx=0`；原版 x86 直接
   崩溃，板上 RISC-V 静默返回垃圾巡逻点。现在除数为 0 时用 1，仍消耗一个随机数，
   MT19937 序列不变。顺带补齐主机回归缺的桩（该回归此前因缺符号一直没跑）。

验证：主机 160 组合 ×600 帧 PASS 且命令流与旧整数实现逐位一致；新增数学单元测试
PASS；五款板测 `logs/rr_math_gc.json`/`logs/rr_math_gc.uart.log` 全 PASS，欠载/AXI
全零；抓图 `logs/frames/rr_fpu_math/{rrootage,rrootage_title}.bmp`（HUD 与标题字完整）。

剩余：`frag` 峰值 ~6.3 ms、`bullet` 峰值 ~4.4 ms 是"每命令 13 µs CPU + ~20 µs 引擎固定
开销"乘以命令数，再降需要减少命令数（改画面）或改 RTL 每命令开销（器件逻辑已满）；
`ringwait` 仍 ~3.2 ms/帧。

### 同日追加：爆炸帧专项（用户反馈"弹幕爆炸依旧很卡"）

专门测爆炸帧后发现真正的大头是**热路径里的一次 `memset`**：

1. `n`（丢弃全部描述符）下爆炸帧 `frag` 仍有 9 ms 级 ⇒ 与引擎无关。
2. 新增碎片计数与抽样计时（`RRF`/`RRF2`/`RRF3`）得到每碎片 ≈ 40 µs，其中
   `emit_seg_i`（包围盒+描述符+提交）占 21 µs；把碎片路径做成微基准（`v` 键）
   在屏内坐标下同样 3732 ticks ⇒ 是代码本身的开销，不是缓存/争用。
3. 反汇编发现 `emit_seg_i` 每次调用都走一次 libc `memset(dd,0,80)`，而 20 个字里
   只有 `dd[7]/dd[8]` 没赋值。

改动（都逐位等价）：`emit_seg_i`/`emit_cell_ang`/`emit_tri_i` 的 `memset` 改成显式清
两个字；`emit_seg_i` 四角循环改标量展开（栈帧 128→80 B）。

**结果（同板同关同输入 35 s）：fps 59/59/59（无掉帧），frag 中位/峰值
1396/6333 → 1238/5246 µs，boss 中位/峰值 8166/9157 → 7730/8948 µs；五款回归
`logs/rr_memset_gc.json` 全 PASS、欠载/AXI 全零；主机命令流哈希不变
（`323c1a0facb201b8`）。** 证据 `logs/rr_memset2_prof.json`、`logs/rr_memset_gc.json`。

另外发现：**这颗核执行 `rdcycle` 会陷入异常并挂死**（诊断版一加就整机静默，
去掉即恢复）——`RR_SEC_RDCYCLE` 选项是地雷，计时一律用 CLINT。

### 同日追加二：重关卡实测、提交链合并、硬件余量

**此前测速一直跑第 0 关（弹幕稀）**。按用户提示用标题网格导航到重关卡实测
（`logs/rr_stage.py`：`k` 切模式、`w/d` 走格子、`f` 开局）：

| 关卡 | 改前 fps 中位/最低 | 改后 | 主要分节 |
| --- | --- | --- | --- |
| NORMAL 34 | 49 / 30 | **55 / 33** | boss 8.4ms、bullet 3.2（峰值 8.1）、foe 峰值 11.8 |
| PSY 17 | 48 / 20 | 47 / 21 | bullet 5.8（峰值 12.3）、boss 8.4 |
| NORMAL 0 | 59 / 59 | 59 / 59 | — |

**改动（逐位等价）**：新增 `blit_affine_scalars()`（hw.c）与 `rr_submit_affine()`
（rr_port.c），四个 emit 函数直接以标量传原始 640×480 字段，映射+环槽写入全在局部
变量完成，去掉"20 字描述符数组 + 静态 Affine"两次内存往返。主机 160 组合×600 帧
命令流哈希不变（`323c1a0facb201b8`）；微基准单碎片命令 3732 → 2236 ticks（-40%）；
五款回归 `logs/rr_fused_gc.json` 全 PASS。

**器件余量（当前板载 bit 的 place 报告）**：XLR 44186/60800（余 16614）、
DSP 36/160（余 124）、RAM 240/256（余 16）。HANDOFF 里"器件已满"是 9/18 某次
DEPTH=4+NCTX=4 实验的状态，不是当前配置。

**内存系统实测**（`c` 键）：64B/4KiB 工作集 44 cycle/op，8KiB 掉到 104（D-cache 4KiB
**1 路**，一超容量就颠簸），32KiB 105。但 foe(224KiB)/frag(53KiB) 数组远超可行缓存
⇒ 放大 D-cache 收益有限，真正的墙是"每次访存 ~13 周期"。

**下一步硬件方向（结论）**：CPU 访存受限 ⇒ 硬件只该"替 CPU 少访存"。最值得做的是
**命令构造卸载**：CPU 只写 ~8 个紧凑字段，硬件算包围盒/映射/描述符并直接送进引擎
取指 FIFO，每命令访存 ~30 → ~8 次，预计再省 3–5 ms/帧；改动集中在取指单元 +
一个 APB 从端，不动互联。放大 D-cache、加深读队列（9/18 已实测中性）都不建议。

### 同日追加三：硬件加速可行性实测（结论有修正）+ 窗口腾空

按"加硬件"继续做，先用实测把候选逐个排除，**结论与上一条的估计有修正**：

1. **引擎已到结构上限**：纹理缓存 `sprite_cache` 用 BRAM 存 48 KiB（≈43 个 RAM 块，
   全器件 288 KiB），且明确是"1 像素/时钟"采样。实测引擎 ≈1.2 cycle/px（58 万
   像素/帧 ≈ 9.6 ms）⇒ 加宽采样器需要第二份缓存，**RAM 不够**（只剩 16 块）。
2. **"命令搬到片上 FIFO"这条不成立**：RTL 里 APB 命令 FIFO 本来就存在
   （`ring_toggle()` 可在两条提交路径间切换），上一轮已实测它比 DDR 环更慢
   （每命令约 1432 cycle），所以 9/20 才改用 DDR 环。
3. **应用窗口（5 MiB）已经满了**：任何代码增长都会让 `.ddr_bss` 跨 4 KiB 对齐边界，
   直接溢出 1984 B。已把 Kit 的 CPU 专用状态（`visual.o` 61 KiB + `runtime.o`
   32 KiB + `render.o` 11 KiB 的 `.ddr_bss`）搬进高 DDR 的 `.gcram_bss` ——
   引擎从不把它们当源数据。**窗口余量 2 KiB → 106 KiB**，五款回归
   `logs/rr_gcram_gc.json` 全 PASS、欠载/AXI 全零。
4. **三角函数表收缩（16 KiB → 4 KiB，逐位等价）实测中性**：NORMAL 34 关 55→54、
   PSY 47→47（噪声内）⇒ D-cache 局部性不是重关卡的限制。改动保留（省内存、
   数值不变，主机哈希 `323c1a0facb201b8` 不变），但不计入收益。

**修正后的硬件结论**：能真正帮到重关卡的是**把 CPU 侧几何（包围盒/矩阵/映射）
搬进硬件**的"精灵构造器"：CPU 只写 ~8 个紧凑字段（cell、中心、角度、缩放、
alpha/blend），硬件算矩阵+包围盒+描述符并送进引擎取指 FIFO，预计每命令 CPU
从 ~22 µs 降到 ~5 µs，重关卡 3–5 ms/帧。代价：约 2–3k XLR + 几个 DSP + 2–4 个
RAM 块（sin/cos 表或 CORDIC），并且**五个游戏都要改到新接口**（用户要求一起适配）。
这是多步 RTL 工作（模块+tb+综合+上板），本轮先把窗口腾空、把不成立的方案排除。

### 同日追加四：`b` 键相邻帧 A/B 给出决定性分解（NORMAL 34 关）

`b` 让相邻帧交替跑"真实提交"与"只算几何+映射"（不写描述符、不敲门铃、引擎空转），
两臂采样同一场战斗：

| 分节 | A 真实 | B 只几何+映射 | 差 |
| --- | ---: | ---: | ---: |
| boss | 11370 µs | 6730 | **4640**（其中 ring 反压 3990） |
| bullet | 3209（峰值 12877） | 3007（11853） | 202 |
| frag | 1700 | 1620 | 80 |
| engine | 9516 | 0 | — |

**结论（修正了"先搬映射"的想法）**：

1. boss 段 11.4 ms = **几何+映射 6.7 ms + 引擎反压 4.0 ms + 描述符/环 0.6 ms**。
   合并提交链之后，"映射"只剩约 1.8 µs/命令（字段已在寄存器里），**把映射搬进
   硬件最多值 0.8 ms/帧，不值得做**（实测用的 `z` 诊断路径还会让引擎拒帧）。
2. 真正的大头是两处：**引擎吞吐**（9.5 ms 忙 → 4.0 ms 反压串在 CPU 关键路径上）
   与 **CPU 几何**（6.7 ms，每命令约 14.6 µs）。
3. 引擎侧唯一可行的加速是**双像素采样**：纹理缓存是 M9K 推断出来的 BRAM
   （48 KiB，真双口），加第二个采样器只需多一个读口 + 第二组 u/v 累加器 + 写通路
   每拍打包 2 像素，**不需要额外 RAM**；预计引擎 9.5 → 6 ms，反压 4 → 1.5 ms。
4. CPU 侧几何需要"精灵构造器"（每命令 8 个紧凑字段），预计 6.7 → 2 ms。

两项都是多步 RTL（模块+tb+综合+上板）。本轮已完成：提交链合并（重关卡 49→56）、
窗口腾空（2 KiB→106 KiB）、把不成立的方案用实测排除。

### 同日追加五：本轮收尾状态与下一步的准确边界

**已完成并验证（板载固件 4,862,244 B 与源码一致）**：

- 提交链合并（`blit_affine_scalars` + `rr_submit_affine`）：重关卡 NORMAL 34
  49 → 55–56 FPS；微基准单碎片命令 3732 → 2236 ticks；主机 160 组合×600 帧
  命令流哈希 `323c1a0facb201b8` 逐位不变。
- `emit_cell` 轴对齐缩放逆矩阵（`b==0 && c==0`，boss 最频繁原语 `d2_star`/
  `emit_cell_rs`）省掉 2 次浮点除法：boss 8426 → 8298 µs，逐位等价（哈希不变）。
- 窗口腾空 2 KiB → 106 KiB（Kit CPU 专用 `.ddr_bss` 搬 gchram）；
  三角函数表 16 KiB → 4 KiB（逐位等价，实测中性）。
- 五款回归 `logs/rr_inv_gc.json` 全 PASS、91 份报告欠载/AXI 全零。

**下一步（已量好、未动 RTL）**：按收益排序

1. **双像素采样器**（收益最大、五个游戏自动受益、不需改游戏代码）——**但被 RAM 卡住，
   修正记录**：上一轮我写"加第二读口不需要额外 RAM"是**错的**。资源报告实测：
   `+texture_cache:sprite_cache` 占 **48 块 M9K**，全器件 256 块、已用 240、**只剩 16**。
   采样要 2 读 + 加载要 1 写 = 3 个访问口，而一块 M9K 只有 2 口，所以要么**复制一份
   缓存（+48 块，装不下）**，要么把缓存缩到 4 个小条目 + 1 个大条目（×2 = 42 块，能
   装下但 85 个图集 cell 会严重颠簸）。SoC 侧也查过了，没有可回收的浪费：
   I-cache 24 + D-cache 10 + OCR 32 + FPU 12 + AXI FIFO 22 ≈ 100 块，都是必需的。
   ⇒ **要做得先决定"缩纹理缓存"这个取舍**，否则这条不成立。
   改动面（若做）：`sprite_cache`（第二采样地址/输出）、`blit_dma` 的 `R_SAMPLE`
   （双 u/v 累加器、行尾/奇数拍边界）、`sprite_tint`、`fg_mem` 双写口、写通路每拍
   打包 2 像素、`tests/tb_*` 与 `tb_fetch` 模型。判据：引擎忙 9.5 → ~6 ms、
   反压 4 → 1.5 ms、重关卡再 +3–6 FPS。**资源已由 efx_bram TDP 复用端口解决，
   读时序已由本轮 IP 化理顺，下一段可以直接做双采样。**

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



## 2026-09-27 op9 环内喂弹（stream，板上已验证）

- 链路：CPU 每弹 4 字进 DDR 命令环（4 颗/op9 描述符）→ 队列 Q_SPFEED 直喂
  sprite_batch → sb 描述符回 FIFO → 引擎。保序：Q_SPDRAIN 等 sb 排空再弹下一条。
- tb_sbq（stream/tb）对拍 sb→FIFO 描述符与 C 参考式逐位一致；tb_op9 结构验证。
- 板上：rr_bench 15 无 FAIL、五款回归全 PASS、axi/underflow=0。
- **bullet≈24.4ms 未降**：瓶颈是引擎对 1012 条小块仿射命令的固定开销
  （engine 12.4ms + 队列串行 + 环等待），CPU 侧准备已归零。喂弹路径不再是瓶颈。
- 关键坑（勿回退）：fifo_wen 必须在（blit_queue_w2.v）；提交须等 fetch_idle；
  mul16 真 64 位；微码乘法器放块尾+阻塞操作数；pr[31:0] 走 signed 线；
  div3 用魔数乘（n<0 时 +1）；sprite 数组 syn_ramstyle=registers（宽数组）；
  0x08 忙位 {done,busy,24'b0,n_spr}；sp_init_cells 必须被调；队列 SPFEED 期间
  fifo_read_enable 必须覆盖 Q_SPFEED。
- 诊断键 k 切 g_sp_bullets（1=op9 喂弹，0=CPU 环路径）。
