# rrootage_engine — 渲染引擎 v2 + rRootage 复刻工程

> fork 自 `demo_runs/riscv_hdmi`（基线 = 2026-09-13 00:01 的 blit_dma.v 等 4 个 RTL 文件）。
> **本工程不改动 riscv_hdmi 的任何文件**；引擎升级全部走新增文件（v2 后缀），与吸血鬼移植对话互不干扰。
> 访谈决策记录 + 风险登记 + 阶段进度，见本文末尾。

## 一句话状态

本轮接手入口：[2026-09-15 晚间工作交接](工作交接_2026-09-15_渲染优化.md)，含交付版本、实测证据、复现命令和未解决问题。

**2026-09-15 实施更新**：新增三层背景单次写出、两个128像素源缓冲的采样/混合并行、
16像素透明段跳过、8小槽+复用staging的大纹理缓存；修正显示基址跨时钟快照。
24次性能对照、960帧扫描审计、328秒正常游戏已通过，默认三项全开；详情见 [本轮记录](docs/perf-results-20260915.md)。
正常游戏game.bin已恢复JTAG运行，Flash仍是旧版。实测平均55.82FPS，状态切换仍有最大150ms慢帧；
不要把诊断/回放BIN或耗时折算FPS当成正常游戏与全程60FPS保证。

**2026-09-14 晚间性能更新（优先于下文历史状态）**：已完成DMA长突发、4槽纹理缓存、精确空块裁剪、同步BRAM双缓冲预读/写回并行，以及SoC读仲裁两笔未完成事务。
固定stage16 Boss爆炸回放：37.975→25.134ms，26.33→39.79FPS渲染吞吐，画面hash一致、uf=0/err=0；并非全场60FPS。核心仍100MHz，时序通过。
报告、寄存器、数据流、复现步骤与限制见 [性能实测](docs/perf-results-20260914.md)。本轮通过JTAG临时加载，**未更新Flash**；下文Flash已固化描述的是旧版本。
应用统一用 `python tools/build_game.py` 构建；Efinity打开 `board/riscv_hdmi.xml`，实际编译源在 `board/rtl/`。`RR_PERF_REPLAY`为会停机的基准，正常游戏不带此宏。

**阶段① 完成**：`pixel_operator_v2` + `blit_dma_v2`（op1-6 矩形 + op7 affine + DDR 描述符队列）RTL 全部写完，
ModelSim 自检 testbench 全部通过（`board/tests/run_blit_v2_sim.sh`，含 AW/B 握手计数不变量）。

**上板完成（2026-09-14 凌晨）**：v2 引擎在真板子上跑通并有串口硬证据 —— 18 条描述符一批跑完、
像素回读逐点正确、`[SMOKE] PASS`、scanout 稳定出帧；
**位流与应用都已写进 Flash**，不接串口也能上电自启（`BOOT: running application from SPI flash` → 应用自检 PASS
→ 每帧 7.0 ms / 143 fps 的实时动画，`err=0`）。详见「上板验证」一节与 `docs/boot_and_flash_plan.md`。

**阶段②③④ 主体完成**：BulletML 全链路已在 PC 上跑通并与原版 double 语义逐帧对拍 ——
68 个 barrage XML 全部编译成二进制 token 流（`sim/barrage/`），Q16.48 定点 VM 在 300 帧 × 68 个
弹幕里 **65~67 个逐字节一致**（随 rank 变化），残差为 1 个量化单位。
在此之上补齐了完整游戏层：boss 状态机（CREATING 生长 / CHANGE / DESTROIED 碎片爆发）、
自机与激光、碎片系统、碰撞与伤害、血条、40 关 × 4 模式的 rank/seed、标题→战斗→结算的壳，
并在 `tools/render_sim.py` 里按 rr.c 的层级顺序渲染成 PNG。
对比工具 `tools/compare_sim.py` 能把仿真帧与原版截图并排 + 量化统计。

**已知缺口**（详见「剩余工作」）：IKA/GW 的自机弹（`shot.c`）与 IKA 弹型变体未移植；
血条的数字（位图字体）未做；定点 VM 还没接进 `blit_dma_v2` 命令层。

## 新增 RTL（原文件一字未动）

### `rtl/pixel_operator_v2.v` — 6 种混合原语
3 级流水，v1 语义不变，op 扩到 3bit：
| op | 语义 | GL/SDL 对应 |
|---|---|---|
| 0 SOLID / 1 COPY / 2 KEY / 3 ALPHA | 与 v1 相同（ALPHA = 逐像素 src.a × 全局 alpha 的 src-over） | BLEND |
| 4 ADD | `out = min(255, src*a/255 + dst)`，a=0 跳写 | `GL_SRC_ALPHA, GL_ONE`（rRootage 全部观感的来源） |
| 5 MOD | `out = src*dst/255`，src.a=0 跳写 | `GL_DST_COLOR, GL_ZERO`（阴影/染色，通用预留） |

乘法共享、流水线深度不变、div255 精确式沿用 v1。

### `rtl/blit_dma_v2.v` — 命令引擎 v2（ID "BLT2"）
- **矩形 op1-6**：完全沿用 v1 双块缓冲流式路径，op 位宽加宽、dst 读条件改为 op≥4。
- **op7 AFFINE**：源矩形（≤64×64）先整块读入 block RAM，然后按目标包围盒逐 32 像素块渲染；
  s16.16 增量变换（行起点 `u0+m01*y`，每像素 `u+=m00, v+=m10`，无逐像素乘法）；
  出界像素喂 alpha=0，由算子自身的 alpha 门丢弃（blend/add/mod 全部适用，无额外写选通逻辑）。
  支持任意角度 + 缩放 + 三种混合 + 全局 alpha；旋转/缩放语义在描述符里，素材零适配。
- **DDR 描述符队列**：80 字节 × N 条描述符放 DDR，CPU 写 `desc_count` 门铃一次，引擎自行取指执行，
  `desc_done` 计数完成数。这是"1024 弹/帧不把 CPU 拖死"的前提。
  描述符布局（20 字）与寄存器映射见 `rtl/blit_dma_v2.v` 文件头。

### 测试（`tests/`，运行脚本片段见下）
- `tb_pixel_operator_v2.sv`：v1 四 op 回归 + ADD/MOD 定向边界（饱和/黑底恒等/白底恒等/a=0 跳写）
  + 8000 例随机对拍（算术 /255 参考）+ 64 拍无缝流。
- `tb_blit_dma_v2.sv`：矩形 op2/5/6 对拍 + affine 恒等/90°/45°+出界（testbench 内逐像素复算同样的
  s16.16 整数式作为参考，含 dst 预拍快照）+ affine 参数错误 + 描述符队列三连发（fill+加算精灵+affine）。
- 运行：`D:/modelsim_new/win64/vsim.exe -c -voptargs="+acc" -onfinish exit work_v2.tb_blit_dma_v2 -do "run -all; quit -f"`
  （vlib/vlog 建 `work_v2`；pixel_operator_v2 的 tb 同理。）

## 调试期修掉的 5 个真 bug（备忘，都是"重写 v1 时丢细节"型）
1. 主状态机 `case` 丢了 `IDLE: ;` 空分支 → start 写被 default 覆盖（v1 有专门注释防这个）。
2. `CHECK` 派发丢了 `r_state<=R_IDLE / w_state<=W_IDLE` 重置 → 第二条命令从上一条的残留状态出发直接挂死。
3. `ACHK2` 跳过了 `ASTAGE` → stage BRAM 空、affine 全部像素 alpha=0 被丢。
4. 残留 `w_state==W_WB` 会消费 affine 的 bvalid 并抢跑 `FIN_OK` → 加 `active_rect` 归属标志，
   写通道（awaddr/awlen/awvalid/bready/W_WB/AFF_WB）全部按归属门控。
5. affine `SETUP` 首像素索引残留硬编码 `*64` 步长 → 第 2 行起读到空 BRAM。改为 `sy*cfg_sw+sx`。

## 访谈决策记录（grillme 2026-09-13）
- **工程隔离**：fork 副本，`riscv_hdmi` 不动；引擎升级只加新文件并存，最终人工合并。
- **验证深度**：RTL 仿真（ModelSim）+ PC 端游戏画面 PNG；**不做综合、不上板**。
- **移植范围**：全部 5 套弹幕模式（Normal/PSY/Reversible/Morph/Morph Heavy）+ 完整游戏壳
  （标题/演示/选难度/结算）；游戏层按场景注册表架构（弹幕/幸存者/STRESS 可插拔，最终同引擎双场景）。
- **观感验收**：跑原版 `rr.exe`（BSD，仓库自带 SDL.dll）截屏作 ground truth，PC 渲染器逐帧并排对比 + 视觉模型评分迭代。
- **旋转**：RTL affine 硬实现（矩阵进描述符），不做预烘旋转图集。
- **观感 vs 数量**：**观感优先**——rRootage 场景不设 60fps 硬门槛，弹幕上限可让；赛题"高同屏数量"叙事由幸存者/STRESS 场景承担。
- **声音**：本轮不做（板上 HDMI 目前也只有视频通路）。
- **交付节奏**：分阶段验收（①引擎 → ②PC 弹幕 → ③画面对比 → ④全模式+壳）。

## 风险登记（按用户要求挂起，无预案）
- **定点 BulletML 求值器是唯一单点故障**（原版 double；要在无 FPU 上重写并与原版逐帧对数值）。
  卡住时砍什么——用户决策："到时候再说"。触发重新决策的信号建议：阶段② 花费超过 2 周仍无法在 PC 上
  与原版弹幕轨迹对齐。

## 下一步（阶段②）
1. PC 端 rRootage 逻辑仿真器：剥离渲染层，逻辑层用 MinGW GCC 编译（`C:/Users/Eren_change/Downloads/MinGW/bin/gcc.exe`），
   输出 PNG 帧（沿用 `tmp/tigermoth_host` 的 ppm2png 管线）。
2. BulletML XML → 二进制 token 流的 PC 编译器（甩掉 tinyxml 运行时）。
3. 定点（Q16.16 / 16.16 角度查表）BulletML 求值器子集 + 与原版 C++ 版逐帧数值 diff。
4. boss/foe/ship 逻辑定点化移植 → 接 blit_dma_v2 命令层（先在 PC 上模拟命令流，出图）。

## 目录
```
rrootage_engine/
  rtl/    blit_dma.v / pixel_operator.v / video_scanout.v / axi_read_mux.v  (基线，未改动)
          blit_dma_v2.v / pixel_operator_v2.v                               (本轮新增)
  tests/  tb_pixel_operator_v2.sv / tb_blit_dma_v2.sv (+ work_v2/ 仿真库)
  tools/  vcd_trace.py (VCD 波形解析调试工具)
  docs/   (待补：寄存器契约头文件 blit2_regs.h 与固件驱动设计)
  sim/    (阶段② PC 仿真器工作目录)
```


---

# rRootage 复刻进度（美术管线定稿）

## 已完成（全部有源码依据 + 原版实机 ground truth 对照）

**引擎（RTL，仿真全过）**：`pixel_operator_v2.v`（6 原语：solid/copy/key/alpha/add/mod）、
`blit_dma_v2.v`（op1-6 矩形 + op7 affine + DDR 描述符队列）。

**美术管线**：`tools/bake_shapes2.c`（85 格，逐字拷贝原版绘制函数 + 游戏原生像素比例 + 真透视 + 裁包围盒）、
`tools/atlas.py`（stride-correct 读取）、`tools/compose_boss.py`（场景合成器，实现 op7 affine + op5 add 语义）、
`tools/capture_rr.py`（跑原版 rr.exe 截屏 ground truth）。

**BOSS 定稿（10 处复刻偏差已修，指标落入原版区间）**：
镜像对 / `tn` 每对共用 / 翼板索引 `wing[j]` / 环垂直序（三下一上）/ 线宽不被长度缩放 /
线段中点锚 / 最近邻采样 / 光晕=受击闪光（`diffuse>0`，2×star）/ **翼板 size = CREATING 冻结值
`crBpl/255`（0.02~0.05，我最初写死 1.0 是主因）**。
核心 110px 内实测：骨架 1190px（原版 920~1726）、翼板系 8085px（原版 5963~7584）。

**其余层**：背景滚动线框网格（`background.c` 三层 Plane，绕 Z ±32°、z=-10 透视、取模滚动）、
自机激光束（`laser.c` 色相每段 +12 段堆叠）、自机 4 旋转相位、环 4 倾斜相位×2 伤态、
激光 3 型×8 色相、星/烟/标题（原版纹理管线）。

## ②b-3 定点弹幕引擎（②b-3a 编译器 + ②b-3b 求值器，已完成）

> 交付物全部在 `sim/`（PC 端逻辑仿真器），构建命令见 `sim/BUILD.md`。
> 上游缺件：原版仓库只带预编译的 `src/libbulletml.a`（pe-i386，与本机 x86_64 工具链不兼容），
> bulletml 的 `.cpp` 不在仓库里 —— 因此参考实现取 BulletHaven 所带的同一份 bulletml 源码
> （`sim/ref/bulletml/`）；`.a` 里的 calc.o 是用较新版 Bison 从同一份 calc.yy 重新生成的，
> 产生式集合与冲突解决规则相同（无优先级声明时一律 shift），据此判定解析行为一致。

### ②b-3a XML → 二进制 token 流（`tools/bmlc.py` + `sim/bml_format.h`）

- **公式语法必须移植 Bison 表，不能重写解析器**。`calc.cpp` 的 LALR 表由
  `tools/gen_bml_tables.py` 从参考源码数值化提取成 `tools/bml_tables.py`。实测该语法
  **有正常优先级与左结合**（`1+$rank*5-1` = `((1+$rank*5)-1)`），但这是表的结论，不是可以猜的结论。
- 节点树构建逐条复刻 `bulletmlparser.cpp` + tinyxml 版 `getTree/translateNode`：
  属性顺序、`label` 的 IDPool 分配（bullet/action/fire 三域各自从 0 递增）、
  topActions = label 以 `top` 开头的 action、**"第一个文本子节点则 setValue 并 break"**。
- 公式编译成前缀树（`BmlFNode`），常量是 **Q16.48** 的 int64（用 `decimal` 精确转换，
  不走 double，因为 `360*2^48` 需要 57 位）。
- 产物：`sim/barrage/<mode>/<name>.bml`，68 个文件、最大 36 节点 / 40 公式 / 3 参数 / 2 top action。

### ②b-3b Q16.48 定点求值器（`sim/bml_vm.{h,c}`）

- 逐条移植 `bulletmlrunnerimpl.cpp` 的状态机：`run/runSub` 的 act/actIte/node_ 语义、
  `repeatStack`/`refStack`、`changes()` 的 LinearFunc 插值、`getDirection/getSpeed` 的
  aim/absolute/relative/sequence 分支、`shotInit` 的 validatable 复位、`getParameters` 的
  `[0]=0` 约定、`setParent(0)` 对共享树的副作用，全部照搬。
- 数值：**Q16.48（int64）**，乘除用 `__int128` 中间值 + round-half-away-from-zero；
  转整数一律 `(x / FIX_ONE)`（向零），不用 `>>`（负数会向 -inf）。
- `LinearFunc` 的 gradient 用 **Q16.112（__int128）** 算再降回 Q16.48：double 在 0.125
  附近的有效精度接近 2^-56，Q16.48 的 2^-48 量化误差会让 `0.5/60` 这种除不尽的 gradient
  乘回 15 帧后掉一个单位（side_cracker 的 64 vs 63）。
- 游戏侧 driver（`sim/fix_driver.c`，对应 `sim/ref/ref_driver.cpp`）：复刻 foe.cc 的
  1024 池 + 环形分配 + `*fe = *foe` 继承 + moveFoes 的整数移动/慢速消失/越界移除，
  以及 foecommand.cc 的全部虚函数；`$rand` 用 **MSVC CRT rand 复刻**（原版 `getRand()`
  走 `(double)rand()/RAND_MAX`，未覆写）。

### 对拍结果（`tools/bml_diff.py`，300 帧 × 逐子弹逐字段）

| rank | 逐字节一致 | 残差 |
|---|---|---|
| 0.25 | 67/68 | oval |
| 0.50 | 65/68 | allround / 88way / oval |
| 0.75 | 65/68 | 88way / oval / side_cracker |

残差全部是 **1 个量化单位**（方向 1/1024 ≈ 0.35°，或速度 1/512 ≈ 0.2%），不改变子弹数量与时序
（差异行占比 4%~16%，时序若错位会是 100%）。根因是 **double 的 53 位逐步舍入 vs 定点的精确累加**：
`sequence` 类型的方向/速度跨子弹累加（`dir += prevDir`），21 次累加后 double 偏大、定点偏小，
在 90.000°、1.000 这类整数边界上翻到不同侧。要消除需模拟 53 位软浮点，判定为不值得。

### 交接时必须知道的原版行为（踩过的坑）

1. **`d &= (DIV-1)` 只出现在 `createSimpleBullet/createBullet`**；`doChangeDirection` 不掩码，
   所以 `foe->d` 可以是负数或 >1023，`sctbl[d+256]` 在原版是**越界读（UB）**。
   我们把它确定化为"按同一公式填满 [-512,1536+256] 的表"，两版 driver 一致，但与原版 rr.exe
   的越界值不可比（roll_battery 就是这个 case）。
2. **多个 top action → 每个一个独立 impl**（`BulletMLRunner(parser)` 的构造），
   任一 impl 结束则整个 runner 重建（battery 的 `cmd->isEnd()` 重建语义）。
3. `createBullet` 的子 runner，`node_` 列表是 **先所有 `<action>`、再所有 `<actionRef>`**，
   不是文档顺序混合。
4. `getDirection` 的归一化是 `while (dir > 360)`（360 保留原样），`getSpeed` **不归一化**。
5. `$rand` 每次读取都重新求值（`Formula::value()` 无缓存）—— 求值顺序即 rand 消耗顺序。
   二元运算的 lhs/rhs 求值顺序在 C++ 里未指定；现有 XML 里含 `$rand` 的式子都只有一侧有
   副作用，故不影响。

## 阶段③b 观感对比（与原版截图，统计口径）

`tools/compare_sim.py` 输出（原版 `art2/orig_*.png` 是玩家实时游玩的一帧，所以只比统计特征）：

| 指标 | 本轮仿真（boss 完好帧） | 原版截图 | 比值 |
|---|---|---|---|
| 场地区总亮 | 16.2~16.6 M | 20.5 M | **79~81%** |
| 骨架+翼板亮线像素 | 10730~10957 | 15255 | **70~72%** |
| 弹幕色像素 | 24455~26431 | 37610 | 65~70% |
| 激光青色像素 | 3626~3740 | 9099 | 41% |

对照交接单记录的基线（原版总亮 67,901 vs 我们 39,638 = 58%），补上翼板、自机、激光、
碎片、血条之后总亮提升到 80%。剩余差距主要来自**弹幕密度**（仿真峰值 ~68 发 vs 原版
截图约 90~100 发，取决于 round/seed/时刻）与**激光**（原版截图时刻的激光更粗更长）。

并排图与叠加图：`art2/final_cmp*_side.png` / `_overlay.png`。

## 上板验证（v2 引擎，2026-09-13）

**结论：v2 引擎在真板子上跑通了** —— ID 读回 `BLT2`、描述符队列握手（`desc_done`）、
rect / affine / ADD 全部有**串口硬证据**（引擎寄存器 + DDR 像素回读）：
`firmware/smoke_main.c` 的板端自检打印 `[SMOKE] ... PASS`。

### 修掉的两个真 bug（都只在真板子上暴露）

1. **affine 写通道 AWVALID 越过握手 → 幽灵写突发 → 写通道卡死（症状像"板子死机"）**
   `m_awvalid` 原来写成 `aff_own && aff_state!=AFF_WB`，于是 `AFF_WD1`（正在送 W 数据）期间
   AWVALID 仍然挂着。真实 DDR 端口带写地址 FIFO，会把它当成**第二个写突发**收下；第一个突发
   因此永远等不到 W 数据，端口被占死，**连 CPU 从 DDR 取指都停**（app 跑在 DDR 0x1000，
   现象就是"串口一行都不输出"）。
   修复：AW 是单拍握手 —— `wire aff_aw = !active_rect && (aff_state==AFF_WA);`，
   AWVALID/AWLEN/AWADDR 只在 `AFF_WA` 有效（`board/rtl/blit_dma_v2.v`）。
   **为什么 ModelSim 漏了**：TB 的从机模型 1 深、忙时拉低 awready，正好掩盖这个场景。
   现在 TB 的写通道是 **2 深 AW FIFO**（真实端口等价模型），并加了不变量
   **"AW 握手次数 == B 响应次数"**：把修复回退后该检查立刻 FAIL，修复后 48=48 全过。
2. **驱动超时太短**：`blit2_submit` 原来等 200000 tick（CLINT 100 MHz ⇒ **只有 2 ms**），
   而一帧量级（640×480 清屏 ≈ 33 万像素 @ ~2.5 cycle/px）要好几毫秒 ⇒ 永远误报超时；
   随后我加的诊断兜底又调用了**无超时**的 `blit2_wait_idle()`，把 app 彻底挂死。
   修复：统一 `BLIT2_TIMEOUT_TICKS = 20000000`（200 ms），`wait_idle` 同样加上限。

### 纠正一个早先的误判
"v2 位流让 SoC 起不来"**不成立**。`tools/boot_trace.py` 跨 JTAG 重编程抓 UART 证明：v2 位流下
片上 loader 照常打印 `BOOT: on-chip loader` 并进入 `BOOT: waiting (APP1 len data sum ...)`。
当时的假象是两件事叠加：(a) Flash `0x380000` 里还有一个能自启动的 **v1** app，loader 会直接跳过去，
而它不响应 `APP1` 探测帧；(b) 那个 app 用的是 v1 的 op5/6/7 = 批量命令语义（见下），在 v2 上跑飞。

### ⚠️ v1 / v2 的 op 号冲突（合并两个工程前必须解决）
| op | v1（`blit_dma.v`，邻居工程在用） | v2（`blit_dma_v2.v`，本工程） |
|---|---|---|
| 5 | 批量 color-key（`dst`=条数，`src`=表地址） | **ADD 混合** |
| 6 | 批量 copy | **MOD 混合** |
| 7 | 批量 solid | **affine（旋转/缩放）** |

v2 用"每个描述符自带 op/src/dst/w/h/ss/ds/color/key/alpha + 一条门铃跑整帧"取代了 v1 的批量命令。
只要把 v2 塞进邻居的工程，他们那些用 op5/6/7 的 app 会跑飞 —— 合并时要么 affine 挪到 op8、
批量保留，要么把他们的 app 一起改到队列 API。

### 队列语义备忘
`desc_done` 是**累计计数、门铃之间不复位**（`desc_idx` 是本批内的下标）。驱动必须按
"入场值 + 本批条数"判断完成；而且**门铃只在引擎空闲时被接受**（RTL 的 `!busy` 条件），
所以 `blit2_submit()` 先 `wait_idle()`、记基线、再敲门铃。少了这两条，第二帧起会立刻"完成"、
门铃被丢弃、画面停在上一次的内容（真踩过：动画帧率虚报 6289 fps）。

### 实测性能（板端，640×480 / ARGB8888 / 100 MHz）
| 项 | 数值 | 来源 |
|---|---|---|
| 引擎吞吐 | **1.86 cycle/像素**（≈54 Mpx/s） | `cycles`/`pixels` 计数器：622,933 cy / 334,848 px |
| 一帧 smoke（≈32 万像素，18 条命令） | 6.2 ms 引擎 + ~0.8 ms 其余 = **7.0 ms** | 应用内 CLINT 计时，`err=0` |
| 引擎理论余量 | 同一帧在 60 Hz（16.6 ms）内可画 ~89 万像素 | 推论 |
| 游戏帧（PC 仿真口径 2.84M 包围盒像素） | ≈5.3M cycles = **53 ms（19 fps）** | `sim/frame_sim` 预算报告 |
→ **唯一挡在 60 fps 前面的是优化②（背景斜网格占 73% 包围盒）**；③"不必要 dst 读" v2 已按 op 门控做掉。

### 板端工具链（本轮新增）
| 工具 | 作用 |
|---|---|
| `tools/deploy_app.py` | 一条命令：JTAG 编程位流 → 等 loader → 发 `APP1` 帧 → 实时抓串口（读线程自愈） |
| `tools/boot_trace.py` | 只重编程 + 跨编程抓 UART（判断"CPU 到底起没起来"） |
| `tools/send_app_nops.py` | 不依赖 pyserial 的下发（备用） |
| `firmware/build_smoke.ps1` | 编译板端 app：默认 `smoke_main.c`；`-Main queue_probe.c -Out probe` 出探针 |
| `firmware/queue_probe.c` | 上板阶梯探针：每做一步引擎操作就测一次 DDR 读/写，定位"哪条通路挂" |
| `board/compile_bit.cmd` | 只跑 Efinity 综合/PnR/bitgen（**不**重建 bootloader 的 RAM 初始化） |
| `board/tests/run_blit_v2_sim.sh` | v2 的 ModelSim 自检（上电/rect/affine/队列 + AW/B 握手计数） |

### 游戏本体上板（2026-09-14 凌晨，同一条链的第二步）

**`sim/` 的游戏逻辑原样编到 RISC-V 上，用真引擎渲染，已从 Flash 冷启动运行。**

| 项 | 数值 | 说明 |
|---|---|---|
| 命令数 | **~220 条/帧**（峰值 223） | 与 PC 仿真口径（199 均/300 峰）一致 |
| 引擎周期 | **3.15M cycles/帧**（tick≥128 稳态） | ≈ **31.5 ms ≈ 32 fps**；开局 0.58M |
| 应用体积 | 442 KiB（image）+ 123 KiB（bss） | bss 结束 0x8A1B8 < 栈 0xB0000 ✓ |
| Flash 内容 | 位流 @0x0、**游戏 app @0x380000** | 上电即进游戏 |

**移植里真正需要动的三处**（都不改游戏逻辑）：
1. `__int128` → `sim/rr_wide.h`：PC 保持 `__int128`；RV32 没有它，四处吃精度的
   （`bml_f_mul`/`bml_f_div`/`lin_get` 的 Q16.112 gradient/`foe_f_sqrt`）改走**精确整数**
   实现（64×64→128、128÷64），其余"小整数乘除"退化为 double（真值可精确表示或离截断
   边界 >1e-13）。
2. 资源：`tools/bake_board_assets.py` 把图集烘成**按 DDR 顺序打包的 cell blob**
   （85 cell 实际像素 235 KiB，不是 sheet 的 575 KiB）+ 弹幕 blob（21 KiB，原地解析、
   不占 1.3 MB 拷贝缓冲）。两者 objcopy 进 app，板端只做一次 memcpy。
3. 大对象：`foes`(1024×224B) + `BmlRunner` + `Cmd`(单份 ~6.5 KB，1024 份 = 6.6 MB)
   放进 DDR 竞技场 `0x00800000`（`sim/foe_sim.c` 里 `#ifdef RR_BOARD` 的指针化），
   否则 .bss 会把 app 区撑爆。

**新增工具**：`firmware/build_game.sh`（编板端游戏）、`firmware/rr_board.{h,c}`（板端胶水：
串口 printf/snprintf、DDR 竞技场、把 sim 的"引擎模型 API"接到真驱动）、
`firmware/nosys_stubs.c`（newlib syscall 桩，printf→串口）。

**背景优化（2026-09-14 第二轮：做成 + 纠错）**

结论先说：背景从"一层网格 24 条 affine、全帧 11.6M cycles"变成**一层 1 条命令、三层共 3 条**
（affine + 源坐标 wrap + flags bit1 只写）。但**先前记录的"31 ms/32 fps、背景正确"是错的** ——
那次的背景命令其实被引擎以 `error 1` 全部拒掉了（等于没画），所以帧才那么"便宜"。真实数据见下。

| 背景实现 | 背景开销 | 整帧（板端实测） | 备注 |
|---|---|---|---|
| 逐线 affine（原路径） | 11.6M | — | 72 条斜线各付 570x119 包围盒 + 每 32 像素块一次 dst 读 |
| 平铺 wrap + ADD | 8.1M | — | 全屏 bbox，每块一次 AXI dst 读突发，延迟主导 |
| **平铺 wrap + flags bit1（只写、KEY 跳底色）** | **~1.7M** | 见下表 | 3 条命令画完三层网格；底色=key 所以不覆盖其它层 |

板端实测（真板，640×480/ARGB8888/100 MHz，`cycles` 计数器，本轮新 app）：
| 阶段 | 引擎 cycles/帧 | 帧率 |
|---|---|---|
| 开局（boss CREATING，~41 条命令） | 2.24M | 22.4 ms ≈ **45 fps** |
| 中期（~240 条命令） | 4.7–4.9M | 48 ms ≈ **21 fps** |
| 弹幕密集期（tick 864–1344，中位） | 7.8M（峰值 27.9M） | 78 ms ≈ **13 fps**（最差 3.6 fps） |

清屏 + 三层背景 = 1.23M 像素、约 2.2M cycles（≈1.8 cycle/px，正好是引擎吞吐），
**已经是 60 fps 预算（1.66M）的 1.3 倍**；再往上被"每 32 像素块一次 dst 读突发"卡住（ADD 类元素）。
要真到 60 fps，得改 AXI 读路径（多 outstanding）或给 ADD 密集元素换更省的表示 —— 见文末。

**本轮同时做掉的三件事（连同两个真 bug）**

1. **RTL：`cfg_flags[1]` = 只写 affine 源**（源按 KEY 处理、跳过每块的 dst 读突发）。
   描述符第 19 字：bit0 = wrap 平铺，bit1 = 只写（op 强制为 KEY，`aff_dst_read=0`）。
   改 `board/rtl/blit_dma_v2.v`（`rtl/` 同步），TB 新增"wrap+key 只写"用例：
   同一形状 blend 用 12 次 AR、key 只用 4 次（stage 每行 1 次）→ 证明确实没读 dst。
2. **RTL bug：`cfg_sw`/`cfg_sh` 的 6 位截断**。wrap 的"是否 2 的幂"判断与平铺行距都用
   `cfg_sw[5:0]`，而 **64 在 6 位里是 0** —— 于是 `sw_pow2=0` → `dims_aff_ok` 失败
   （每帧 `error 1`），且平铺的每行都塌到第 0 行。改成 7 位的 `sw_m`/`sh_m`；
   TB 新增 `affine wrap64` 用例（sw=64/sh=32，dst(5,3) 必须取自 tile(5,3)），
   回退修复会 `FAIL affine wrap64 ec=1`，修复后 PASS。
   **PC 模型用的是全宽判断，所以这个 bug 只在板端暴露** —— 这正是"仿真过不代表上板过"的例子。
3. **PC 主程序的 `mode` 遮蔽**：`main` 里的局部 `mode` 遮住了全局 `mode`，`--mode` 参数
   对游戏逻辑一直无效（只有 `player_init` 收到）。已修（局部改名 `gmode`）。

**游戏侧补齐（原先的"未清项"）**

- **HUD 点阵字**：`sim/letter_sim.{c,h}` + `sim/letterdata_sim.h`（原版 `letterdata.h` 一字未改）。
  字形是"若干实心小方块"，直接落成引擎的 SOLID 矩形，零新增素材。接上 `drawBossState`：
  计时器（`drawTimeCenter`）+ 血条上的护盾值/换弹幕护盾值（`drawNumCenter`）。
  板端帧缓冲统计确认：`grid ~8600 px、timer 352 px`（ATTACKING 时出现）。
- **IKA/GW 自机弹**：`sim/shot_sim.{c,h}` 移植 `shot.c`（`addShot`/`moveShots`/`drawShots`，
  IKA 命中扣 64、GW 扣 30），绘制走图集 `shot_c0..c2` 精灵（`d2_shot`）。
  触发点照原版：IKA 吸收同色弹（`foe.cc` 的 `ship.absEng++`）→ 自机发跟踪弹；
  GW 反射范围内弹 → `addShot(color=2)`。foe 侧顺带补了 IKA 的**弹色收敛**
  （`fe->color--` 后 `&=1`）与电池换弹幕翻色，否则自机永远匹配不上颜色。
  foe_sim 用一个可选回调 `g_foe_ship_hit` 把这段接进来，独立工具（boss_sim/fix_driver）不受影响。
  PC 实测：NORMAL 0 颗、IKA 32 颗/900 帧、GW 1 颗/900 帧（都生成了并画出来了）。
### 上板状态与固化（2026-09-14 第二轮）

**JTAG 验证（本轮的验收口径）**：`program PASS`；不再有 `engine error`（旧位流每帧 1 条，
根因是上面的 wrap64 截断）；引擎周期见上表；帧缓冲统计确认背景网格（~8600 px）与
boss 计时数字（352 px，ATTACKING 时）真的在画。

**Flash 现状（2026-09-14 第十一轮更新：已是最新）**：`0x000000` = 含 op6 MAX 的位流
（810531 行 / 791 KiB），`0x380000` = 本轮 app（`QBAP` + 509452 B）。冷启动实测
`running application from SPI flash, len=0007c60c` + `uf 0` + 无 `engine error`。
固化命令（`flash_tool.py` 的 `active` 在本板走不通 —— 见 `board/AGENTS.md`，必须用
`write` 走 jtag_bridge）：

```bash
python board/tools/make_flash_app.py firmware/build/game.bin board/tmp/qb_game.bin
cd board && python flash_tool.py write 0x0 outflow/riscv_hdmi.hex $(wc -l < outflow/riscv_hdmi.hex)  # 位流（行数=字节数，efx hex 一行 1 字节）
cd board && python flash_tool.py write 0x380000 tmp/qb_game.bin     # app  -> flash 0x380000
python tools/boot_trace.py board/outflow/riscv_hdmi.bit 25 --no-spam  # 等价上电的冷启动验证
```
`hex` 文件的字节数 = 行数（一行 2 个 hex 字符）；回退用的已验证镜像存在
`board/tmp/bit_op6_verified.hex` 与 `board/tmp/qb_game_op6_verified.bin`。

### 性能剖析（2026-09-14 第三轮：先量后改）

**一帧的四段（板端 CLINT，100 MHz，1 tick = 10 ns）**：

| 阶段 | 轻载(tick 0) | 中(tick 64) | 重(tick 128) |
|---|---|---|---|
| upd 游戏更新（弹幕 VM/boss/foe/自机/碎片） | 1.5 ms | 1.7 ms | 3.1 ms |
| **build 命令生成（draw2）** | **7.0 ms** | **22.6 ms** | **75.4 ms** |
| eng 引擎执行 | 14.2 ms | 20.8 ms | 40.4 ms |
| wait present+vsync | 0.5 ms | 0.5 ms | 0.5 ms |
| 合计 | 23 ms ≈ **43 fps** | 45 ms ≈ 21 fps | 119 ms ≈ **8 fps** |

`build` 段的分节（重载，32 帧均值）：**boss 51.9 ms** / frag 9.6 / hud 4.7 / laser 2.0 /
bg 1.2 / bullet 1.0 / ship 0.15 ms。也就是说 **CPU 侧是引擎的 1.9 倍，而其中 69% 是 boss 的绘制**。

**根因（不是算法，是调用开销）**：RV32IM 无 FPU + 板端 `-fno-builtin`，每个浮点运算都是一次
libgcc/libm 调用；这颗核上**一次库调用约 2k 周期**（很可能没有 I-cache，调用即取指缺失）。
一次 `emit_cell`/`w2sx` 要 30+ 次浮点运算 → 单次绘制 ~6 万周期。
参考量级：`emit_cell` 每帧 ~165 次、`d2_square` 40 次、`line` 44 次，却吃掉 75 ms。

**本轮做掉且验证过"逐像素等价"的优化**（PC 上 A/B diff = 0）：
- cell 指针表 + 1024 角度 sin/cos 表，替掉每精灵的 `snprintf` 拼名 + 85 次 `strcmp` + `cosf/sinf`；
- `emit_cell` 里 `fabsf/floorf/ceilf/lrintf` → 位运算/整数比较/直接转换（`-fno-builtin` 下它们全是库调用，
  而 newlib 的 `lrintf` 还会经 double/rint）；实测只省 6%，说明主因在调用次数而非单个函数；
- `QD(v) = (double)v / 2^48` → `(float)v * 2^-48`（1 次转换 + 1 次乘法，且逐像素等价）；
- `w2sx/w2sy` 的 z==0 快路径（透视系数恒为 1.0，跳过软浮点除法）；
- 旋转×均匀缩放的精灵改走 **整数 s16.16 快路径**（正变换查表×scale，反变换有解析解 `M⁻¹=R(θ)/s`，
  只需 1 次浮点除法；PC A/B 差 165/307200 = 0.054%，都是精灵边框 1 px 的取舍）。

**还没做的（按性价比排序，都能算出预期收益）**：
1. **boss/frag 绘制整体定点化**（最大的一笔）：`draw_wing_engine`/`draw_ewing_engine`/`d2_square`/
   `d2_line` 现在把 Q16.48 顶点转成 float 再过 `w2sx`，每帧几百个顶点 × 30+ 次库调用。
   改成 Q16.48 全程整数（投影 = 一次乘加、反查 = 一次 int64 除法）后，build 预计 75 → ~15 ms，
   整帧降到 ~60 ms（16 fps），届时**瓶颈翻到引擎侧**。
2. 引擎侧 40 ms：去掉整屏清屏（给 RTL 加 `cfg_flags[2]` = 不透明 COPY，第 0 层背景兼做底），
   配合本轮已做的"背景只铺场地"，预计 40 → ~25 ms。
3. CPU 与引擎重叠（双描述符环）：等 `desc_done` 的那 40 ms 里 CPU 其实在空转。
4. 60 fps 仍需要读路径（多 outstanding / 长 burst）——属于"两工程合并"量级。

**结论**：这一轮把整帧从 ~180 ms（5.6 fps）降到 119 ms（8 fps，重载），
真正的 60 fps 需要上面第 1、2 步都做完（预计 ~35 ms→28 fps），第 4 步才是最后一块。

### 用上 SoC 里"已有但被关掉"的资源（2026-09-14 第四轮，最大的一笔）

**结论：CPU 侧的命令生成从 75 ms 崩到 11 ms（7 倍），整帧 119 → 53 ms（重载 18 fps），
轻载 23 → 18 ms（53 fps）。用的是芯片本来就有的资源，没加一行算法。**

`board/ip/soc/settings.json` 就是 SoC 生成器的全部选项（`ipm/component.pickle` 里有每个
选项的说明）。查出来被关着的有：

| 选项 | 原值 | 现值 | 作用 |
|---|---|---|---|
| **`FPU`** | `1'b0` | **`1'b1`** | 实例化硬件浮点单元（`FPEXT=1` → F+D）。原先所有浮点都走 libgcc 软浮点 |
| `ICacheSize`/`ICACHEWAY` | 4 KB / 1 路 | **32 KB / 8 路** | 约束是 `size <= ways*4096`（每路 4 KB 上限），所以 32 KB 必须配 8 路 |
| `DCacheSize`/`DCACHEWAY` | 4 KB / 1 路 | **16 KB / 4 路** | 同上 |
| `BARREL_SHIFTER` | `1'b0` | `1'b1` | 变量移位一条指令（原先多周期） |

**重新生成 SoC 的方法**（IDE 内部走 gRPC，没有独立 CLI flow）：
`board/tools/regen_soc.py` —— 起 `ipm_server.py`，调 `GenerateIP(settings_json, project, device, family, peri_xml)`。
注意三点：① `GenerateIP` 只在 `<ip>/ipm` **不存在**时才真的生成（那是"已生成"标记，要先删）；
② 子进程必须带 `PYTHONHOME=<efinity>/python311` 和 `EFINITY_USER_DIR_INI`（脚本已处理）；
③ 缓存尺寸的枚举/约束写在 `ipm/component.pickle` 里，写错会被 `VALIDATE_PARAMS` 拒掉
（日志在 `~/.efinity/log/<时间戳>/efxIP_grpc.log`）。

**踩到的两个坑（都会让板子起不来 / app 一跑就死）**：
1. **loader 的 RAM 初始化文件被一起重生成**：新 RTL 变成 `reg [7:0] ram_symbol0..7 [0:511]`
   （8 lane × 512，64 位数据宽度），而 `build_boot.ps1` 按旧几何（4 lane × 1024）写；生成器还塞了
   它**自己的默认 loader**（不是邻居那套 APP1/ASET/QBAP + Flash 启动协议）。
   修法：`board/tools/ram_init_new_geom.py` —— 用 `build_boot.ps1` 从**邻居的 loader 源码**
   （`firmware/start.S` + `boot.c`）编出 `boot.bin`，再按**新几何**写 8 个文件到三个目录。
   验证：`boot_trace.py` 能看到 `BOOT: on-chip loader (flash boot + UART update)` 就对了。
2. **`mstatus.FS` 复位是 0（FPU Off）**：此时执行任何浮点指令都是非法指令异常 → app 静默死。
   必须在 `firmware/start_app.S` 里 `csrs mstatus, 0x2000`（FS=Initial）后再用 FPU。

**工具链侧**：`firmware/build_game.sh` 改成 `-march=rv32imf_zicsr_zifencei -mabi=ilp32f
-ffp-contract=off`（工具链自带 `rv32imf_zicsr/ilp32f` 等硬浮点 multilib）。app 体积顺带小了 9 KB
（软浮点库不再被链进来）。**硬浮点版与软浮点版的命令数逐 tick 完全一致**（tick 128 都是 241 条），
说明渲染流没变、只是快了。

**资源占用**（place 报告）：LUT 24.8%、Memory Blocks **192/256 (75%)**、DSP 30% —— 放得下。

### CPU/引擎并行（第四轮：RTL 已就绪，驱动侧待接）

剖析显示瓶颈已翻到引擎侧（eng 39 ms 占整帧 74%，CPU 只剩 11 ms）。要"不让 CPU 空转"，
需要双描述符环：CPU 在引擎画第 N 帧时准备第 N+1 帧。**卡点是 RTL 的 APB 写策略**：
busy 期间除了 scratch 一律拒写，所以 CPU 根本写不进下一帧的 `desc_base`/`desc_count`。
本轮已改掉两处（都有 TB 用例兜底）：
1. **门铃时锁存 `qf_base`/`qf_count`**（`QF_AR` 与批结束判断都用锁存值）→ 中途改写不影响本批；
2. **放行 busy 期间对 `0x6c`/`0x70` 的写**（门铃 `0x08` 仍受 `!busy` 约束，批仍串行执行）。
TB 新增用例：门铃后立刻写 `desc_count=99`、`desc_base=另一个环`，本批仍必须只执行 3 条 → PASS。

剩下的是**驱动 + 主循环**（纯软件）：`blit2_ring_select(i)` / `blit2_doorbell()`（只敲门铃不等）/
`blit2_wait_done(target)`，主循环改成"建第 N 帧 → 敲门铃 → 等 N-1 完成 → present N-1 → vsync"。
预期整帧 53 → ~41 ms（24 fps）。

### CPU/引擎并行已接通（2026-09-14 第五轮）

双描述符环 + 异步提交（**纯软件**，RTL 前提上一轮已就绪）：建第 N 帧命令时引擎还在画第 N-1 帧，
门铃只需等引擎空闲，present 的是已经画完的上一帧。

板端实测（重载相）：**整帧 53 → 38-39 ms（18 → 25 fps）**，轻载 49-58 fps。分段：
| 段 | 时间 | 说明 |
|---|---|---|
| upd 游戏更新 | 2.7 ms | |
| build 命令生成 | 11.5 ms | **完全藏在引擎执行里**（不再串行相加） |
| sub 等引擎空闲 + 门铃 | 24-25 ms | 并行边界：CPU 干完了，等引擎 |
| pres present + vsync | 0.5 ms | |

即整帧 ≈ 引擎时间，CPU 侧已被隐藏。**瓶颈彻底落到引擎（39 ms）。**

**注意**：这一步依赖两个 RTL 改动（门铃锁存 `qf_base`/`qf_count`；busy 期间放行 `0x6c`/`0x70` 写），
它们已在上一位流里，TB 有对应用例（门铃后改写 `desc_count=99` 仍只执行本批 3 条）。**若回退位流，
驱动必须回退到同步提交**。

### 对照赛方"针对性优化"提示的差距分析（还没利用的机会）

| 赛方提示 | 我们已有的 | **还没利用的** |
|---|---|---|
| ① CPU/MCU 算法 → FPGA 并行/流水线 | 渲染已硬件化（仿射平铺 / 6 种混合 / 像素算子 / 20 字描述符队列 / 双环并行）；弹幕 VM 是 Q16.48 定点 | **子弹的生成/移动/剔除做成硬件流水线**：子弹池放 DDR/BRAM，CPU 只跑弹幕脚本的事件层。upd 2.7 ms + 顶点投影仍占 CPU 时间；预期 CPU 再砍一半以上，但工作量大（1-2 周） |
| ② DSP / BRAM / FIFO 提效 | DSP 48/160（FPU+乘法）、BRAM 192/256（I 32KB/8 路、D 16KB/4 路）、引擎侧 32px 深分布式 FIFO | (a) **FIFO 加深到 256/512 px（用 BRAM）→ 长突发**：直击引擎读延迟（同像素"读 dst vs 不读"实测差 **4.8 倍**）；(b) **放大系统 RAM（现在只有 4 KB）把热代码/表放 BRAM**（`RAM_OPT`/`LDSize` 可配）；(c) 空闲的 112 个 DSP 可给自定义指令做定点 MAC |
| ③ RISC-V 软核软硬件协同 | 已做（Sapphire + 自研 blit 引擎 + 队列 + 双环并行） | — |
| ④ **自定义指令** / 硬件加速模块 | **完全没用**（`CustomInstruction = 1'b0`，而 SoC 支持） | 给最内层做一条自定义指令：Q16.48 乘、`sctbl` 角度查表、div255 混合；或一条"块填充/拷贝"指令把 memcpy/清屏卸载给 blit 引擎。**评审点名、SoC 已支持、性价比高** |
| ⑤ 减少外部器件 / 集成度 | 单芯片：SoC + 自研引擎 + HDMI 扫描输出 + SPI Flash 自启动；素材全在片内/DDR | 没有音频通道（原版有音效，移植时砍了）；要补需新增外设 |
| ⑥ 数据通路 / 存储访问 | 背景只写不读、源坐标 wrap 平铺、双环并行、门铃参数锁存、busy 期间可预写下批 | **多 outstanding 读 + 长突发 + 读通道与 scanout 解耦**（引擎 39 ms 里内容部分主要是 dst 读延迟）；CPU 主口仍是 32 位（DDR 侧已是 128 位） |
| ⑦ 资源/频率/延迟/吞吐/**功耗**测试分析 | LUT/BRAM/DSP 占用、引擎 cycles、帧率、四段延迟分解、自检与描述符预检 | **功耗分析完全没有**（Efinity 命令行没有 pwr flow，需 IDE）；**时序余量(slack)没正式提取**（报告在 `outflow/riscv_hdmi.pt_timing.rpt`）；吞吐/延迟还没整理成正式表格。**评审明确要求，补起来最便宜** |
| ⑧ 小型化 / 低功耗 / 高可靠 | — | **空闲时钟门控**：引擎在 CPU 建命令的 ~14 ms/帧里完全空转（低负载时更久）；`PeriFrequencyEnable`（外设时钟分频）现在没使能；高可靠方面已有"发射侧描述符自检 + TB 握手计数不变量" |
| ⑨ 运行频率 | 100 MHz，PnR 通过 | **看 slack 决定能否提到 133/150 MHz → CPU 与引擎同时线性受益**，零算法改动，是全局加速里最便宜的一刀（前提：时序有余量） |

**建议的下一步顺序**（按性价比）：
1. **提频**：先读 `outflow/riscv_hdmi.pt_timing.rpt` 的 slack；若有 25% 余量，100→133 MHz 直接把
   39 ms 变 ~29 ms（34 fps）。改 `Frequency` + SDC，重出位流即可。
2. **FIFO 加深 + 长突发**（RTL）：预期引擎 39 → ~25 ms。
3. **自定义指令**（评审点名）：一条定点 MAC 或块拷贝，把 VM/渲染最内层加速 2-5 倍。
4. **补第⑦项报告**：功耗（IDE）、slack、吞吐/延迟表格 —— 交付物性质，便宜。
5. 子弹硬件化（最大但最贵，1-2 周）。

### 上板实测暴露的问题：重载阶段引擎 369 ms/帧（2026-09-14 第六轮）

固化到 Flash 后（位流 @0x0 + app @0x380000）冷启动实测，**两段性能**：

| 阶段 | 引擎 cycles/帧 | 帧时间 | 帧率 |
|---|---|---|---|
| 常规（stage3 到 tick ~790） | 3.7M | 38-39 ms | **25 fps** |
| 轻载（boss CREATING） | 1.4M | 17 ms | 57 fps |
| **重载（tick 795 起，某一攻击段）** | **36.9M** | **369 ms** | **2.7 fps** |

重载段的直接证据（板端串口，慢帧逐帧上报）：
```
tick 795 cmds 251 sub 200017 us                       # submit 等引擎空闲 200 ms
tick 796 cmds 250 cycles 36928208 upd 144644 us wait 142 ms
```
CPU 侧完全正常（upd ~3 ms、build ~12 ms 且被隐藏），**是引擎被拖住**。原因：该攻击段有
~155 条碎片"滚动线段"命令（`calls/frame: line 155`），每条是一个旋转四边形，
包围盒数万像素；引擎按包围盒付费，且 ADD 类元素的仿射路径**每 32 像素块要读一次 dst**
（单 outstanding、与 scanout 共用读通道）——这就是之前测到"同像素读 vs 不读差 4.8 倍"的那条路。
修它的手段（按性价比）：① RTL 多 outstanding 读 + 长突发（FIFO 加深，直线打击这条）；
② 把碎片线段按"细分成小段/轴对齐近似"降低包围盒；③ scanout 与 DMA 读通道解耦。

**本轮同时修掉一个自造的诊断 bug**：`blit2_ring_wait` 原来有 2 s 超时，在慢阶段 CPU 合法地
等 >2 s 时会（a）误报 `engine error 57005`（0xDEAD），（b）更危险的是超时返回后会**复用引擎
正在读的环**（画面踩踏）。现在改成真等待 + `wait N ms` 观测字段，且慢帧（>100 ms）逐帧上报，
方便在板上直接看引擎的每帧代价。

### 第六轮：上板试出来的三个问题（都已修，已固化）

用户实测反馈的三件事，逐条定位并修复：

**① 自机不能左右移动** —— 移植时把 `ship.c` 的 `getPadState -> shipMv[8]` 那段整段省略了，
`ship.x/ship.y` 在代码里从来没被赋值。现在补上：`player_set_input(dx,dy,shoot)` +
`player_move` 里照原版实现方向映射（`shipMv` 表、8 方向合并规则、`±(FIELD_*_8/2 - 1024*3)` 钳位）。
板端由 **UART 按键**驱动：`a/d/w/s`（或 `h/l/k/j`）移动，空格切换射击。
PC 仿真默认不喂输入（保持与参考对拍口径一致）。

**② Boss 的弹幕不打自机** —— 瞄准一直是写死的 `g_aim_fix = 90°`（正下方）。原版是
`getPlayerDeg(foe->pos) = getDeg(ship.pos - foe->pos)`。现在 `cb_aim_direction` 用
`runner->user`（就是开火的那个 Foe）算真实方向；用 `g_aim_use_player` 开关区分：
游戏两端打开，`fix_driver`/`boss_sim` 等对拍工具仍用固定 aim（否则与参考实现口径不一致）。

**③ 跑到某个地方就"卡住"** —— 不是死机：stage 3 从 tick 794 起，包围盒从 737k px/帧跳到
**7.18M px/帧**（10 倍），板端帧时间 39 ms → **342 ms**（2.9 fps），持续几十秒，看起来就是静止。
PC 仿真（修好参数解析后，seed 与板端一致）逐帧确认了这个尖峰。根因：碎片的**斜线段按包围盒付费**，
45° 长线的包围盒 ≈ L²/2。修法（纯渲染侧）：**把长线沿长度切成 ≤48 px 的小段**，
每段取贴图沿长度方向的 v 子矩形（密度不变、贴图均匀，视觉无缝），总面积 ≈ 1/k。
实测板端：**352,047 µs → 18 µs**（该段帧时间 342 ms → 23-30 ms，33-43 fps，快 11 倍）。

**顺带两个结果**：
- 试过把 `axi_read_mux` 从"scanout 严格优先"改成轮转：**没测出差别**（重载段仍 342 ms），
  说明当时不是读通道被 scanout 抢占。改动保留（更公平、板上验证无副作用），但记为负面结果。
- `blit2.est_cycles` 在异步提交下**不可靠**：门铃会清零 cycles 计数器，读到的常是下一批的残值
  （同一场景曾读到 36.9M 与 0.96M 两个值）。判断引擎开销要看 CLINT 的 `sub` 段，不要看这个寄存器。
- PC 端 `frame_sim` 的位置参数解析有个哨兵 bug（`startStage==3` 当"没设过"用），
  传 `stage=3` 时会把 mode 也写进 stage —— 已修（我自己的多组测量因此跑错过关卡）。

### 第七轮：又一批"和原版不一样"的地方（用户实测指出）

**① boss 停在画面正中（原版在上方）—— 真 bug，已修**
`createBoss` 的巡逻路径点 `mpx/mpy` 是"围绕 `boss.y`"生成的，而原版是 `initGame → initBoss`
先把 `boss.pos` 设成 `(0, BOSS_INITIAL_Y=-FIELD_HEIGHT_8/3)` 再 `createBoss`。
本移植把 `boss.x/y = BOSS_INITIAL` 那两行留在了**独立工具 `boss_sim` 的 main 里**
（`#ifndef BOSS_SIM_NO_MAIN`），游戏路径（`frame_sim`/`shell_sim`）直接调 `createBoss` ——
于是路径点围绕 `boss.y=0` 生成，boss 一直待在屏幕正中。
实测对比（只画 boss 的渲染 vs 原版实机截图）：
| | boss 像素 y 范围 | 垂直重心 |
|---|---|---|
| 原版截图（3 张） | 65..95 | ~74-84（占屏 15-17%） |
| 修复前 | 232..334 | 248-272（48-57%） |
| **修复后** | **74..106** | **90（15-22%）** ✓ |
修法：把位置初始化放进 `createBoss` 开头（对所有权重成立）。

**② 瞄准 —— 核对过，是对的**
原版 `foecommand.cc: FoeCommand::getAimDirection() { int d = getPlayerDeg(foe->pos.x, foe->pos.y); }`，
`ship.c: getPlayerDeg(x,y) = getDeg(ship.pos.x - x, ship.pos.y - y)`。
本移植 `cb_aim_direction` 用 `runner->user`（开火的那个 Foe）算 `getDeg(ship - foe)` —— 一致。

**③ 开机动画 —— 原版有，本移植没有**
原版 `rr.c` 的 `TITLE` 状态：`drawTitle()`（logo/菜单）+ `drawSideBoards()` + 背景里跑 **attract demo**
（`attractmanager.c` 的演示模式，boss 自己打）。本移植的 `shell_sim` 里这套流程是有的
（TITLE→IN_GAME→STAGE_CLEAR/GAMEOVER），但**板端 app 直接从 stage 3 开打**，没有标题/演示。

**④ 其它已知的和原版差异（按影响排序）**
1. **自机不会被打死**：`destroyShip`/命数/GameOver 没移植 —— 子弹穿过自机，没有受击/死亡/复活。
2. **没有炸弹**（NORMAL 的 bomb 键）、没有 PSY 的 graze 量表、IKA 力场圈 / GW 反射圈的视觉
   （`drawCircle`，图集里没有对应素材）。
3. **HUD 只有** boss 计时 + 护盾数字；原版的**侧栏**（分数 / 残机 / 炸弹数 / 关卡号 = `drawSideBoards`
   + `drawScore` + `drawRPanel`）没做。
4. **没有声音**（原版所有音效砍掉了）。
5. 输入只有移动 + 射击开关（没有暂停、没有选关/选模式）。

### 第八轮：补上"自机受击/死亡/命数"与"标题+演示"（用户要求）

**① 自机受击 / 死亡 / 命数**（原版逐字移植）
- `foe.cc` 的子弹×自机碰撞检测（位移线段到自机点距离，整数运算含同样的溢出行为）→
  `player_foe_hit()`；命中吃掉那颗弹（原版 `removeFoe`）。
- `ship.c` 的 `destroyShip`/`resetPlayer`：无敌期内无效；命中后出自机碎片、
  `shipUsed++`、掉命（`left--`）、给 240 帧无敌并清屏弹；命数 < 0 → GAME OVER。
- 无敌/命数常量与原版一致：`SHIP_INVINCIBLE_CNT_BASE 240`、`SHIP_HIT_WIDTH 300*300`、
  开局 `left = 2`（`attractmanager.c: initGameStateFirst`）。
- 板端实测（串口状态序列，`st`/`lives` 打进日志）：
  `st1 lives2` 开局 → `lives1` 被打中 → `lives0` → `st2` GAME OVER ✓

**② 标题画面 + 演示 + 结算**（原版 rr.c/attractmanager.c 的流程）
- 状态机 `TITLE / IN_GAME / GAMEOVER / STAGE_CLEAR`，板端 app 现在**开机进标题**。
- TITLE：`drawTitleBoard` 的 logo（350,78)-(470,114)）+ 45 格关卡菜单（4 模式 + 40 关 + QUIT，
  选中框用 `titleCnt` 呼吸放大）+ 背景跑 **attract demo**（只跑 boss/foes/background，无自机、无碰撞，
  `left = -1` —— 与原版 `initTitle` 一致）。
- 操作：**方向键在格子上移动**（左右在同档 4 关内移，上下跳档），**回车/空格开始**；
  游戏中 `a/d/w/s` 移动、空格切射击；GAME OVER 后 900 帧或按任意“按钮键”回标题。
- GAMEOVER：原版 `drawGameover` 的 "GAME OVER" 文字（从上方滑入 + 同样的配色/字号）。

**还没做（下表里剩下的）**：STAGE_CLEAR 的分数结算画面、侧栏 HUD（分数/残机/炸弹数/关卡号）、
炸弹与 graze、IKA/GW 的力场/反射圈视觉、音效。
**PC 端口径**：`frame_sim` 的 PC main 仍是"永远 IN_GAME、无碰撞"（测量用）；
死亡/命数/标题这些只在板端壳里（PC 与板端的这处差异是刻意的，记在这里）。

### 第九轮：关卡/模式/弹幕密度（回答"只是打一个 boss 吗 / 有满天飞的弹幕吗"）

**内容量**：原版有 **40 关 × 4 模式**（NORMAL/PSY/IKA/GW），每关的 boss 骨架与弹幕按关卡种子
程序化生成（布局不同），一局之内 boss 还会"换弹幕"（`boss.patternIdx` 的 pattern change）。
标题的 45 格菜单可以选任意一关；模式格选 NORMAL/PSY/IKA/GW。

**实测弹幕密度**（PC 仿真，每帧命令数峰值，NORMAL）：
| 关卡 | 峰值弹命令 | 峰值总命令 | 峰值包围盒 |
|---|---|---|---|
| stage 3 | ~300 | 383 | 0.86M px |
| **stage 16** | **1,225** | **1,303** | 1.23M px |
| stage 39 | ~870 | 956 | 1.44M px |
四个模式都出弹（stage 16 峰值）：NORMAL 902 / PSY 363 / IKA 401 / GW 615。

**板端随密度变化的帧时间**（标题演示，stage 16，串口实测）：
| 命令数 | upd | build | sub | 帧时间 |
|---|---|---|---|---|
| 334 | 2.7 ms | 12.3 ms | 29.8 ms | 45 ms（22 fps） |
| 494 | 4.9 | 16.1 | 34.3 | 55 ms（18 fps） |
| 814 | 4.3 | 23.6 | 40.7 | 69 ms（14 fps） |

**这一轮修的三处**：
1. **菜单走不到模式格**：原来"从最上一排往上"直接跳 QUIT，选不到 NORMAL/PSY/IKA/GW。
   现在按原版 `moveTitleMenu` 的逻辑：上排再往上进模式格（-4..-1），模式格上按按钮 1 切模式，
   按钮 2（UART 映射成 `m` 键）循环切模式；换格会重起演示（原版 `initTitleStage`）。
2. **板端只烘了一组弹幕**：`bake_board_assets.py --modes` 原来是 `normal`，其它模式没弹。
   现在 6 组全烘（68 文件 / 63.2 KiB），app 508 KiB，仍 < 640 KiB 上限。
3. **我自己引入的构建脚本 bug**：改 `MODES` 那行时把同一行的 `STAGE=...; MODE=...` 注释掉了
   （`-DRR_MODE=` 变空 → 编译报 "expected expression before ';'"）。已修，并把 STAGE/MODE 分行。
4. 默认选中关改成 **stage 16**（`RR_TITLE_DEFAULT_STAGE`），开机演示就是弹幕最密的展示关。

**自机没有血条——原版也没有**：自机是一碰就死 + 240 帧无敌闪烁，命数 3 条（`left=2`+当前这条）；
画面顶部那条横条是 **boss 的护盾**（`drawBossState` 的 `drawBox`），不是自机血条。
原版 `ship.h` 里确实没有 HP 字段。

### 第十轮：板载按键 / 闪烁 / boss 亮度 / 子弹亮度（用户实测反馈）

**① 板载 4 个物理按键一直没绑（原来只有串口按键）—— 已绑**
`SYSTEM_GPIO_0_IO_CTRL = 0xf8015000`，**低有效**；约定照邻居 `board/firmware/ecs.c` 的注释：
**KEY1=上 KEY2=左 KEY3=下 KEY4=右**（丝印 KEY1..4）。
- 移动：四个键直接对应方向（按住=持续），串口 `a/d/w/s` 同样有效；
- 标题菜单的确认：~~KEY1+KEY2 同时按~~ → **第十一轮已按访谈改成单键（KEY3=开始）**，见下文；
  切模式同理改成 KEY1 单键（原 KEY3+KEY4 组合已废弃）；串口 回车/空格、`m` 仍然有效；
  4 个键都有方向用途，所以标题里改用"单击 + 边缘检测"（按住不重复触发）；
- 自机默认自动射击，所以不需要"开火键"；
- 按键变化会打一行 `[rr] keys X`（十六进制位），方便核对接线是否通。

**② 画面一闪一闪 —— 找到一个真 bug + 改成三缓冲**
`blit2_wait_vsync` 的超时写成 `> 50000u`，而 `blit2_hal_tick()` 是 100 MHz（1 tick = 10 ns）
→ 只有 **0.5 ms**（注释以为是 50 ms），于是"等 vsync"每次都立刻超时返回：present 落在显示帧的
任意位置。修成 5,000,000（50 ms）后 `pres` 从 0.5 ms 变成 6-14 ms（真在等），但每帧白等最多 16.7 ms。
于是照邻居固件的做法改成**三缓冲**（FB2 = 0x480000，scanout 只接受这三个基址）：
画完的帧在"扫描输出不忙"时换页 → 不等 vsync、也不撕裂。
实测：`uf 0`（scanout 欠载计数恒为 0）、显示 **59.4 Hz**、`pres` 12-17 µs。

**③ Boss 图样亮 4 倍 —— 原版是 25% alpha**
原版 `screen.c: drawSquare` 是 `glColor4ub(r, g, b, 64)`（加算下很暗），我原来给 `255`。
已改成 `64`。"错位"另查：长线切段是**像素级一致**的（`RR_LINE_NOSPLIT` 开关 A/B maxdiff = 0），
不是切段的锅。

**④ 子弹亮度：实测比原版亮 ~15%（不是过曝级别）**
板端抓帧 vs 原版实机截图（同一统计口径，只取场地 x160..480 的彩色像素）：
| | 彩色像素数 | 通道均值 | >200 饱和占比 | 亮度均值 |
|---|---|---|---|---|
| 原版截图 ×4 | 8,289-10,418 | (134,120,83)-(146,129,100) | 21-25% | 113-125 |
| **板端（stage 16）** | 19,879 | (163,140,98) | 27.9% | **134** |
核心/描边量级一致（原版也是加算 alpha 255）；差别在**光晕更多**（图集 cell 是软光斑，原版是矢量描边）
以及**弹更多**（stage 16 比那几张原版截图密 ~2 倍）。要"更接近原版"可以把弹的 ga 调低
（比如 200）或把图集 cell 的 alpha 边缘做硬一点 —— 属于观感调参，等确认再动。

**截图工具**：`p` 键冻结画面并从串口原样吐 640x480x4（`tools/grab_frame.py` 接收，约 107 s），
已用它抓过两帧（`board/tmp/shot_game.*`、`board/tmp/shot2.*`）。

### 第十一轮：按键改单键确定 + 子弹叠加改 MAX（访谈决策 → 实现 → 上板验证）

**访谈（grillme）定下的四条**（用户："能动但开不了局" 的反馈之后）：
① 标题里 **KEY3(下)=开始**（单键确定，好按）；② 只改**子弹**的混合，别的元素不动；
③ 只去掉**叠加溢出**（不是整体调暗）；④ 留 `-DRR_BULLET_ADD` 编译开关，一键回退到加算。

**引擎新增第 6 种像素算子 MAX（lighten）**：`out = max(dst, div255(src*a))`，写门 `a!=0`。
- RTL：`rtl/pixel_operator_v2.v` 加 `OP_MAX=3'd6` + `mix_max()`；`rtl/blit_dma_v2.v` 的
  `dims_aff_ok` 从 `afop 3..5` 放宽到 `3..6`（op7 的 afop 字段注释同步更新）。
- PC 模型：`sim/blit2_sim.{h,c}` 同步（`AF_MAX=6`），自检新增
  **T9 affine afop=6 MAX**（亮底取大 / 暗底取 src / a=0 不写）→ `blit2_selftest: PASS`。
- RTL TB：`board/tests/tb_blit_dma_v2.sv` 新增同口径的 "affine afop=6 MAX" 用例（TB ALL PASS）。
- 游戏侧：`sim/draw2_sim.c` 的 `d2_shape` 用 `D2_BULLET_AFOP`（默认 `AF_MAX`，
  `-DRR_BULLET_ADD` 时 `AF_ADD`）；**只有子弹**换，背景/boss/自机/碎片不动。

**证据一：PC 同内容 A/B**（stage16 mode0 400 帧；两版命令流逐条一致：平均 533.7 条/帧、峰值 971，
说明只换了像素算子，几何没动）：

| 帧 | 受影响像素 | ADD 侧顶到 255 | 其中"纯叠加造出来的过曝" | MAX 侧近白像素 | ADD 侧近白像素 |
|---|---|---|---|---|---|
| tick 200 | 14,717 | 12,583 | 3,800 (25.8%) | 1,111 | 10,906 |
| tick 360 | 40,975 | 29,315 | 8,247 (20.1%) | 1,092 | 20,345 |

"近白"= 三通道都 ≥250（最刺眼的过曝斑）。同一帧 MAX 比 ADD 少 **9-19 倍**近白像素；
非背景像素数完全相同（67,792 vs 67,792）——**几何不变，只是不再溢出**。
（工具：`tools/ab_bullet_overexpose.py`、`tools/analyze_frame.py`）

**证据二：板端抓帧对比**（老固件=ADD，新固件=MAX；两张帧内容不同，只看统计特征）：
近白 4033 → **1884**（-53%），纯白 3853 → 1813，非背景像素 46787 → 49825（内容量级相当）。

**标题提示排版**（可发现性；用 `sim/glyph_bbox.c` 量出点阵字几何）：
点阵字只支持 `0-9 A-Z . - +`，其它字符落到兜底字形 37（基线小横线）—— 所以提示串里的分隔符
只用一个横线，写成 `KEY3-START   KEY2-KEY4-SELECT   KEY1-MODE`（41 字符）。
ltSize8 时字高 19、字距 13.6 px ⇒ 41 字符 = 558 px → x=41 居中、y=148
（logo 占 78..114、关卡格子从 162 开始）。板端抓帧实测文字带 **y138..158 / x35..563** ✓ 不出屏、不压字。

**上板验证（2026-09-14，已固化）**：冷启动 `BOOT: running application from SPI flash, len=0007c604`；
串口回车开局 `st 0→1 / lives 2`；整段日志 **0 条 engine error、`uf 0`**（同时证明位流真的认 op6 ——
旧位流遇到 afop=6 会每帧报 `engine error 1`）；标题/游戏内帧缓冲都抓到过。

**顺带量清楚的一件事：现在引擎才是瓶颈，CPU 没在空转。**
in-game（stage 3 mode 0、boss 全弹幕）**74 ms/帧 ≈ 13.6 fps**：`upd` 5-8 ms + `build` 24-29 ms +
`sub` 37-43 ms。`sub` 是"敲门铃前等引擎空"的时间，而引擎每帧要 74 ms ⇒ **CPU 的 34 ms 完全藏在
引擎的执行时间里**（双环交替 + 门铃锁存已经生效）。要再快只能从引擎的 DDR 流量下手：
每帧 ~0.9M 包围盒像素（子弹读+写各 4 B）+ 3 层背景整屏 0.92M 像素（4 B 写）+
每帧整屏 clear 0.3M 像素 —— 下一步的三条杠杆见"剩余工作"。

### 第十二轮：背景细线闪烁根因 / 碎片卡顿 / boss 颜色 / 最炫关卡标记

**① 背景网格细线"滚动时抖"的根因：1 texel 宽的线在 1.086 像素/texel 的采样下宽度在 1↔2 像素间跳**
BG3 原来的线判定是 `u[21:16]==0`（texel 下标 mod 64 == 0），也就是**正好 1 个 texel 宽**；
而这一层的映射是 64 texel = 一个 3 世界单位的格子 ≈ 69.6 像素 ⇒ **1 texel ≈ 1.086 像素**。
采样是最近邻、按像素中心取一次：亚像素相位每帧漂移时，同一条线有时盖住 1 个像素、有时盖住 2 个
→ 宽度/亮度来回跳 = 肉眼看到的"细线抖"。原版是 GL **几何线**（光栅化恒为 1 像素），没有这个现象。

修法（RTL + 软件，协议不变）：判定改成"**像素中心到网格线的距离 < 半个像素**"——
`(u mod 64texel) < u_half || (u mod 64texel) >= 2^22 - u_half`，v 同理（周期 32 texel = 2^21）。
阈值 `u_half = 0.5·|∇u| = 0.5·kx/s_ ≈ 0.46 texel`（`v_half ≈ 0.345`），**与平面旋转无关**所以是常数；
软件把它放在 op8 描述符的 **word10/word13**（仿射路径不用的两个字，因此描述符格式/校验都不用改），
`blit_dma_v2.v` 把它们接到 `bg3_engine` 的新端口 `u_half/v_half`。
效果：每条线**恒为 1 像素宽**、位置取最近的像素、按整像素步进 —— 与原版观感一致（网格线平均亮度会略降 ~8%，
因为原来平均是 1.086 像素宽）。

**② boss 被打爆那一帧的 150 ms 卡顿：碎片生成走了 double 软浮点 + 128 位长除**
板上 5 分钟日志分解出：`upd 84 ms`（boss 段）+ `build 66 ms`（frag 段）。
代码里 `boss_sim.c` 的 DESTROIED 分支 `for (j=0;j<16;j++) addBossTreeFrag(t)`，每条边走
`frag_add_line_ofs` → 2 次 `bml_f_div`（逐位长除，RV32 上约 1800 周期）+ `QF((double)v/10000)`
（RV32 无硬件双精度 → 每次约 2k 周期的软浮点库调用）+ double 除法。一帧里几千次 → 84 ms。
修法（纯软件，几何不变）：
- `QF((double)v/FIELD_SCREEN_RATIO)` → `qf_ratio(v)`（整数：`q*2^48 + r*2^48/10^4`，向零截断）；
- `bml_f_mul(ox, sctbl<<48)` → 直接 `ox*sctbl`（恒等，因为 `sctbl<<48` 是整数）；
- `bml_f_div(t, QF(256.0))` → `fix_div256(t)`（半进位右移 8，与 bml_f_div 同式）；
- `QF((double)get_distance_float/2.0)` → `(fix_t)dist_oct<<47`。
逐位对拍（`tools/test_frag_int.py`）：**速度/宽度数值 0 处不一致**；位置最大偏差 1 个 2^-48 单位
（=3.6e-15 世界单位，约 1e-13 像素），极端范围 ≤1.1e-13。视觉无差别，但**涉及碎片的帧 hash 会变**
（碎屑是随机的，重放审计需重新取基线）。

**③ boss 翼板颜色写错**：原版 `drawBossWing` 用 `boss.r/g/b`（受击时 `shape.r/2, 255, shape.b/2`
整只 boss 闪绿），我们写死 `240,240,120` —— 骨架线恰好等于常量所以看不出，翼板不跟着闪。已改为 `boss.r/g/b`。
boss 的**对称性**另行核对：`setBatteryGroupPos`（左右 x 镜像）、`setBossTree`（`right->x=-left->x`）、
调用点（`for i+=2: setBossTree(&batteryGroup[i], &tree[i], &tree[i+1])`）与原版逐字一致，形状对称 ✓。

**④ 标题"最炫关卡"标记（每模式各标自己的）**：`tools/sweep_density.py` 逐关实测
40 关 × 4 模式的峰值在场弹数（PC 仿真，每关 300 帧），每模式取前三，标题里画成
**放大 1.7 倍 + 金色 `(250,205,60)`**：

| 模式 | 最炫前三关（0 基） | 峰值弹数 |
|---|---|---|
| NORMAL | 18 / 16 / 15 | 647 / 520 / 511 |
| PSY | 33 / 17 / 30 | 1017 / 815 / 566 |
| IKA | 26 / 33 / 35 | 654 / 619 / 549 |
| GW | 24 / 28 / 20 | 1020 / 1020 / 930 |

板端抓帧核对：三个金色方块各 289 像素（17×17）落在正确格子坐标上，非最炫关卡 0-11 个杂散像素 ✓。

**⑤ 构建侧的两处调整（装不下 + 优化级别）**：应用长到约 660 KB，链接区 0xA0000 装不下
（溢出 4.7 KB@-Os / 17.8 KB@-O2）→ `firmware/link_app.ld` 的区域扩到 **0xA4000**
（0xA1000..0xB0000 之间本来空着 61 KB，栈仍留 44 KB）；`firmware/build_game.sh` 默认改 **-Os**
（比 -O2 小 13 KB，且对 32 KB I-cache 更友好）。

**本轮未做（下一批）**：boss 绘制段 5.7 ms/帧的整数化 + 出屏剔除（`emit_line_c/emit_cell` 的浮点
bbox 与 LINE_SPLIT）、`desc_problem` 从生产路径摘掉、HUD 0.53 ms。提频上限实测 **111.6 MHz**
（新位流 setup slack +1.037 ns @100 MHz），要提频得先重跑时序与 DDR/HDMI 侧验证。

## 剩余工作（精确交接）

**②b-2 / ②b-3c / ②b-3d / ③b / ④ 主体均已完成**（见上文各节与 `sim/BUILD.md`）。
下面只列真正剩下的、以及可以继续打磨的点：

1. ~~IKA / GW 两个额外模式的自机弹~~ **已移植**（`sim/shot_sim.c`，见上节）。
   仍缺：IKA 的 `drawShapeIka` 变体、IKA 的力场圈 / GW 的反射圈（`drawCircle`，图集里没有
   对应素材，需要时得先出图）；这些只影响观感，不影响弹的性能与伤害。
2. **弹型旋转的逐形状核对**：旋转规则已按 `screen.c::drawShape` 实现
   （t0/t2/t5 用位移方向 `1023-getDeg(pos-ppos)`，t1/t3/t4/t6 用 `cnt*K&1023` 自旋），
   但只用统计验证过；如果要逐形状确认，需要拿原版截图对同一弹型的朝向做目视比对。
3. **壳的交互**：`shell_sim.c` 有完整流程（TITLE→IN_GAME→STAGE_CLEAR/GAMEOVER→TITLE）
   与 40 关的 rank/seed（`initStageState` 逐字移植），但没有键盘输入 —— 选中格由
   `--select` 指定；hi-score 不存盘；标题的"演示模式"只是让 boss 空跑。
4. ~~血条/计时数字~~ **已完成**（`sim/letter_sim.c` + `letterdata_sim.h`，见上节）。
   仍缺侧栏：原版 `drawSideBoards` 的黑色侧板 + 分数/残机/关卡面板（需要 `score`/`left`/
   `scene` 状态与 `drawScore`/`drawRPanel`/`drawString`），本轮只做了画在场地内的
   boss 计时与护盾数字。
5. **RTL 侧**：定点弹幕 VM 目前只在 PC 上验证过，尚未接进 `blit_dma_v2` 命令层；
   `docs/` 里的 `blit2_regs.h` 与固件驱动也还是待办。

### 下一轮的引擎性能杠杆（第十一轮量清楚的数据，按性价比排序）

现状：in-game 74 ms/帧（13.6 fps），**引擎吃的**（CPU 34 ms 已全部藏在引擎里）。引擎受 DDR 流量限制：

| 每帧流量 | 像素量 | 说明 |
|---|---|---|
| 子弹等动态元素 | ~0.9M（读 4B + 写 4B） | 包围盒口径，dst 读比只写贵 ~4.8 倍 |
| 3 层背景平铺 | 0.92M（写 4B） | 整屏 ×3 层，每帧重画 |
| 整屏 clear | 0.31M（写 4B） | `d2_clear` 每帧一次 |

1. **脏矩形 / 带偏移扫描输出**（最大一笔，~23 ms）：背景+clear 每帧重画是因为"清上一帧的动态元素"
   只能靠整屏盖一遍。若改成"只重画上一帧与这一帧动态包围盒的并集"（背景那 3 层在这个并集里重画），
   静态区域完全不碰 → 省掉大部分背景与 clear 流量。前提是背景层要能在任意子矩形上重画
   （现在 `d2_bg_plane_tile` 已支持 x0/y0/w/h 子矩形 + u0/v0 平移，接口现成）。
2. **AXI 数据通路加宽 32→64 位**（~1.5-2 倍上限）：现在每个 32 px 块 = 128 B 读（+128 B 写），
   32 位 @100 MHz 的 AXI 只够 400 MB/s，实测有效 ~276 MB/s。加宽要走 PnR 与 DDR 侧的带宽验证。
3. **时钟 100→133 MHz（不建议现在做）**：本轮 PnR 后 core_clk 的 slack 2.5 ns，但"可分析最高频率"
   只有 133.8 MHz —— 提到 133 MHz 余量几乎为零，风险大于收益（而且只线性 1.33x）。

顺带记：`d2_clear` 的整屏 SOLID 之所以不能简单删掉，是因为 3 层背景是**带 key 的只写层**
（tile 底色 == clear 色 → 跳过不写），层与层之间靠"不写"透出下一层；要省这笔得先让背景层
自带"底色写回"语义（或在没有动态元素覆盖的子矩形上才跳 clear）。

### 本轮修掉的真 bug（备忘，都会影响观感或直接崩）

1. **`FIELD_HEIGHT` 是 480 不是 240**（`ship.h`）→ 越界阈值 ±61440、BOSS 初始 y=-40960
   （对应屏幕 y=82，与 README 早期记录一致）。写成 240 会让 boss 的电池组被误判出界，
   整个弹幕一颗都发不出来。
2. **越界移除要走 `removeFoe`（battery 受保护）**，不是 `removeFoeForced`。
3. **翼板 size 是 `drawBoss` 的副作用**：`crBpn==bpn` 时 `wing.size = crBpl/255`（CHANGE 时 /128）。
   它必须作为状态在每帧更新（DESTROIED 的 ×0.99 衰减依赖它的初值），否则翼板永远是 0，
   boss 只剩骨架 —— 实测补上后画面总亮 +33%、亮线像素翻倍。
4. **morph 子弹换 barrage 时必须更新 `fe->barrage`**：否则它 createBullet 出来的子子弹
   会拿 node 索引去查另一个 parser 的树（跨 parser 越界），实测在 tick≈1006 段错误。
5. **子弹渲染的 `d` 是位移方向**（`1023-getDeg(pos-ppos)`），不是 `fe->d` 指令方向。

## 关键坐标/常量（供后续直接使用）

- 原生比例：`PX = 480/(2*15*tan(22.5°)) = 38.6274 px/世界单位`（`gluPerspective(45)+zoom=15`）
- 世界→屏幕：`x_screen = 320 + wx*PX*15/(15-wz)`，`y_screen = 240 - wy*PX*15/(15-wz)`
- BOSS 初始位：`-FIELD_HEIGHT_8/3` → 屏 y = 82；场地 x∈[160,480)
- 坐标系：树/电池坐标 world 单位、y 向下（原版 `y2 = y - bt->y`）
- `FIELD_SCREEN_RATIO=10000`（pos 为 8.8 定点，等价 1:1 像素映射）
- 场地背景：3 层 Plane，8×16 格，3×2 单位，z=-10，d1=0/±32°，滚动 (0.04,0.05)
