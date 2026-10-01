# HANDOFF — gpu_soc 工作日志

> 新工程，从零搭建。旧工程 `../rrootage_engine/tmp/soc_unified` 保持可玩（板上是
> pipe2 + 分块读的版本），作为**参考实现与回归对照**，不再继续演进。

---

## 2026-09-29 (P0) 规格冻结 + 工程骨架

### 用户决策
- **确认最终形态**：CPU 编排 + 可编程 GPU 前端 + 固定功能光栅。
- **确认白纸重画**：不背历史包袱；能更好就重做，不为省时间复用旧实现。
- **确认并行理念纳入设计**：行缓存、乒乓/多缓冲、流水线、数据并行、像素 SIMD。
- **确认画质不受影响**：定点化与前端硬件化都不改变渲染模型（同一批描述符）。

### 关键设计推导（决定了所有模块形状）
1. **统一展开路径**：现有代码里 `d2_shape`/`d2_square`/`d2_line`/`d2_star` 最终**全部**汇入
   `rr_submit_affine`（带矩阵的贴图四边形）。所以 GPU 前端只需**一条**展开通路，
   类型差异全部由**形状表**表达。这是本设计能做得小的根本原因。
2. **元素表进 BRAM**：1024 × 16B = 16KB = 13 个 RAM 块。热状态全在片内，
   彻底绕开"224B 记录跨 4 条 cache line"和"平面 stride 撞 cache"两类已实测的灾难。
3. **move 与 draw 合并成一趟**：前端同一趟完成积分 + 展开，产出描述符——
   FEP2 的读回（9.1ms）与列表构建（5.8ms）在架构上不存在。
4. **事件取代回读**：CPU 只收 HIT/OOB/REMOVED 短事件，不遍历池。
5. **资源账**：全新架构约 25,700 LE（42%），余 58% 逻辑、37% BRAM——
   旧工程 92% 是架构税而非负载需求。

### 交付物
- `docs/ARCHITECTURE.md` —— 实现契约（模块规格 / 接口 / 预算 / 四条铁律 / 复用决策表）
- `docs/PHASES.md` —— P0..P6 阶段计划（每阶段含验收与资源检查点）
- `README.md`、目录骨架

### 复用决策（明确记录，避免以后反复讨论）
| 复用 | 改造 | 新建 | 废弃 |
|---|---|---|---|
| DDR3 控制器+PHY、HDMI/DVI+scanout、USB 手柄主机、启动链、QMC1 | blit 引擎（加宽）、QSC1（换接口） | GPU 前端、元素表 BRAM、手写内存互联 | QMTH、SPC1、math_accel/perf_monitor（按需）、双精度 FPU、224B Foe 记录、浮点渲染路径 |

### 未决问题（P0 结束前必须定，见 ARCHITECTURE §8）
1. 元素表 1024 上限是否够；2. Barrage 上下文表放 DDR 还是 BRAM；
3. 前端 lane 数 8/16；4. 光栅器是否上 tiled（倾向不上）；
5. 五款游戏的渲染特性是否都在统一模型内；6. HUD 位图字库来源。

### 下一步
**P1 — SoC 骨架**：VexRiscv(RV32IMC 无 FPU) + DDR3 + UART/JTAG + 手写互联 +
scanout/DVI + 启动链 + 冒烟固件（打印签名 + 纯色 + DDR 自检）。
验收：上板启动、HDMI 出画面、**实测资源与 §1 估算对比（偏差 >30% 回改预算）**。

## 2026-09-29 (P0 补充) 多游戏范围确认

**用户明确**：不只做 rRootage，**五款游戏全部要适配**；可以为弹幕专门设计，
但必须同时为其他四款设计。

**已完成覆盖性审计（实测，非推测）**：
- 五款游戏**全部走同一条光栅接口**：Kit 系（SURVIVOR/DUNGEON/SHMUP/QB）经
  `firmware/render.c`/`tile.c` → `blit_affine()`；rRootage 经 `rr_submit_affine()`。
- `firmware/tile.c` 的"分带渲染"是 **CPU 侧局部性优化**（按水平带排序后执行），
  记录的仍是仿射 blit —— **不是新图元**。
- 结论：所有游戏的图元最终都是"带矩阵的贴图四边形"，**前端只需一条展开通路**；
  滚动背景 = UV 原点带滚动的四边形；激光 = 拉伸四边形；UI = 纯色四边形。

**设计结构（写进 ARCHITECTURE §9）**：
```
通用底座（五款共用）：元素表 + 前端 + 形状表 + 光栅器(alpha/add/max+色键) + 事件
专精路径（仅 rRootage）：Barrage 引擎（BulletML）
```
前端记录类型扩到 6 种（SPRITE / SPRITE_UV / SOLID / LINE / GLYPH / TILEMAP），
覆盖五款全部需求。

**阶段调整**：P2 混合模式要齐；P3 记录类型 6 种；P5 拆为 P5a（Barrage 专精）
与 P5b（四款接入，逐款走检查单）。rRootage 先行（最难最大），其余随后。

## 2026-09-29 (P1 进行中) 骨架基础设施 + SoC 重生成

### 已完成
1. **工程隔离**：新工程 `demo_runs/gpu_soc/`，与原工程 `soc_unified` 完全分离。
   原工程零改动，保持可玩作为回归对照。
2. **基础设施复制**（只复制，均为 §6 标为"复用"的件）：
   - `rtl/ddr3_controller/`（DDR3 控制器 RTL）
   - `rtl/hdmi/`（DVI 编码）、`rtl/video_scanout.v`（扫描输出，含 8 行缓冲）
   - `rtl/efx_bram_sdp.v` / `efx_bram_tdp.v`（BRAM 封装）
   - `vendor/`（仿真模型）、`embedded_sw/`（BSP）
   - 工程文件：`riscv_hdmi.xml` / `.peri.xml` / `package_settings.xml` / `.sdc`
   - `scripts/`（136 个，构建/烧写/验证工具链）
3. **SoC 按新配置重生成**（`scripts/gen_soc.py`，走 Efinity IP manager gRPC）：
   | 配置 | 旧值 | **新值** | 理由 |
   |---|---|---|---|
   | FPU / FPEXT | 1 / 1（双精度） | **1 / 0（单精度）** | 省掉双精度那一大截 LE；避免重写游戏代码的 float |
   | DCacheSize / WAY | **4KB / 1 路** | **16KB / 4 路** | ★ **根除旧工程 stride 别名灾难**（4KB 单路 = 平面 stride 4096B 必然冲突） |
   | ICacheSize / WAY | 16KB / 4 路 | 16KB / 4 路 | 不变 |
   | CustomInstruction | 1 | **0** | P1 不需要 CFU；定点 ALU 到 P4 再加 |
   | I2C0 | 1 | **0** | 未用 |
   - 生成结果：`GenerateIP: ok`，netlist 含 FpuCore ✓
   - **踩坑**：IP manager 服务器需 Efinity 完整环境（PATH 含 `bin`，否则
     `libdevicedb_wrapper.dll` 报 error 0x7e）。必须经 `bin/setup.bat` 起环境，
     不能只设 `PYTHONHOME`。

### 下一步（P1 剩余）
1. **写新顶层 `rtl/soc_top.v`**：从旧顶层提取基础设施段（复位/时钟 260-284、
   DDR3 285-393、SoC 637-779、HDMI 848-879），**不复制**引擎与协处理器段；
   APB 先只挂 video_scanout。
2. **冒烟固件**：打印签名 + 纯色填充 + DDR 读写自检。
3. **构建脚本适配**：`build_fpga.cmd` / `build_firmware.py` 改指向本工程。
4. **上板验收**：启动打印 + HDMI 出画面 + **实测 LE/RAM/DSP 与 ARCHITECTURE §1
   估算对比（偏差 >30% 回改预算）**。

### 关键提醒（给下一个会话）
- 旧顶层 `soc_unified/rtl/ddr3_example_top.v` 是**只读参考**，不要修改它。
- 本工程 `rtl/soc_top.v` 是刚复制的副本，**待剥离**（当前仍含旧模块引用，不能直接综合）。
- 固件编译参数要跟着 FPU 变化改：`-march=rv32imf -mabi=ilp32f`（不再是 `imfd/ilp32d`）。

## 2026-09-29 (P1-c 完成 / P1-d 卡在打包) 新顶层已写出并通过综合

### 完成
- `rtl/soc_top.v`（562 行）：由 `scripts/assemble_top.py` 从旧顶层**提取基础设施段**组装，
  **零旧模块引用**（blit_queue/axi_*/foe_pipe/qscript/qmath/math_accel/perf_monitor 全部剔除）。
- 工程 XML 已改：顶层 `soc_top`，文件表剔除 6 个旧模块，补 `rtl/soc_top.v` 与 5 个 USB 文件。
- **`map : PASS`** —— RTL 通过综合与精化。

### 关键拓扑发现（**必须记住，接错会静默失败**）
生成 SoC 的两个 DDR 口方向相反，我用反过一次：
| 端口 | 方向 | 用途 |
|---|---|---|
| **`io_ddrA_*`** | SoC 的**主口**（输出） | → DDR3 控制器 `s_axi_*` |
| **`io_ddrMasters_0_*`** | SoC 的**从口**（输入） | ← 外部主设备（扫描输出的读主口接这里） |

**Efinity 报错教训**：主口的输出端（如 `qos`/`region`）**不能接常量**（`4'b0`），
必须悬空 `.port()`，否则报 `VERI-1180 constant is not allowed here`。

### 当前阻塞：pnr FAIL
```
ERROR : Required pin jtag_inst1_TDI is not found
ERROR : Required pin jtag_inst1_TDO is not found
```
- 已核实：`soc_top.v` 的端口列表与旧顶层**逐字相同**（diff 为空），端口存在（第 77/80 行）
  且已接到 SoC 的 `jtagCtrl_tdi/tdo`。
- 约束侧：`riscv_hdmi.peri.xml` 同时引用 `io_jtag_tdi/tdo` 与 `jtag_inst1_TDI/TDO`；
  `package_settings.xml` 里**没有** jtag 字样。
- **下一步排查方向**：① 打包用的 `outflow/riscv_hdmi.interface.csv` 是否为旧工程残留
  （先清 `outflow/`、`work_pnr/` 重跑）；② `peri.xml` 的引脚定义是否随 SoC 重生成而失配
  （旧工程 peri.xml 是为旧设置生成的）；③ 是否需要在 peri.xml 中同步移除/更新 JTAG 条目。

### 下一步
1. 清 outflow/work_pnr 重跑，排除残留；仍失败则查 peri.xml 与 SoC 重生成的失配。
2. P1-d：冒烟固件（签名 + 纯色 + DDR 自检），编译参数 `-march=rv32imf -mabi=ilp32f`。
3. P1-e：上板验收 + 实测资源对比 ARCHITECTURE §1。

### pnr 阻塞：已缩小到「接口生成器未产出 jtag_inst1_* 引脚」
实测证据：
- `outflow/riscv_hdmi.interface.csv` 里有 `io_jtag_tck/tdi/tdo/tms`（引脚级），
  **但没有 `jtag_inst1_TDI/TDO`**；而打包器要求后者。
- `riscv_hdmi.peri.xml` 的 jtag 段与旧工程**逐字一致**（diff 为空），
  同时声明了 `io_jtag_*` 与 `jtag_inst1_*` 两组。
- `soc_top.v` 端口列表与旧顶层**逐字相同**（端口存在且已接 SoC 的 jtagCtrl）。
- 清空 outflow/work_pnr/work_syn 重跑 → 同样失败（非残留）。

**推论**：接口生成器按 peri.xml 产出引脚时，`jtag_inst1_*` 那一组被跳过了。
最可能是它们挂在一个**与外设实例名绑定的分组**下，而该分组名随 SoC 重生成/工程改名
（`ddr3_example_top` → `soc_top`）失配。

**下一步排查（按顺序）**
1. 打开 `riscv_hdmi.peri.xml`，定位 `jtag_inst1_*` 所在的 `<efxpt:...>` 分组，
   看它是否绑定了旧顶层实例名/外设名，改为与新工程一致。
2. 或：在 Efinity GUI 里打开本工程，看 Interface Designer 是否报同一处缺失，
   用它重新导出 peri.xml（最稳）。
3. 兜底：若 jtag_inst1_* 只用于 JTAG 调试桥，可在 peri.xml 中暂时移除该组，
   先让 P1 骨架过 P&R 上板（调试口后续再补）。

### ★ pnr 阻塞根因已锁定（2026-09-29）
**综合把 jtag 端口全裁掉了**，打包器因此找不到引脚：
```
grep -oE "jtag[a-zA-Z_0-9]*" outflow/riscv_hdmi.map.v   →  空
grep -c "jtag_inst1_TDI"    outflow/riscv_hdmi.map.v   →  0
```
`outflow/riscv_hdmi.map.v` 的顶层 `module soc_top (...)` 端口里**完全没有 jtag 相关信号**。

**因果链**：重生成的 SoC 里 `jtagCtrl_tdi/tck/tms/...` 这些输入**没有内部负载**
（旧 SoC 里它们接 `system_hardJtag` 硬块）→ 顶层端口成了无负载信号 → 综合裁掉
→ 打包器按 `peri.xml` 的 `jtag_info`（`jtag_def="JTAG_USER1"`）要求这些引脚 → FAIL。

**注意**：新旧 SoC 网表里 `hardJtag/JtagBridge` 匹配数都是 112，`JTAG_USER1` 都是 0，
所以不是"硬块被删"，而是**JTAG 硬块与 `jtagCtrl_*` 端口的连接关系变了**。

**下一步（按优先级）**
1. 查 SoC 设置里与 JTAG 相关的项（`DEBUG` / `SOFT_TAP` / `TAP_MODE` / `TAP_COUNT` /
   `TAP_SEL` / `HARD_BREAKPOINT`）在重生成时是否被改动；与旧工程 `ip/soc/settings.json`
   逐项 diff，找出差异项。
2. 或直接看新 SoC 网表里 `jtagCtrl_tdi` 的扇出（是否真的悬空）。
3. 兜底（能立刻解锁 P&R，但会丢 JTAG 调试口）：从 `riscv_hdmi.peri.xml` 移除
   `<efxpt:jtag_info>` 整组，同时从 `soc_top.v` 删掉 `jtag_inst1_*` 端口。
   **代价**：不能再用 JTAG 调试/加载（OpenOCD 全链失效），只能靠串口 + flash。
   → 因此只在"确认 JTAG 配置无法恢复"时才用。

### P1 当前进度总览
| 项 | 状态 |
|---|---|
| 工程隔离 | ✅ |
| 基础设施复制 | ✅ |
| SoC 重生成（单精度 FPU / 16KB 4 路 D-cache / 无 CFU） | ✅ |
| 新顶层 soc_top.v（562 行，零旧模块引用） | ✅ |
| **综合 map** | ✅ PASS |
| **接口 interface** | ✅ PASS |
| **布局布线 pnr** | ❌ 卡在 jtag 引脚（根因已锁定，见上） |

### ★★ 第二个发现：SoC 设置被 IP-manager 状态覆盖回旧值
生成后发现 `ip/soc/settings.json` **不再是新配置**：
```
FPU=1'b1  FPEXT=1'b1(双精度)  DCacheSize=4096  DCACHEWAY=1(4KB 单路!)  CustomInstruction=1'b1
```
**即：重生成的 SoC 实际是旧配置**——我想要的"单精度 FPU + 16KB 4 路 D-cache + 无 CFU"
**全部没生效**。

**原因**：复制基础设施时把旧工程的 `ip/soc/ipm/`（IP manager 的工程状态）一起拷了过来，
生成时它把设置覆盖回去了。

**修复（P1 必做）**
1. `rm -rf ip/soc/ipm`（清掉旧 IP 状态）
2. 重新写入新 `settings.json`（FPU=1, FPEXT=0, DCacheSize=16384, DCACHEWAY=4, CustomInstruction=0）
3. 重跑 `scripts/gen_soc.py`
4. **验证**：生成后立刻回读 `settings.json` 与 netlist，确认 FPEXT=0 / DCACHEWAY=4 生效
   （教训：**生成后必须回读校验，不能只看 `GenerateIP: ok`**）

**注意**：这也意味着"jtag 引脚"问题与 SoC 重生成**无关**（SoC 本来就是旧的），
所以 JTAG 那条线要单独查——见上一节的排查方向。

### ✅ 设置覆盖问题已修复并回读校验
```
rm -rf ip/soc/ipm  →  重写 settings.json  →  重跑 gen_soc.py  →  回读校验
FPU=1'b1  FPEXT=1'b0(单精度)  DCacheSize=16384  DCACHEWAY=4  CustomInstruction=1'b0  ✓
netlist: FpuCore 在，无 Double/FpuDivSqrt  → 单精度 FPU 确认
```
**★ 4KB 单路 → 16KB 4 路 D-cache 真正落地**——旧工程那场 stride 别名灾难（每弹 5 次必然 miss）
在新工程里从根上不存在了。

**教训（写进纪律）**：**IP 生成后必须回读 settings.json 与 netlist 校验，不能只看 `GenerateIP: ok`。**
复制工程时 `ip/soc/ipm/` 这类"工具状态目录"不要一起拷——它会静默覆盖你的配置。

### P1 剩余唯一阻塞：pnr 的 jtag 引脚
（根因见上文：综合裁掉了无负载的 jtag 端口。注意此问题与 SoC 配置无关。）
排查优先级：① 查 `peri.xml` 的 `jtag_info` 分组为何未产出接口引脚；
② 在 Efinity GUI 打开本工程用 Interface Designer 重新导出 peri.xml（最稳）；
③ 兜底：移除 jtag_info 组 + 顶层 jtag 端口（代价：失去 JTAG 调试/加载）。

## 2026-09-29 (P1-c 完成) ★ 骨架构建全绿：map/interface/pnr/pgm 全部 PASS

### 解 jtag/pnr 的真正根因（**第三个坑，最隐蔽**）
旧顶层第 25 行有 `` `define Efinity_Debug ``，而我重写文件头时**把它丢了**。
于是顶层里这段条件声明整块被跳过：
```verilog
`ifdef Efinity_Debug
`ifdef SOFT_JTAG
  input io_jtag_tms, ...
`else
  input jtag_inst1_CAPTURE, ... jtag_inst1_TDI ...   // ← 整块没声明
`endif
`endif
```
**症状极具迷惑性**：`map` 用隐式线网（implicit wire）侥幸通过，直到 `pnr` 的打包器
按 `peri.xml` 要求引脚时才报 `Required pin jtag_inst1_TDI is not found`。
**教训**：提取/重写模块头时，`` `define `` 和 `` `ifdef `` 必须逐条核对；
"map 过了"不等于端口都在。

### 另外两处（配置真正生效后才暴露）
- `CustomInstruction=0` → SoC 无 `cpu0_customInstruction_*` 端口 → 移除 CFU 接线与哑响应
- `I2C0=0` → SoC 无 `system_i2c_0_*` 端口 → 移除
（这两个之前"能过 map"是因为**设置被 ipm/ 覆盖回旧值**，端口还在。见上文。）

### P1 骨架实测资源（★ 重要：与 §1 估算对比）
| 资源 | **P1 骨架** | 旧工程 | 说明 |
|---|---:|---:|---|
| **LUTs** | **13,532** | 36,847 | **降 63%**（去掉引擎/协处理器/双精度 FPU） |
| FFs | 12,636 | 27,696 | |
| **RAM 块** | **173** | 238 | 见下方警告 |
| DSP | 8 | 70 | |
| 时序 slack | **+3.228 ns** | +1.16 ns | 余量很大 |

模块明细：SoC 8,952 LUTs / **134 RAM**（其中 D-cache 16KB 4 路、OCR 32 RAM、
interconnect 缓冲）、DDR3 3,191 / 22、video_scanout 1,123 / 17、
FPU 2,840 / 6（单精度）、VexRiscv 2,997 / 52。

### ★★ 预算修正警告：**RAM 才是瓶颈，不是 LE**
骨架已用 **173/256 RAM (68%)**。若按 §1 原估算再放：
前端 16 + 元素表 13 + 光栅 56 + Barrage 8 = 93 → **合计 266 > 256，会溢出**。
**LE 只用 13.5k/60.8k（22%），极其宽裕；RAM 才是硬约束。**

**修正方向（P2 设计时必须落实）**
1. 光栅器的**纹理缓存**是 RAM 大户（旧 sprite_cache 48 块）→ 重新设计：
   更小缓存 + 更好的访问顺序，或纹理直接走 DDR 流式（带宽有 3× 余量）。
2. 元素表 16KB（13 块）必要，保留。
3. Barrage 上下文表**放 DDR 不放 BRAM**（省 8+ 块）。
4. SoC 的 D-cache 16KB 4 路占 16 块——这是**解决别名灾难的代价**，值得；
   若紧张可退到 8KB 4 路（8 块），仍能避免 stride 别名。

### P1 剩余
1. **冒烟固件**（签名 + 纯色 + DDR 自检），编译参数 `-march=rv32imf -mabi=ilp32f`；
   注意 `ip/soc/source` 里的 OCR RAM 初始化文件需由 `build_firmware.py --init` 生成。
2. **上板验收**：启动打印 + HDMI 出画面。
3. 按上面第 3 条**回改 ARCHITECTURE §1 的 RAM 预算表**。

## 2026-09-30 (P1-d 完成 / P1-e 进行中) 冒烟固件已构建，上板首验未起

### 完成
- `firmware/smoke.c`：UART 签名 + DDR 图案自检 + 纯色帧缓冲并 present。
- 构建脚本适配（三处"缺文件即跳过"，供 P1 无游戏资源时使用）：
  ① `build_assets.py` 不存在则跳过；② `game_center_sources` 缺文件跳过；
  ③ 素材 blob 缺失跳过。编译参数自动跟随 settings.json → **`-march=rv32imf_zabi=ilp32f`**（单精度）。
- **固件构建成功：876 字节**；随后全流程构建 **map/interface/pnr/pgm 全 PASS**（含 `--init`
  把新引导写进 OCR RAM，`ip/soc/*_ram_symbol*.bin` 已更新）。

### 上板首验（**未通过，待定位**）
- 走**非破坏路线**：`run_on_board.py` 用 JTAG 配置新位流（**易失，断电恢复原状**，
  不影响板上现成游戏中心与 flash 内容）→ 编程成功。
- **UART 全静默**。而引导 `firmware/boot/main.c` 第 28 行就会打印
  `BOOT OCR32 DDR ABI=`，所以**引导没有跑到第一条打印**。
- 已排除：OCR 初始化文件是新的（00:17，随本次构建更新）。

**下一步定位（按顺序）**
1. 看 `firmware/boot/main.c` 第 28 行**之前**的流程：是否有 DDR 校准等待、
   PLL/时钟等待、或对某个 APB 寄存器的轮询会卡住。
2. 确认 UART 波特率分频是否依赖某个系统时钟配置（新 SoC 重生成后是否变化）。
3. 用 JTAG halt + 读 PC，看 CPU 停在哪儿（`scripts/jtag_reload.py` 的 OpenOCD 脚本可复用）。
4. 若定位到是"新位流 + 旧 flash app"不匹配导致，则需要**烧写新配置+新 app**
   （会覆盖板上现成游戏中心，但旧工程 `outflow/riscv_hdmi.bit` + `firmware/build/app.flash.bin`
   随时可烧回，一条命令即可还原）。

### P1 资源实测（已在上一节记录，此处重申结论）
LUTs 13,532（旧工程 36,847，**降 63%**）/ RAM 173 / DSP 8 / 时序 slack **+3.228ns**。
**RAM 是瓶颈（173/256 已用 68%），LE 极宽裕（22%）** → §1 预算表需按 RAM 重排。

## 2026-09-30 RAM 预算修订：按重要性重排，总量压回 226/256

**背景**：骨架实测 173/256；按 §1 原估算再放 93（前端 16 + 元素表 13 + 光栅 56 +
Barrage 8，互联另 8）→ 274 > 256 溢出。原表按 LE 排布，RAM 才是硬约束。
（用户定调：把后面的减了，哪里最重要就把 RAM 给哪里。）

**分配决策（按不可替代性排序）**
1. **元素表 13 块不可减**——铁律②的落点，每逻辑步全表扫描，放 DDR 等于退回旧灾难。
2. **前端查表保足（10 块）**——expand 的 50µs 依赖查表零等待：形状表 4（256 条×16B）
   + 角度表 4（1024×Q1.15 sin/cos = 4KB）+ 记录/描述符暂存 2；事件 FIFO 走显式寄存器。
3. **纹理缓存砍到 16 块（20KB）**——裁它的依据是带宽富余（估算仅用 ~30%）：
   常用弹形全集常驻缓存，大素材（boss/背景/字库）DDR 流式；描述符预取/写合并另 4 块。
   ★ 新增 P2 设计约束：**行填充必须支持 ≥2 笔在途**，否则 miss 延迟会把 2px/clk
   打回 1px/clk——P2 验收用消融确认。
4. **Barrage 片内只留 2 块**——上下文表 1024×64B=64KB 本来就放不下 BRAM，且访问
   流式顺序（预取友好）→ 放 DDR（§8.2 已定）。
5. **互联 8 块保留**——AXI 正确性缓冲（整 16B/拍、窄读 lane 的教训）。

**修订后**：骨架 173（冻结）+ 前端 10 + 元素表 13 + 光栅 20 + Barrage 2 + 互联 8
= **226/256 (88%)**；LE ~29.5k (49%)。**受保护余量 30 块（12%）只留给 P6**：
纹理缓存 16→32（+16）/ 行缓冲乒乓（+8）/ 前端 16 lane 暂存（+4），
同一池互斥，最多动两项。

**明确不回退**：D-cache 16KB 4 路不退 8KB（别名灾难根治，8 块不值得冒回归）；
单精度 FPU 保留。若 P2/P3 检查点再溢出，优先压新模块估算偏差，不动这两项。

文档已同步：ARCHITECTURE §1（修订表 + 新约束）、§8.2（Barrage 上下文表定 DDR）。

## 2026-09-30 (P1-e) 静默排查：静态全绿 → fresh 镜像已烧写且回读一致，待冷启动

### 静态排查结论（逐一排除嫌疑）
1. **boot 首条打印前路径极短**：start.S（设栈/关中断/清 BSS）→ `U(8)=54` → msg。
   boot.bin 头部指令逐字节解出：`lui sp,0xf9001; addi sp,sp,-0x40` = 栈顶
   0xf9000fc0，与 memory.h 一致。
2. **OCR 初始化几何正确**：4 symbol×8KB；netlist `ramA_logic` 实测
   `symbol0=data[7:0]`、`address=cmd_address>>2`，与 build_firmware.py 的
   `ram[lane::4]` 假设一致；4 个 symbol bin 与当前 boot.bin **逐字节吻合**；
   bit(00:23) 晚于 bins(00:17)，综合日志确认消费了 init 文件。
3. UART 波特率 `U(8)=54` @100MHz ≈ **230400**（8× 过采样），与 run_on_board.py
   默认一致，非嫌疑。
4. 复位链 `sys_rst = pll_locked & user_pll_locked` 逐字复制自旧顶层，板上硬件相同。
5. run_on_board.py 是**先开串口后配置**（注释明说 "UART capture starts before
   configuration"）→ 昨晚"全静默"**不是**采集时序假象，是真的没打印。

### 已执行：按老经验烧 fresh 完整镜像
- `python scripts/flash_image.py --configuration`：app 908B @0x200000 +
  configuration 779,834B @0x0，**均逐字节回读一致**（logs/flash_20260930_012009/）。
- 脚本 finally 已用新位流把 FPGA 重新 JTAG 配置（暖配置已上板跑过一遍，无人监听）。

### 设备教训（新增，下台机器可能不同）
- 本机 pyserial 占住 VCP 期间 ftdi_pgm 报 `Specified FTDI URL could not be
  matched` → **监听与 JTAG 配置不能并行**（旧项目 COM22 可并行，驱动状态不同）。
- 新增 `scripts/capture_coldboot.py`：先挂长窗口双端口（COM11/12 @230400）监听，
  再冷启动；boot 是一次性打印，必须在 CPU 出复位前把口开好。

### 待办：冷启动验收（用户执行）
预期 UART：`BOOT OCR32 DDR ABI=00000002` → `FLASH JEDEC=…` → `FLASH TO DDR
bytes=0000036c` → `GPUSOC P1 sig=47505531` → `DDR bad=00000000` →
`FB presented; expect solid blue`。
预期 HDMI：**纯色 0xFF2060A0（蓝青）**。
若静默且无纯色 → 下一步 OpenOCD halt 读 PC（定位清单第 3 条），代价 VCP 需重插。

### ★ P1-e 根因已找到并修复（2026-09-30 02:30）

**UART 从来没坏。** 链路是：fresh 镜像烧写（回读一致）→ 用户冷启动（01:59，落在两个
监听窗口之间 40s 空档，输出无人接）→ OpenOCD 诊断锁定：
- 活配置 OCR 头部指令逐字正确（`f9001137 fc010113 30401073`）；
- **邮箱 = 0xb0070003** → boot 跑完了 UART init、打印了 banner，然后卡在第 29 行
  等 `IO_APB_SLAVE_0_INPUT+4`（0xf8100004）的 **bit3**，2s 超时 → stop(3)。

**根因（新工程换内存地图留下的悬空等待）**：旧顶层 PREADY mux 兜底是
`blit_ready`——boot 等的 bit3 其实是**旧 blit 引擎的 ready**（"主引擎活着"门铃）。
新工程删光了 blit/协处理器，`0xf8100000` 槽（`paddr[15:8]==0x00`）空置，
新顶层 `apb_pready=1'b1`、`prdata=video_prdata`（video 只罩 `[15:8]==0x01`，
即 **video_scanout 基址 0xf8100100**，与 jtag_reload 读 `0xf8100118`=uf 一致）。
→ `0xf8100004` 恒读 0 → boot 永远等不到 → stop(3)。smoke.c 自己用的是
`+0x100` 正确基址，只有 boot 这一行还带着旧地址。

**修复（一行）**：boot 等待改为 video_scanout 的 `locked_sync`——
`R(IO_APB_SLAVE_0_INPUT+0x104)&4`（`hdmi_tx_locked` 上电即自 asserts；
不能等 enabled_sync，那是 CPU 写的，初始 0）。反汇编已验证
`lui a3,0xf8100; addi a3,260; andi a4,4`。

**教训**：复用启动链时，它的"硬件就绪"门铃绑定了旧引擎的内存地图；
换地图后门铃指向空槽，且 `pready=1` 的宽松 APB 让它**超时而非挂死**，
静默得毫无声息。固件里的寄存器地址必须逐个对照新地图核对。

**进行中**：全流程重建（firmware 02:34 新鲜 + efx compile）→ 烧 fresh →
挂监听 → 用户冷启动验收。

### ✅ P1-e PASS，P1 结案（2026-09-30 02:50，用户冷启动验收）

重建：interface/pnr/pgm 全 PASS（bit 02:36）；flash_image --configuration 烧写
回读一致（logs/flash_20260930_023705）。用户冷启动（02:47）→ **HDMI 纯蓝青
0xFF2060A0**（目视确认）→ OpenOCD 定量回读（scripts/_diag_p1_accept.py）：
- MAILBOX=0（本次 boot 零 stop/零陷阱）；FRONT=0x100000=FB0（present 成功）；
- FB0 首字 0xff2060a0（填充模式在 DDR，CPU 写/scanout 读双向通路都对）；
- **UF=0、AXIERR=0**（PHASES P1 验收"扫描计数无 underflow"满足）；
- frames 计数持续增长。
资源检查点已做（13,532 LE / 173 RAM，RAM 修订见 §1）。**P1 全项通过。**

**采集教训（结构性）**：板子总线供电，冷启动必掉 USB；boot 的 8 行打印恰好落在
~7s USB 重连空档 → 抓串口两次错过。UART TX 路径由 stop(3)-after-msg 链路证明
无恙。补纸面日志：挂监听后按**复位键**（不断 USB）即可完整抓到。
另：`get_reg pc` 经此调试桥恒回 0（boot 明明在跑时也为 0）——**本环境 PC 读
不可信**，诊断一律用邮箱（0xf9007e00：0xb0070000|stop码 / 0xbad00001|mcause|mepc）
+ 外设寄存器回读。


## 2026-09-30 深夜会话：P2 全项 PASS，P3 硬件已跑通待调（用户睡觉，自主推进）

### ✅ P2 光栅器 PASS（逐像素验收）
- **移植而非重写**：blit_queue(ring)+blit_dma+sprite_cache+sprite_tint+pixel_operator+
  axi_bridge_128+axi_read_mux+axi_render_target 八件从 soc_unified 原样搬入
  gpu_soc/rtl，soc_top 挂 APB 槽 0x02（0xf8100200），AXI 经桥→写通道、
  读 mux（优先级 scanout>ring fetch>桥）→ ddrMasters_0。
- **混合模式白捡**：pixel_operator 原生就有 alpha/add/max/mod/rounded + RGB24 色键，
  五款游戏要求全覆盖；dual_sample(flags[13])=2 texel/clk 采样也逐位验证 ✓。
- **测试**：firmware/rastertest.c（FW_APP=rastertest 选择），76 操作单表驱动 HW+golden
  两条回放：fill/copy/blend/仿射(恒等/0.5x/8x/0.1x 缩放/45° 旋转/出屏/纹理边缘/
  4KB 跨界/tint/key/五算子)/透明跳块/dual-sample/WRP2/bg-pipe。
  **HW vs CPU golden 逐位一致：0 失配**；UF=0、AXIERR=0。旋转用逐行描述符保证
  跨命令全序（多行命令内部存在"后行 bg 读 vs 前行写"的固有竞态，见下）。
- **RAM 缩容（P2d）**：246→**222/256 (87%)**。sprite_cache 小仓 8×1024px→8×256px
  （efx_bram_tdp_2048x32 新增，8 块），大仓 4096px 保留（64×64 仍可用）。缩容后
  重新逐像素验证 ✓。资源：LUT 22.5k(37%)、DSP 32；光栅栈 6,280 LE ≤7,000 预算 ✓
  （桥+mux 2,038 记互联预算）。
- **教训（新）**：① VexRiscv D-cache 写回式，fence 不清脏行——CPU 写的任何 DMA
  可见数据（描述符/贴图/帧缓冲）必须 `0x500f` 指令清洗（boot/main.c 与
  sync_cache 同款）；② 固件寄存器地址换内存地图后要逐个核对（boot 等的
  0xf8100004 bit3 是旧 blit 的 ddr_ready 门铃）；③ Git Bash 的 `cmd /c` 要写
  `//c`；④ EFINITY_RISCV_TOOLCHAIN 必须设；⑤ build_fpga.cmd 的 --init 会用
  默认 FW_APP 重写 app——**改 RTL 后重烧前确认 flash 里的 app 是想要的那个**
  （本次 smoke 顶掉 rastertest 空转一轮）。

### 🔶 P3 GPU 前端：硬件流程已跑通，两处信号类问题待调
- **已交付 RTL**：rtl/ge_frontend.v（APB 槽 0x03，元素表 4×1024×32 BRAM、形状表
  4×256×32、角度表 1024×32、事件 FIFO、motion/expand 各 1 元素/拍流水线、
  5 拍 128 位 AXI 写主走 axi_write_arb client B）。设计偏离记录：流水线替代
  8-lane（吞吐达标且更省）；元素 16B 的 byte13/14/15 重载为
  {angle[9:8],color[3:0]}/flags/angle[7:0]（10 位角度，1024 级方向）。
- **已验证 ✓**：map/interface/pnr/pgm 全绿；motion 完成、expand 完成、
  事件 **{HIT,elem60} 精确、ev_count=2 与预期完全一致**（elem60 命中、elem61 越界）；
  cfg 回读正确；调试总线写 cfg_n=100 回读 ✓（寄存器本身是活的）。
- **待调 ✗**：① 描述符 AXI 写流未落 DDR（out 区 0xE80000 全为陈旧数据，
  x_out_cnt=42 已计数、w_state 完成 42 轮握手、w_fault 未置——写"消失"在
  arb B 侧或端口路径）；② 元素表 APB 回读 30/64 失配（motion 写回或回读
  配对问题）。诊断脚本齐：scripts/_diag_fe*.py（ID 探针/邮箱/markers）。
- **next**：① 用调试总线直接写 out 区验证 DDR 可写；② 换实验：临时把前端写主
  直连端口（bypass arb）二分定位；③ 检查 axi_write_arb B 授予的 wstrb/awsize
  组合；④ motion 配对问题优先查 m_cap 窗口与 m_fin 窗口的首尾元素
  （i=0/1 与 n-1/n 的写回）。
- **P4/P5/P6 未动**：按 PHASES.md 顺序等 P3 信号干净后推进。


### ★ P3 深夜最后一测的关键发现（05:00，接手者先读这里）
- 现象收敛：motion/expand 流程跑完（MARK=0x77），事件 {HIT,60}/{OOB,61} 与计数=2
  **完全正确**（事件路径全部健康）；cfg 寄存器现在回读正确（cfg_fb=0x400000、
  cfg_out=0xe80000）；**但 42 个描述符写到了 DDR 地址 ~0x00000000**
  （ZERO 探针：0x0 起连续 0x4 = op 字段可见），且 word1/2/3（tex/dst/tw）也是 4——
  形状表 tex_addr 本应是 0x30000。out 区 0xE80000 反而全是陈旧数据。
- 推论：**写配置（cfg_out/形状表）与 kick 之间的先后在硬件里没有保持**——
  expand 用的是配置前的旧值（cfg_out=0、形状表=空/残缺）。嫌疑按序：
  ① CPU 的 APB 写经过写缓冲晚于 kick 到达（但 APB 应同步完成——需证伪）；
  ② 应用侧元素/形状上传时 ew_idx/sw_idx 自动推进与显式 0x40/0x60 写互相踩
  （检查 fe_sw_idx 在 1024 次角度上传后是否仍指向预期）；
  ③ 形状表 BRAM 写口 `write&&paddr==8'h64` 的 write 在 access 相位才有效，
  而 sw_idx 自动推进在写数据相位——两者同拍即可，但若 CPU 只打了单拍 PSEL…
  （用调试总线写形状表并回读可快速证伪 ③）。
- 快速实验顺序（每个 ~5 分钟）：a) 调试总线写形状表 sw_idx=0 后回读 s0_q；
  b) 应用在 kick 前回读 cfg_out/形状表并把值存 marker；c) 若 ① 证实，
  在 kick 前加 sync_cache 或用 APB 读回写值作为屏障。


## 2026-09-30 (P2 PASS + P3 PASS，仿真闭环 + 上板验收)

### ✅ P2 光栅器 PASS（板上 + 逐像素）
76 操作单表驱动 HW/golden 两条回放，**0 失配**；UF=0、AXIERR=0。混合模式
（alpha/add/max/mod/rounded + RGB24 色键）、dual_sample、WRP2、bg-pipe 全覆盖。
RAM 缩容 246→222（sprite_cache 小仓 8×256px，新增 efx_bram_tdp_2048x32）。

### ✅ P3 GPU 前端 PASS（ModelSim 仿真闭环 + 上板）
**板上回读 `FERES={FES1, desc_mism=0, elem_mism=0, events=2, emitted=55}`**：
55 条描述符逐字一致、64 个元素回读一致、事件恰好 2 个（elem60 HIT / elem61 OOB）。
仿真同源证据：`sim/`（Python golden 生成激励与期望，ModelSim TB 跑 RTL，三者比对
motion 64/64、events 逐字、55/55 描述符逐字）。

**ge_frontend 最终形态（rtl/ge_frontend.v）**：APB 槽 0x03；元素表 4×1024×32
（COLW=8，16 块）、形状表 4×256×32（COLW=16，8 块）、角度表 1024×32（COLW=8，4 块）、
事件 FIFO 256×32（COLW=16，2 块）；motion 1 元素/拍流水（写回+事件）；
expand 显式取数 FSM（X_ELEM→X_ECAP→X_SCAP→X_EMIT→X_DRAIN，元素与 meta 各自入
寄存器，配对可证）；描述符 5×128 位突发写 DDR，走 axi_write_arb client B。

### ★ 本轮踩掉的坑（全部有明确证据，写进纪律）
1. **BRAM 列宽陷阱**：`efx_bram_sdp` 的 COLW=16/20 只有 9 位原语地址（512 深），
   1024 项表会被静默别名（实测角度表读回的是 +512 项的值，最后一次写获胜）。
   **1024 深的表必须 COLW=8**；256 项表用 COLW=16 省一半块。
2. **expand 配对不能靠数流水级猜**：元素 BRAM 数据比地址晚一拍，meta 的读地址又
   来自延迟一级的元素，两者的"差一拍"极易算错（本轮为此反复出错）。
   最终改成**显式取数 FSM**：同一元素的元素字与 meta 字分别捕获到寄存器，
   配对由状态机保证，不依赖延迟推导。
3. **`done_x` 漏复位 → 状态读 X → TB 轮询立即退出**，表现为"仿真提前结束"。
   重写模块时逐条核对复位列表。
4. **多驱动（VDB-1000/1001）**：`x_out_cnt`/`done_x`/`ev_ovf` 都被两个 always 块
   驱动过。规则：**每个寄存器只在一个块里赋值**（计数器归 writer，状态位归 FSM）。
5. **声明顺序**：`fe_select` 在 soc_top 里声明在使用点之后 → Verilog-2k 生成
   隐式悬空线网 → 前端整块被剪枝（读 ID 返回 0）。**所有 wire 声明必须在首次使用前**。
6. **build_fpga.cmd 的 `--init` 会用默认 FW_APP 重写 app 槽**：改 RTL 后重烧前
   必须带 `FW_APP=<test>` 重建，否则烧的是 smoke（本轮空转两轮）。
7. **RAM 是新硬约束**：本轮 frontend 集成后一度 262/256 溢出（PnR 报
   "Not enough physical locations for MEMORY blocks"）。当前 **252/256 (98%)**。
   P4/P5 若要加引擎 BRAM，必须先腾空间（候选：元素表 4 lane 合一 128 位 ×
   COLW=8 仍是 16 块；角度表降 512 项可省 2 块；或把形状表搬 DDR）。
8. **C 测试自身的两个 bug**（硬件无辜，但会伪造失败）：16 位符号扩展写成
   `(int16_t)(x^0x8000)-0x8000`（对非负值偏 -65536，正好造成 30/64 元素失配）；
   事件计数取位错（`>>3 & 511` 而 status 的 ev_count 在 [8:0]）。
9. **两份 golden 必须同布局**：C 固件用 ATLAS+n*0x1000，Python golden 原用
   0x310000，导致描述符 tex 字段"看起来不同"——统一后一致。

### 资源（当前位流）
LUT 25,012 (41%)、**RAM 252/256 (98%)**、DSP 32；时序由 PnR 全绿。
光栅栈 6,280 LE；前端约 4,000 LE（含表）。

### 下一步（P4）
rRootage 数据面固件：需要把 `game_center/firmware/rrootage/*`（bml_vm/foe_sim/
draw2_sim/frame_sim/…）搬进 gpu_soc 并改接口（写元素记录 + 收事件）。
**前置**：先腾 RAM（P4 不需要新 BRAM，但 P5 的 Barrage 引擎需要）；
并确认固件里 `fe_*` 驱动与 `rastertest.c` 的用法一致（APB 槽 0x03/0x02）。


## 2026-09-30 (P4 核心链路 PASS + 成本分解)

### ✅ 数据面直连打通：前端 → ring → 光栅，像素级等价
`firmware/datatest.c`（FW_APP=datatest）：
- **Phase A（等价性，板上 0 像素差）**：前端把 32 条描述符写进光栅 ring（ring 模式，
  稀疏 4 KiB 槽位），CPU 把这 32 条**原样复制**到下一段槽位、仅 dst 加 0x100000，
  两次渲染逐像素比对 → **0 mismatches**。证明前端输出可被光栅直接消费且等价，
  中间不需要 CPU 重算或拷贝。
- **Phase B（成本分解，1024 元素 / 16×16 精灵）**：

| 项 | 拍数 | 折算 |
|---|---:|---:|
| motion ×3 逻辑步（1024 元素） | 3,262 | 33 µs |
| expand 一趟（1024 元素） | 26,623 | 266 µs |
| 光栅 64 条描述符 | 47,713 | 745 拍/精灵 ≈ 2.9 拍/像素 |
| 整帧估算（3 步+expand+16 批光栅） | 793,293 | **7.93 ms ≈ 126 fps** |

每帧 CPU 只做：3 次 motion kick + 事件队列排空 + 1 次 expand kick + 1 次
光栅 tail 写 —— **逐元素 CPU 工作为零**（架构目标达成）。
对比旧工程满池 ~13.5 ms/帧（810 ms/60 帧）：**约 1.7× 提升**，且瓶颈已明确。

### 瓶颈与 P6 方向（数据说话）
1. **光栅占整帧 96%**（763 K/793 K 拍）。2.9 拍/像素是"部分透明精灵 + 逐像素读背景"
   的仿射混合路径成本。P6 的 2px/clk 加宽是首选（预期 ~2×）。
2. **expand 26 拍/元素**：取数 FSM 4 态 + 每条描述符一次 5 拍 AXI 突发往返
   （写响应串行）。改进方向：写流水加深/描述符批量提交。
3. motion 33 µs 完全不是瓶颈（3072 元素步）。

### 新增/变更（本轮）
- 前端新增 **emitted 计数寄存器 0x34**（CPU 靠它抬光栅 tail；**不要扫 ring 判断
  发射条数**——DDR 跨次运行不擦除，残留槽位会被误计，本轮因此空转两轮）。
- 前端新增 **ring 模式**（kick bit2）：描述符写稀疏 4 KiB 槽位，直接对接光栅
  ring 取指器；默认仍是 80 B 紧凑布局（供逐位比对 harness 用）。
- kick 时清 done_m/done_x（各自 FSM 内单驱动），使软件可轮询"这一趟完成"。
- `axi_write_arb` 的 B 侧（前端）与 A 侧（光栅桥）共存验证通过。

### 仍未做
- **P5a Barrage 引擎**（rRootage 专精）与 **P5b 四款游戏接入**：需要先把
  `game_center/firmware/**` 从旧工程搬进 gpu_soc（当前构建脚本引用的路径不存在，
  一律跳过）。**RAM 252/256 (98%) 已是硬约束**，Barrage 引擎要 BRAM 必须先腾。
- **P6 调优**：光栅 2px/clk、expand 写流水、ring 深度（当前 64 槽 → 一帧 1024
  元素需要 16 批 CPU 往返；应加深或让前端直接推 tail）。
- 冷启动验收（用户执行）尚未做；当前板上是 datatest 镜像。


## 2026-09-30 (P6 定向实验：光栅成本结构已定，原计划一项被数据否定)

在 P4 实测（光栅占整帧 96%）基础上，用板上 A/B 逐项定位（datatest 的 B3~B7）：

| 变体 | 64 条描述符拍数 | 结论 |
|---|---:|---|
| 16×16 半透明（基线，flags=0） | 47,688 | 2.90 拍/像素 |
| 16×16 全不透明（copy 路径） | 47,224 | 省 ~1%，读背景不是瓶颈 |
| 16×16 + 双采样 flags[13] | 47,435 | **无收益** |
| 16×16 + WRP2 flags[12] | 47,784 | **无收益** |
| 32×32 同场景 | 109,517 | **1.67 拍/像素** |

**成本结构结论**：约 **46~53 拍/行，与行宽无关**（16 px 行与 32 px 行同价）——
瓶颈是**每行一次写突发（AW/W/B 往返 + 块机制）**，不是采样率、不是背景读、
不是写在途深度。

**对 P6 计划的修正**：
1. ~~光栅 2px/clk 加宽~~ → **不应做**（像素率不是瓶颈，数据已证）。
2. 真正杠杆：**减少每行的突发开销**（行合并/批量写/更宽的突发）或**减少描述符
   数量**（同屏精灵合并成大 quad、背景整块）。这属于光栅写通路重设计，
   不是开关级改动。
3. 帧预算现状：1024 × 16×16 精灵 = 7.6 ms（≈126 fps，预算 16.7 ms）**已满足**；
   8×8 弹（rRootage 常见）约 3.8 ms。**架构在帧预算上是达标的**，
   余下的提升属于"把光栅从 ~3 拍/像素降到 ~1 拍/像素"的重设计。

### 当前状态总览
| 阶段 | 状态 |
|---|---|
| P0 规格冻结 | ✅ |
| P1 SoC 骨架（CPU+DDR+HDMI+启动链） | ✅ 板上验证 |
| P2 光栅器（76 操作逐位一致 + RAM 缩容） | ✅ 仿真+板上 |
| P3 GPU 前端（仿真闭环 + 板上 0 失配） | ✅ |
| P4 数据面直连（前端→ring→光栅 0 像素差 + 成本分解） | ✅ 核心链路 |
| P5a Barrage / P5b 四款游戏接入 | ⬜ 未做（需搬 game_center 源码；RAM 98%） |
| P6 调优 | ◐ 定向完成（结论：改光栅写通路，不做像素加宽） |
| 冷启动验收 | ⬜ 待用户按（板上当前为 datatest 镜像） |

### 给下一轮的明确交接
- 板上 flash 现在是 `datatest`（P4 harness）+ 最新位流；`rastertest` 一条命令可烧回
  （`FW_APP=rastertest scripts/build_fpga.cmd` 然后 `flash_image.py --configuration`）。
- 所有结果回读脚本：`scripts/_diag_dt*.py`（P4）、`_diag_fe*.py`（P3）、`_diag_rt.py`（P2）。
- 仿真环境：`sim/`（`gen_golden.py` 生成激励+期望 → `tb_ge_frontend.v` → 三方比对），
  ModelSim 在 `D:/modelsim_new/win64`。
- P5 第一步：把 `../rrootage_engine/tmp/soc_unified/game_center/firmware/**` 复制进来，
  再改 `rrootage/foe_sim.c`+`draw2_sim.c` 为"写元素记录 + 收事件"。


## 2026-09-30 (P5 前置：ring 改造 + 裁剪 bug + 完整帧循环跑通)

### ★ 三处架构级改动（都已仿真+板上验证）

**1. ring 从"稀疏 4 KiB × 64 槽"改为"紧凑 80 B × 2048 槽"**
旧工程的稀疏布局是为绕开 CPU D-cache 的 4 KiB 别名——但新架构里 ring 的生产者是
**GPU 前端（走 AXI，无 cache）**，稀疏毫无必要。改为紧凑后：一帧 1024 条描述符
只占 80 KB，且 **CPU 每帧只需写一次 tail 寄存器**（原先要分 16 批搬运，
违背"零逐元素 CPU 工作"）。前端新增 `x_slot_base`（跨帧单调），与光栅取指游标
天然同步；另加 0x3c 基址重同步（kick bit3 装载），供测试/调试。

**2. 前端新增 emitted 计数寄存器 0x34**（CPU 靠它抬 tail；**禁止扫 ring 判断条数**——
DDR 跨次运行不擦除，残留槽位会被误计，本轮因此空转两轮）。

**3. 前端补上精灵裁剪（真实 bug，危险）**
原先 onscreen 判定只看左上角 → 边缘精灵 dst 落到帧缓冲之外：引擎 `dest_ok` 报
fault（实测 `RA58` bit9=1、帧循环挂死），**更糟的是部分出屏的 quad 会写到 FB 之后
的 DDR 区域（可能破坏相邻缓冲）**。现已按架构文档 §4.2 实现裁剪：调整
dst / 可见 w·h / u0·v0（按仿射步长推进纹理原点），完全不可见则丢弃。
仿真 55/55 逐字一致；板上光栅 fault/error 归零。

### 板上实测：完整帧循环（datatest Phase B）
60 帧 × 1024 元素 × 3 逻辑步/帧，子弹带径向外速飞出屏幕并被事件回收：

| 指标 | 实测 |
|---|---|
| **帧时间** | **6.22 ms/帧（≈161 fps）**；满屏 1024 条时 7.7 ms |
| 每帧发射描述符 | 523（子弹出屏后减少） |
| 事件数（60 帧累计） | **535**（OOB 回收路径在规模下工作） |
| 光栅 fault / first_error / 扫描欠载 | 0 / 0 / 0 |
| 光栅累计命令 | 50,279（= 60 帧 × ~523 + Phase A 64）✓ 与发射数吻合 |
| CPU 每帧 | 3 motion kick + 事件排空 + 1 expand kick + **1 tail 写** |

### 结论
**"CPU 只写记录/收事件、GPU 做重复并行"的数据面在新架构上跑通了**，且是
规模化的（1024 元素、事件驱动回收、一帧一次 tail 写），帧预算 16.7 ms 有余量。
P5a（Barrage 引擎）与 P5b（四款游戏接入）仍待做；RAM 252/256 是硬约束。


## 2026-09-30 (P5b：五合一游戏中心在新 SoC 上运行 ✅)

### 结果
`FW_APP=gcenter`（app = 旧工程的 `firmware/main.c` 启动器，改名 `gcenter.c`）：
**4.93 MB 镜像构建成功并上板运行** —— 引擎 ID 校验通过（`BLT1`）、DDR ready、
视频锁定、菜单持续渲染（实测光栅已执行 51 万条描述符、扫描 1774 帧、
**MAIL=0x12340001 无故障码**、fault/error/欠载全 0）。LUT 27,734 (46%)、
RAM 252/256、DSP 36。USB 手柄主机已按旧布局接入（槽 0x04）。

### 移植清单（这些就是"接一款游戏"的全部代价）
1. **源码树**：`game_center/{firmware,scripts,assets,locale}` + `firmware/{kit,locale}`
   从旧工程复制（assets 12 MB；`build_assets.py`/`make_previews.py` 需要 assets+locale
   才能跑）。app 入口 = 旧 `firmware/main.c` → `firmware/gcenter.c`。
2. **构建脚本**（`scripts/build_firmware.py`）：新增 `kit_opts`/`kit_runtime`
   （`firmware/kit/{runtime,data,math,save,visual,effects,demo,benchmark}.c` +
   `{atlas,ground,player_frames,effects_pixels}.S` + `locale/{font_zh,font_big,gc_previews}.c`），
   并把 `game_center/firmware/kit`、`firmware/kit` 加进包含路径。
3. **APB 槽位必须与旧布局一致**（否则游戏代码找不到引擎）：
   **光栅 → 槽 0x00**（Kit 的 `B(o)` 宏）、视频 0x01、USB 0x04；
   新前端 → 槽 0x08（避开 Kit 的旧数学加速器 0x03）。
4. **ring 布局对齐**：Kit 的 `ring_buf` 原为 `[64][1024]`（稀疏 4 KiB 槽，
   为绕 CPU D-cache 别名）→ 改为 **`[2048][20]`（紧凑 80 B）**，与
   `blit_queue.v` 的 `RING_SLOTS_HW=2048`/`slot*80` 一致；`ring_publish` 64→256。
5. **定点化**：`rr_fastmath.h` 是唯一使用硬件双精度的地方（`fsqrt.d`）。
   新 SoC 按铁律④只有单精度 FPU，已加 ISA 守卫：
   `d2_isqrt64` 无 D 扩展时走整数位循环（`rr_isqrt64_ref`，本就精确）；
   `d2_div_d` 走整数除法（注释里已有"与 double 逐位一致"的证明）。
   其余源码本来就有定点实现（注释明确写了"整数替代"），无需改动。
6. **USB 手柄主机**接回 soc_top（槽 0x04，与旧顶层逐行一致）。

### 仍未完成（明确的下一步）
- **游戏内部仍走 CPU 逐精灵描述符路径**（旧模型）。要吃到新架构的收益，
  需把各游戏的精灵绘制改成"写 16 B 元素记录 + 收事件"（前端 motion/expand）。
  平台侧能力已全部验证（P3/P4/P5FR），这是逐游戏的固件改造。
- **P5a Barrage 引擎**（rRootage 专精）未做；RAM 98% 需先腾空间。
- **手柄未实测**（需插接收器；寄存器窗口已可访问）。
- 冷启动验收由用户执行（当前板上即为游戏中心镜像）。


## 2026-09-30 (关键度量：三条精灵路径的每精灵代价，回答"符合初衷吗")

`firmware/spritetest.c`（FW_APP=spritetest）在板上用 CLINT 墙钟量了 512 个精灵：

| 路径 | 每精灵 CPU 代价 | 每帧是否重复 |
|---|---:|---|
| **A：现在游戏走的 Kit 路径**（`affine_make_cropped` + `blit_affine` → CPU 拼 20 字描述符 + ring 提交） | **94 拍** | **是**（每个可见精灵每帧都付） |
| **B：元素记录路径**（CPU 写 4 个 APB 字） | **41 拍** | **否**（只在生成时付一次） |
| **C：前端 motion+expand（硬件）** | **4 拍/元素**（DDR 空闲；与光栅并发时实测 26 拍/元素） | 是（但不在 CPU 上） |

**换算（500 精灵规模）**：
- 现状：94 × 500 = **47,000 拍/帧 ≈ 0.47 ms** 纯 CPU 提交开销（且随精灵数线性增长）。
- 迁移后：只有新生成的弹幕付 41 拍；每帧的 500 个精灵由硬件以 4~26 拍/个处理
  （2,000~13,000 拍 ≈ 0.02~0.13 ms，不占 CPU）。

**这就是"游戏改固件"的实测价值**：CPU 每帧的精灵开销降一个数量级，且不再随同屏精灵数增长。

**迁移的约束（诚实记录）**：前端元素模型比 Kit 的精灵模型窄——
元素记录只有 {x,y,mx,my,shape,angle[10位],color[4位],flags}，即**固定形状尺寸 + 1024 级角度 +
16 色调色板 + 平移/旋转**；而 Kit 的 `transformed()` 支持任意 tw/th、缩放、垂直剪切、翻转、
逐精灵任意 tint、动画帧偏移。所以逐游戏迁移需要二选一：
(a) 给前端加字段（尺寸倍率/UV 偏移/翻转），或
(b) 把每种"尺寸+动画帧"组合注册成形状表条目（256 条上限）。
按架构 §10 的精神，(a)+(b) 组合最合适：海量弹幕用形状表条目，异质内容留在记录流路径。


## 2026-09-30 (迁移攻坚：瓶颈定位 + 三个真 bug + 光栅 31% 免费加速)

### ★ 瓶颈定位（板上实测，这决定迁移方向）
rRootage 每帧 CPU 分解（扫描 61fps，弹数 103，计数器 g_bp_*）：

| 项 | 拍/帧 | 拍/弹 |
|---|---:|---:|
| 弹幕路径总计 | 49,272 | **478** |
| ├ 几何 geom_sw | 14,783 | 143 |
| └ **描述符提交** | 34,489 | **335（70%）** |
| 光栅繁忙度（20 次采样） | **0/10（全空闲）** | — |

→ **rRootage 是 CPU 瓶颈，GPU 完全空闲**。满屏 1000 弹外推 = 4.78 ms/帧纯 CPU
（其中 3.35ms 是提交）→ 加上 BulletML/游戏逻辑必然超 16.7ms → 掉帧。
**元素路径正好打中要害**（提交 335 → ~45 拍，几何也由 GPU 做）。

### ★ 光栅引擎开关重测（之前结论无效，已更正）
之前"双采样/WRP2 无收益"是**无效测试**：`cfg_dflags` 被写进了 ss 槽位(w5)而非
flags(w9)，开关从未到达引擎。修好后 512 精灵实测（16×16）：

| flags | 拍/精灵 |
|---|---:|
| 0（基线） | **418** |
| WRP2 (b12) | 417（无收益） |
| **双采样 (b13)** | **289（快 31%）** |
| 背景流水 (b11) | 417（无收益） |

**已把双采样设为前端默认**（`cfg_dflags` 复位值 0x2000），像素逐位不变。

### ★ 本轮修掉的三个真 bug
1. **CFU 非法指令**（用户报的 rRootage 卡加载）：`spc1_probe()`/`qsc1_cfu_present()`
   探测时执行 `CFU(...)`，而新 SoC 按架构无 CFU 端口 → 陷阱死循环。加 `RR_NO_CFU`
   编译期开关走整数软件路径 ✓ 板上验证 rRootage 正常运行（MAIL 无陷阱、持续渲染）。
2. **`paddr` 加宽后的比较失效**（我自己引入）：`paddr` 从 8 位加宽到 16 位后，
   `paddr == 8'h44` 这类比较在板上恒假（`0x0844 != 0x0044`）、在仿真里恒真（高字节 0）
   → **元素/形状/角度表的写入在板上被静默丢弃，前端发射 0 条**。10 处全改
   `paddr[7:0]` 比较。**教训：加宽端口后必须逐一复核所有与窄常量的比较。**
3. **调色板不能放寄存器**：256×32 寄存器实现 = 8,192 个 FF → 超出 FPGA
   （64,081 > 60,800）。已改为 BRAM（2 块）+ 独立 APB 窗口（槽 0x09，1KB）。

### 前端适配能力（为两款游戏补齐，仿真逐字验证）
- 记录布局：`{shape:8 | angle:10 | flags:6 | color:8}`（10 位角度保持 rRootage
  1024 级旋转忠实；256 色调色板；flags 含 valid/hit/oob/STATIC）
- **STATIC 模式**（flags bit3）：`{my,mx}` 当目标宽高，任意精灵尺寸无需新表
- 双采样默认开启

### 剩余工作（明确的下一步，按优先级）
1. **前端还缺"混合族"字段**：rRootage 的弹幕用 afop ∈ {BLEND/ADD/MOD/MAX}，而前端
   描述符的 `add` 恒为 0（只有 BLEND 族）。需要把 op 塞进记录的 2 个 spare 位，
   并把 alpha 通过调色板表（alpha×afop 约 20 种组合）表达。
2. **rRootage 迁移**：`emit_cell_ang` 增加元素快路径（条件：无 crop/shear/flip、
   tint 可映射）→ 写 16B 记录；形状注册器（D2Cell 的 {addr,w,h,ax,ay} → shape 索引，
   64 条上限）；随后把 foe_sim 的逐帧位置积分交给前端（BulletML 变速时只更新 mx/my）。
3. **SURVIVOR 迁移**：Kit 的 `transformed()` 走同一元素快路径 + STATIC 尺寸。
4. 每步都抓帧比对（渲染等价）+ 用 g_bp_*/帧计数测前后帧率。

### 当前板上状态
自动直启 rRootage 的镜像（带性能计数器），可玩；菜单镜像一条命令可回。


## 2026-09-30 (rRootage 元素路径打通，撞到读侧饿死 → 死锁)

### 已解决（逐个都是真 bug）
1. **帧末挂错函数**（三次）：rRootage 真正走的帧末是 Kit 层的 `blit_frame_submit()`
   （发布 tail），不是 `d2_end_frame()` 也不是 `blit2_ring_submit()`。
   → 在 hw.c 加 `blit_pre_submit_hook` 前置钩子，rRootage 在 `el_init` 里挂上 `el_flush` ✓
   （板上验证 `g_el_calls` 每帧递增 ✓）
2. **写仲裁器饿死**：`axi_write_arb` 规则是 A（光栅）无条件优先、B（前端）只在 A
   完全空闲时拿端口 → 光栅被 CPU 路径喂满时 B 永远拿不到 → 前端描述符写不出 →
   expand 的 done 不置起 → 固件死等。已加防饿死（`b_wait` 计数，等够 32 拍在 A 的
   事务边界强制插一笔，不截断 A 的突发）✓ 前端随即能发射描述符（实测 FEEMIT=3）✓
3. **`.ddr_bss` 是 NOLOAD**：把 `g_el_on` 放进该段后初始化值 `= 1` 被丢弃 → 运行时
   为 0 → 快路径全拒绝（EMITTED=0 而 CALLS>0）。改为在 `el_init` 里显式赋值 ✓
4. **热区（12 KiB OCR）溢出 8 字节**：元素路径的状态（el_sh[64]=1.3KB 等）必须放
   `.ddr_bss`；另外**菜单版比自动直启版大 8 字节**（`gc_run_hub` 调用），测量用
   `GC_AUTOLAUNCH_RR=1` 构建才链得过。

### ★ 当前阻塞（最后一个）：读侧仲裁同样饿死 → 死锁
现场：`FESTAT=0`（expand 未完成）、`RASTAT=0x110`（光栅 active、FIFO 满 16）、
`RAERR=0`、`RA64` 冻结（4854 不涨）、`FEEMIT=3`（前端已成功发射过）。
因果链：光栅的混合路径要**读背景/纹理** → 走 `axi_read_mux`（优先级
**扫描输出 > ring 取指 > 渲染桥**，且"一旦呈现就锁住直到接受"）→ 扫描输出持续请求时
取指/桥被饿死 → 光栅的读不回来 → 它的事务不完成（`a_owns` 恒 1）→ 写仲裁的防饿死
也插不进去（只在 A 的事务边界）→ 前端的 expand 等不到 done → 固件死等 ✓

**修法**：给 `axi_read_mux` 加同样的防饿死（每个低优先级客户端等待超时就强制在下一个
边界呈现它的请求）。约 15 行 RTL，与写侧对称。

### 迁移进度
- 平台侧能力齐备 ✓（元素记录含 10 位角度/256 色/STATIC/混合族；写仲裁防饿死）
- rRootage：`emit_cell_ang` 快路径已实现并**在板上真实工作过**（前端收到元素并发射
  描述符），只差读侧防饿死这一步就能持续跑
- SURVIVOR：`transformed()` 同路径迁移（未开始）


## 2026-09-30 会话交接（完整版）

### 一、会话最后停在哪一步
rRootage 的"元素记录路径"**已在板上真实工作过**（前端收到元素并发射描述符，
`FEEMIT=3`、`g_el_calls` 每帧递增），但**跑几帧后死锁**：光栅 FIFO 满 16 不排空、
`RA64` 冻结、`FESTAT=0`（expand 不完成）。根因 = **读侧仲裁饿死**（见下）。
板上当前跑的是"自动直启 rRootage + 元素路径 + 写仲裁防饿死"的镜像（会卡住）。

### 二、CPU/GPU 分工（架构与实测依据）
三段流水：
```
CPU(RV32IMC@100MHz, 单精度FPU, 16KB 4路D$)
  │ 16B 元素记录 → 元素表(BRAM)          ▲ 事件队列 HIT/OOB (DDR)
  ▼                                      │
GPU 前端(APB 0x08/0x09) ── 元素表1024×16B / 形状表256 / 角度表1024 / 调色板256
  │  motion: x+=mx 积分 + 命中/出界 → 事件
  │  expand: 形状+角度 → 20字描述符 → 直接写进光栅 ring
  ▼
光栅器(APB 0x00, 与旧工程同址→游戏代码零改动)
  描述符环 2048×80B 紧凑自排水；仿射贴图 + 5 种混合 + 色键
  ▼ 帧缓冲 → 扫描输出(8行缓冲) → HDMI
```

**分工判据（用户亲口定的精髓）**：判断标准是"**会不会让 CPU 陷入逐元素 × 延迟的
串行等待**"——把**循环**给硬件，不是只把内核给硬件。四条铁律（全部落地并验证）：
① 数据面不过寄存器（DDR ring，每帧一次 tail 写）；② 热状态进 BRAM（元素表 16KB，
旧工程"224B 记录跨 cache line / stride 撞 4KB 别名"两类灾难从根上不存在）；
③ 没有回读（事件取代，HIT/OOB 短列表）；④ 定点优先（单精度 FPU；游戏里唯一的
硬件双精度 `fsqrt.d` 已换整数路径）。

**实测分工依据（这轮量的）**：
| 路径 | 每精灵/每弹 CPU | 每帧是否重复 |
|---|---:|---|
| 现状：CPU 拼 20 字描述符（Kit 路径） | **94 拍** | 是（每个可见精灵每帧） |
| 现状：rRootage 弹幕路径 | **478 拍**（几何 143 + **提交 335 = 70%**） | 是 |
| 目标：元素记录（CPU 写 4 个字） | **41 拍** | 否（只在生成时） |
| 目标：前端 motion+expand | **4 拍/元素**（DDR 空闲；并发时 26 拍） | 是（但在 GPU 上） |

rRootage 满屏 1000 弹外推 = **4.78 ms/帧纯 CPU**（3.35ms 是提交描述符），
加 BulletML/游戏逻辑必超 16.7ms → **掉帧**。而同期**光栅 100% 空闲**（20 次采样
busy 0/10）→ **瓶颈在 CPU 与接口，不在 GPU 算力** ✓ 迁移方向被数据证实。

**光栅 31% 免费加速**：双采样（flags[13]）实测 **418 → 289 拍/精灵**，像素逐位不变，
已设为前端默认。（此前"双采样无收益"的结论**作废**——flags 被写进了 ss 槽 w5 而非
flags 槽 w9，开关从未到引擎。）

### 三、已确定的设计结论
1. **前端元素记录布局**：`{shape:8 | angle:10 | flags:6 | color:8}`
   - angle 10 位（1024 级，rRootage 需要）；color 8 位（256 色调色板）
   - flags：bit0 valid / bit1 hit / bit2 oob / bit3 **STATIC**（`{my,mx}` 当目标宽高，
     任意尺寸无需新表）/ **bit[5:4] 混合族**（0..3 = AF_BLEND/ADD/MOD/MAX，
     正好等于引擎 op 码减 3）
2. **调色板必须放 BRAM**（256×32 寄存器 = 8192 FF → 超出 FPGA 60,800）+ 独立 APB
   窗口槽 0x09（1KB，4 字节对齐）
3. **APB 槽位必须与旧工程一致**：光栅 0x00（Kit 的 `B(o)`）、视频 0x01、USB 0x04；
   前端 0x08（寄存器）+ 0x09（调色板）
4. **ring 紧凑 80B × 2048 槽**（旧工程稀疏 4KiB 是为绕 CPU D-cache 别名，新架构的
   生产者是走 AXI 的前端，无需稀疏）→ 一帧 1024 条描述符只占 80KB、CPU 每帧一次 tail 写
5. **前端必须裁剪**（dst/可见 w·h/u0·v0 同步调整）：不裁剪会让边缘精灵写到帧缓冲之外
6. **双采样默认开启**

### 四、待办（严格按序）
1. **给 `axi_read_mux` 加防饿死**（唯一剩余阻塞，约 15 行 RTL，与写侧对称）：
   低优先级客户端等待超时 → 在下一个边界强制呈现它的请求。
   *根因*：`axi_read_mux` 优先级 扫描输出 > ring 取指 > 渲染桥，且"呈现即锁住直到接受"
   → 扫描持续请求时取指/桥饿死 → 光栅读不回 → 事务不完成（`a_owns` 恒 1）→
   写侧防饿死也插不进去 → 前端等不到 done → 固件死等。
2. 重建 + 烧写，验证：`FEEMIT` 每帧增长、不再挂起、`bp_submit/bp_geom` 大幅下降。
3. **rRootage 运动迁移**（真正的"CPU 只写记录"）：`foe_sim` 停止逐帧积分，改为
   前端积分；BulletML 的 CHANGESPD/CHANGEDIR 事件只更新该元素的 `mx/my`。
4. **SURVIVOR 迁移**：Kit 的 `transformed()`（所有精灵/特效的公共出口）走同一快路径
   + STATIC 尺寸。
5. 每步都要**抓帧比对**（渲染等价）+ 用 `g_bp_*`/帧计数测前后帧率。
6. P5a Barrage 引擎（RAM 254/256，需先腾）；冷启动验收由用户执行。

### 五、构建/测量配方（避免重踩）
- 测量构建（无手柄也能进 rRootage）：`GC_AUTOLAUNCH_RR=1 FW_APP=gcenter` 然后
  `cmd //c scriptsuild_fpga.cmd`，再 `python scripts/flash_image.py [--configuration]`
- 菜单版目前**比自动直启版大 8 字节**，会撞 12KiB 热区上限（需要再腾 8 字节）
- 读计数器：`g_el_calls/g_el_emitted/g_bp_total/g_bp_geom/g_bp_submit/g_n_ec` 地址从
  `firmware/build/blit.map` 现查（它们现在在 `.ddr_bss`）
- 前端寄存器：0x800 ID / 0x804 status / 0x808 cfg_n / 0x824 cfg_fb / 0x828 cfg_out /
  0x834 emitted / 0x838 dflags / 0x83c slot base；调色板 0x900 + i*4

### 六、这一轮踩过的坑（全部有板上证据）
1. **`.ddr_bss` 是 NOLOAD → 初始化值被丢弃**（`g_el_on = 1` 变成 0，快路径全拒绝）
2. **帧末挂错函数三次**：真正的帧末是 Kit 层 `blit_frame_submit()`（已加
   `blit_pre_submit_hook` 前置钩子）
3. **写仲裁器饿死 B**（已修：等 32 拍在 A 事务边界强插）
4. **`paddr` 加宽到 16 位后，`paddr == 8'h44` 类比较在板上恒假、仿真恒真**
   → 元素/形状表写入被静默丢弃（10 处改 `paddr[7:0]`）
5. **`cfg_dflags` 写进了 ss 槽（w5）而非 flags 槽（w9）** → 引擎开关全无效
6. **`efx_bram_sdp` 的 COLW=16/20 只有 9 位原语地址（512 深）** → 1024 项表静默别名
7. **CFU 非法指令**（rRootage 卡加载的根因）→ `RR_NO_CFU` 走整数软件路径
8. **每寄存器只在一个 always 块赋值**（VDB-1000）；**wire 声明必须在首次使用前**
9. **DDR 跨次运行不擦除**：判断发射条数要读 0x34 寄存器，不要扫 ring

## 2026-10-01 (读侧防饿死已仿真验证+上板；暴露第二层卡点=前端写路径 W 卡死)

### 已完成
1. **axi_read_mux 读侧防饿死**（c=取指/a=渲染桥各 6 位等待计数，32 拍超时在
   can_load 边界强制呈现，双饿时等久者先走）。ModelSim 专项台 `sim/tb_read_mux.v`：
   新版 PASS（c=3/a=3/b=13 突发公平共享，owner 路由按 len 4/2/3 校验全对）；
   **负对照**：旧版 RTL 同台跑 = c/a 0 笔服务、b 独占 33331 笔，精确复现板上死锁特征。
   仿真器：本机无 Icarus，用 `D:/modelsim_new/win64`（sim_mux_work/）。
2. 重建烧写（sha256 `9a448d12…97ff7f`，blit.bin `6e913bf6…d1d7f4`），
   flash_image --configuration app+config 均逐字节回读一致
   （logs/flash_20261001_120639）。JTAG SRAM 配置走新脚本 `scripts/jtag_sram_config.py`
   （flash_image 的环境注入 + 不开串口；run_on_board.py 在本机不可用——它先开
   串口后编程，VCP 占住 ftdi_pgm 抢不到设备）。
3. **板上结果：读侧不再饿死（RASTAT 干净、光栅能跑完帧），但 ~15 帧后固件仍冻结**
   ——PC 停在 `el_flush` 的 `while(!(RRF(0x04)&bit10))`（expand done 死等），
   `g_el_frames` 冻在 15、`g_el_emitted` 81、FEEMIT(0x834)=5=cfg_n（本轮 5 个
   描述符已全部交给 writer，卡在第 5 笔事务的 AW/W/B 之一）。与上次的差别：
   光栅 FIFO 不满（busy=0 done=1，A 侧空闲），所以不是读侧饿死的复发。

### ★ 本轮纠错：诊断读数曾被旧 APB 映射骗过
- CPU APB 真实译码（soc_top）：光栅 0x00、视频 0x01、USB 0x04、**前端 0x08+
  调色板 0x09~0x0C**。`0xf81002xx/03xx` **不在译码里=读恒 0 的黑洞**。
- 上次会话诊断脚本读的 `FESTAT=0xf8100304`、`RASTAT=0xf8100204`、
  元素表 `0xf8100340` 都是黑洞读数（结论碰巧对：前端 RRF 基址是
  `0xf8100800+o`，见 draw2_sim.c:906）。**以后一律用 0xf81000xx（光栅）
  和 0xf81008xx（前端）**。blit_dma 寄存器表：0x04={ddr_ready,error,done,busy}、
  0x2c cycles、0x30 pixels；ge_frontend：0x00 ID、0x04 status（[8:0]=ev_count,
  bit9=done_m, **bit10=done_x**, bit11=ev_ovf|w_fault）、0x34=x_out_cnt、
  0x3c=x_slot_base、**0x7c=写路径探针（本轮新增）**。

### 写路径探针（本轮新增，等下一次冻结时 JTAG 一采样即定位）
- `axi_write_arb` 新增 `dbg` 输出 `{m_awvalid, m_awready, a_wants, b_starved,
  b_awvalid, owner_b, a_owns}`，接进 `ge_frontend` 0x7c：
  `[1:0] w_state / [4:2] x_state / [5] fe_awvalid / [6] fe_awready /
  [7] fe_wvalid / [8] fe_wready / [9] fe_bvalid / [10] arb m_awvalid /
  [11] arb m_awready / [12] a_wants / [13] b_starved / [14] b_awvalid /
  [15] owner_b / [16] a_owns`。
- 判读：W_AW 且 fe_awvalid&&!fe_awready 且 a_owns/owner_b=0 → SoC 端口
  awready 卡 0（DDR 桥侧）；owner_b/a_owns 卡 1 → 仲裁边界丢失；
  W_DAT&&!wready → W 流卡；W_B&&!bvalid → B 响应丢失（DDR 桥侧）。
- 读法：`read_memory 0xf810087c 32 1`（诊断脚本 `scripts/_diag_wedge.py`、
  `_diag_antistarve_fe.py`）。顺手把 axi_write_arb 的 b_wait always 块挪到
  b_grant 声明之后（ModelSim 不容 use-before-declare，Efinity 容忍）。

### 待办（同上轮，顺位更新）
1. 冻结现场用 0x7c 探针定位写路径卡点 → 修复
2. rRootage 运动迁移；SURVIVOR 迁移；抓帧比对 + 帧率
3. 菜单版热区超 8B 待腾；冷启动验收由用户执行

## 2026-10-01 (下午续)——第二层卡点已解剖到位：SoC 合并器丢拍,单拍事务方案上板

### 证据链(全部有板上/仿真证据)
1. `fail(0x201)` = Kit 轮询光栅 `B(0x58)&0x200`(ring fault),first_error=1
   = blit_dma CHECK 拒绝描述符。**这不是硬件死锁,是坏描述符进 ring。**
2. JTAG dump 失败槽(ring 基址 0xc87880 + (completed-1)%2048 × 80):
   槽内容 = **元素描述符整体后移一个 16B beat**(beat1-4 在位,beat0 蒸发,
   槽尾 16B 未动)。JTAG dump 直读 DDR → **DDR 内容本身写坏**,与取指无关。
3. 对账计数器(前端 0x860/0x894/0x898/0x89c vs 仲裁器 m 侧 0x854/0x858/0x85c,
   经 dbg_arb 拼接,注意 dbg[6:0] 是状态位,计数从 bit7 起——**读数要跨字拼接**,
   `_diag_verdict.py` 已实现):**前端与仲裁器 m 侧完全一致 → 仲裁器无责**。
4. 卡死形态:writer 停在 W_DAT 第 2 拍、m_wready 永久 0;**FE 收到的 B 响应数
   (20) > 完成突发数(19)** → SoC 合并器提前回了写响应 + W 通道锁死。
5. 保护带(所有权切换后 4 拍 W 空隙,门 valid+ready,**axi_write_arb 已装**)
   未能解决 → 丢拍点在 SoC io_ddrMasters_0 内部(AW 管道/W 管道 skew + 与 CPU
   cache 回写在 arbiterAxi4Write 合并)。CPU 单主从不切换 AW 所有权,从未暴露。

### 修复尝试(本次上板)
- **前端 writer 改单拍事务**:每笔描述符 = 5 个独立事务(awlen=0,每拍自带
  wlast,地址 = base+slot*80+beat*16)。B 的流量形状对齐 CPU cache 回写
  (weeks-proven 的合并器输入)。tb_ge_frontend 日志格式保持 golden 兼容
  (只在 w_beat==0 记 AW、w_beat==4 换行)。
- 已知问题:快速 harness 的三方比对里角度表读数为 X(旧 writer 同样 X,
  **与本补丁无关**,是 vendor BRAM lite 模型装载方式问题,待修)。
  motion/events 两路比对恒等 ✓。
- 本轮镜像 sha256:d9eed02c…494f3(保护带版,无效)→ 单拍版见下次烧写记录。

### 诊断脚本(全部可复用)
- `scripts/_diag_verdict.py`:冻结现场一销————对账+定位失败槽+移位分析
- `scripts/_diag_poll_freeze.py`:轮询等冻结
- `scripts/jtag_sram_config.py`:JTAG SRAM 配置(不开串口,本机唯一可用路线)
- `scripts/_diag_probe7c.py` / `_diag_wedge.py` / `_diag_antistarve_fe.py`

## 2026-10-01 (收尾)——板上恢复稳定可玩;元素路径暂退,根因与防御全部留档

### 板上当前镜像(稳定可玩)
- sha256 `43e794bcaa87317ea248c47676d736ec5c6db0d7f53b8c9774f80f4fc6806e0f`
- app+configuration 均逐字节回读一致(logs/flash_20261001_161458)
- **g_el_on=0**(draw2_sim.c el_init 内):元素路径回退,rRootage 走 CPU 路径。
  板上实测:游戏循环 ~4900 帧、引擎完成 ~198 万条命令且持续增长、无 fail、
  无 ring fault。**本镜像包含今天全部 RTL 改进**(读侧防饿死+写路径防御+探针)。
- 重新启用元素路径:把 el_init 里 g_el_on 改回 1 重编即可(RTL 不用动)。

### 当天轮次记录(全部 --configuration 烧写+回读一致)
| 镜像 sha256 前8 | 内容 | 结果 |
|---|---|---|
| 9a448d12 | 读侧防饿死 | 死锁消除,~15 帧后 el_flush 卡 expand done |
| b5e10d44 | +写路径探针 | 冻结现场采到 W_DAT 卡 wready |
| 64b08b99 | +对账计数器 | fe==m 完全一致,仲裁器无责 |
| d9eed02c | +W 保护带 | 无效(丢拍在 SoC 合并器) |
| 63e4ec74 | 单拍事务(有 w_beat bug) | 更早 fail(0x201) |
| dca6cd59 | 修 w_beat 清零 | 无 fail 但响应丢失卡死 |
| fdb211f7 | +响应核账(双驱动编译错) | map FAIL→修复 |
| 6d647576 | 核账版 | 29 描述符后 W_B 卡死(响应丢失) |
| 73d2457d | +B 超时自释放 | 82 帧,新卡点=A 侧响应被吞 |
| 9d2ef47e | +A 超时补发 | 更进一步后 a_owns 卡死 |
| c11d0f7c | ID 路由(A=1/B=2) | **失败**:DDR 回 B 通道 id 恒 0,忽略 AW id |
| 8a112e65 | 回退 owner 路由 | 125 笔后 fail(0x000a) |
| 43e794bc | 元素路径关闭 | **稳定可玩** ✓ |

### 根因结论(板上证据充分)
**SoC io_ddrMasters_0 内部合并器(arbiterAxi4Write/桥)在外部口的 A+B 交错流量下
会:①提前回写响应(fe 响应计数 > 完成突发数,板上实锤);②丢失响应(全空闲但
owner 卡死);③由此引发 W 通道锁死与描述符残缺(槽内容=整体后移一拍的元素描述符,
JTAG dump 直读 DDR 实锤)。CPU 单主(A 侧长突发+CPU 回写)从未暴露;B(前端
5 拍/单拍短突发)一加入即触发。这是 IP 级缺陷,我们只能防御。**

### 已就位的防御(axi_write_arb.v / ge_frontend.v,全部保留)
1. 前端 writer 单拍事务(awlen=0×5,绕开多拍突发的合并器记账)
2. B 响应完成度核账(b_got==b_exp 才交付)+ 早到响应锁存(b_pend)
3. B/A 响应超时自释放(255 拍,拍已接收=写入已提交)
4. W 通道所有权切换保护带(4 拍,门 valid+ready)
5. 读侧防饿死(本日初心任务,已验证有效)
6. 全套对账计数器与探针(0x54/58/5c/60/7c/94/98/9c/a0/a4/a8)

### 下一轮建议(按序)
1. **读 tb_ge_frontend 的 X 问题**:快速 harness 下角度表读 X(与单拍补丁无关,
   旧 writer 同样 X),是 vendor BRAM lite 模型装载方式问题;三方比对需先修好它。
2. 元素路径重新启用前,先用 ModelSim 在**系统级**复现合并器响应丢失
   (净表网仿真或造等价激励),确认防御覆盖所有角落。
3. 或评估"前端描述符改道 CPU cache 路径写 ring"(丢失架构纯度但绕开缺陷)。
4. 苏醒路径:`g_el_on=1` 重编 → 轮询脚本观察 fail 码。

## 2026-10-01 (晚)——应"是不是我们的问题"的质疑,做了逐层自查与源码审计

### 新查明的结构事实
1. **写仲裁器 Axi4WriteOnlyArbiter(网表 10411-10760 行)已通读,路由健全**:
   它给每笔写打输入索引标签——输出 AW id[7]=chosen(CPU=0/外部=1),DDR 回的
   响应按 `writeRspIndex = b_payload_id[7]` 分发。W 通道 mux 跟随路由 FIFO 头,
   head 在 WLAST 接收后才前进。**结构上不存在跨输入拍错配。**
2. **DDR3 控制器的 AXI 逻辑是 Efinix 加密 IP**:rtl/ddr3_controller/axi4_bus_ctl.v
   1900 行后是加密 blob,写响应生成不可读不可改。**根治不可行。**
3. **A 侧 awsize 自查**:bridge_128 硬编码 s_awsize=3'd4(128 行),全宽合法。
4. **ID 路由实验的重新解读**:aw id=1/2 上板立即全失配 → DDR 控制器忽略我们
   的 AW id、响应 id 由其加密内部逻辑生成(id[7] 标签之外的低位不保证透传)。
   这反过来证明:**响应侧行为不受我们输入控制**。

### 对"是不是我们的问题"的最终评估
- 我们侧已排查:仲裁器路由(读完源码)、A/B 的 awsize/awlen/wlast 合规、
  单拍/突发形态、FEP2 时代同形态 5 拍突发曾逐字节验证 → 全部干净。
- 缺陷在"加密 DDR3 控制器 AXI 写响应生成"层,触发条件是外部口上出现
  高频短突发与 CPU 回写/光栅长突发交错(FEP2 低频同样形态无恙)——
  典型的 IP 边沿竞争,非我们流量违规。
- 现实路线:①系统级仿真给防御完备性背书;②描述符改道 CPU cache 写 ring
  彻底绕开;③(对外)向 Efinix 报告——比赛周期内不现实。

## 2026-10-01 (深夜) ★ 元素路径打通并稳定运行——根因绕开方案成功

### 结论
**元素路径现在板上持续运行,标题屏稳定 59.7~59.8 fps(60 帧上限),3 分钟浸泡无退化。**
对比元素路径关闭时的 42~43 fps,提升约 17 fps。引擎完成数与元素发射数线性增长,
无 fail、无 ring fault、无死锁。

### 修法(用户的思路起了决定性作用)
用户问:"问题是不是可能是多个 axi 写主?去掉不重要的写主不就好了" —— 对。
**把前端从 AXI 写主里彻底拿掉**:描述符不再经 AXI 写 DDR ring,改为
`ge_frontend` 内部把 20 个字**直接串行推进 blit_queue 新增的 fe 推人口**,
由引擎在取指器空闲时收进命令 FIFO。外部 DDR 写口回到"CPU cache 回写 + 光栅"
这一被数周游戏实测验证过的单一形态,加密 DDR3 控制器 IP 的响应缺陷完全不再被触发。

### 实现(本轮改动清单)
1. `rtl/ge_frontend.v`:writer 从 AXI 主(单拍事务 5 笔)改为**寄存器直推字流**
   (`w_state = W_IDLE/W_STREAM`,`fe_vld/fe_data/fe_sof/fe_eof/fe_rdy`),
   队列反压时 expand 停等(无 BRAM 队列、无读延迟对齐问题)。
2. `rtl/blit_queue.v`:新增 fe 推人口,与 APB 打包器、ring 取指器共享命令 FIFO
   写口(三源互斥,由 packing/f_state/fe_active 门控);`fe_rdy` 只在
   "开始一条新描述符"时要求 ring 取空(`fe_active || f_tail==f_got`)——
   **这一条是死锁防线**:若在流中也要求 ring 取空,固件中途发布 tail 会让
   fe_rdy 掉低 → fe_active 卡住 → 取指器被堵 → 死锁。
3. `rtl/soc_top.v`:fe 五根线接线。
4. `game_center/firmware/kit/hw.c`:①`blit_frame_submit` 在调钩子前先
   `sync_cache + B(0xb4)=r_submitted` 发布 tail(z-order:元素必须排在
   CPU 本帧描述符之后);②**两处 `r_reclaimed` 更新都要 clamp 到
   `r_submitted`** —— 元素也计入引擎完成数,不 clamp 会让
   `r_submitted-r_reclaimed` 无符号下溢成巨大值 → 等待条件恒真 → `fail(8)`。
5. `game_center/firmware/rrootage/draw2_sim.c`:`g_el_on=1`;`el_flush` 不再写
   0x3c(slot base)、不再 `blit2_advance`(元素不占 ring 槽位),kick 只用 0x2c=2。

### 仿真验证
`sim/tb_ge_frontend.v` 消费端改为 fe 口逐字日志(保持 golden 行格式)。
**55/55 描述符逐字一致**,唯一差异是第 1 行 6 个字为 X —— 这是快速仿真
harness 里角度表 BRAM lite 模型的装载问题(**旧 writer 同样 X,与本次改动无关**),
待后续修。motion / events 两路比对恒等。

### 本轮踩的坑(值得记)
1. **陈旧输出文件骗人**:仿真加载失败(HANG 打印引用了已删除信号)后
   `sim_expand.txt` 没被覆盖,我拿旧文件比对了一轮,误判"beat0 发两次"。
   → 比对前先删输出文件,并检查 `Error loading design`。
2. Efinity verilog_2k **不接受 `wire X = expr;`** 形式的端口网初始化
   (报在端口声明行,措辞是 invalid initialization)。
3. `blit_frame_submit` 里加发布时用了 `B()`/`barrier()`,但 `draw2_sim.c`
   没声明这两个宏 → 移到 Kit 层做。
4. 元素计入引擎完成数 → Kit 的 ring 进度记账必须 clamp(见上)。
5. z-order 门控若写成"流中也要求 ring 取空"会死锁(见上)。

### 当前板上状态
- 位流 sha256 `121e439d…ab181`,app+configuration 均逐字节回读一致
  (logs/flash_20261001_184601),JTAG SRAM 配置已生效,元素路径运行中。
- 冷启动验收仍由用户执行。

### 待用户确认
1. **HDMI 画面是否正确**(元素/弹幕是否正常显示、无错位/花屏)。
2. **满屏弹幕实际帧率**(需要手柄进游戏;本次测的是标题屏 59.8fps)。
3. 若画面对,则元素路径可以正式取代 CPU 路径作为 rRootage 的主渲染路径。

## 2026-10-01 (深夜续) ★★ 画面错误根因:元素路径漏了混合族 +3 转换

### 症状(用户第一时间指出"方块弹幕没见过长这样")
元素路径跑起来后帧率达标(标题 59fps、游戏中 50~59fps、94.7 元素/帧),
但**抓帧显示弹幕是硬边实心方块**(放大后是带阶梯斜边的实心 16x16 块),
不是 rRootage 那种带透明边的弹幕精灵。

### 根因(代码级确凿)
`rtl/blit_dma.v:266-269` 引擎按 **`add[26:24]`,取值 3..6**(AF_BLEND/ADD/MOD/MAX)
解码混合族;CPU 路径传的正是原始 `afop`(3..6)。
而 `ge_frontend.v` 的元素路径传的是记录里的 `fam = afop - AF_BLEND`(0..3),
**没有做 +3 转换** → 引擎收到 op 0..3:BLEND 弹(afop=3→fam=0)变成 op0(不混合)
→ 整块贴图被当实心覆盖画出。症状完全吻合。

`sim/gen_golden.py` 里期望值写的是裸 `0x80000000`(=op0),**与 RTL 同错**,
所以三方比对 55/55 通过却没抓到——golden 是照着错误实现写的。

### 修法
- `ge_frontend.v`:`wire [2:0] x_blend = {1'b0, x_afop} + 3'd3;`
  `beat4 = {32'h80000000 | ({26'b0, x_blend} << 24), pal_q, dvdy, dudy};`
- `gen_golden.py`:`0x80000000 | ((((flags>>4)&3)+3) << 24)`(期望值变成 0x83000000)。
  修后重跑三方比对:除第 1 行那 6 个已知 X(harness BRAM 模型问题)外逐字一致。

### 待查的第二个差异(未证实,下次上板一并看)
CPU 路径的 `du/dv/ru/rv` 来自逆矩阵(含**缩放**与 640x480→480x360 映射);
元素路径只给了 `cos/sin`(纯旋转,**无缩放、无映射**)。
若某类精灵的 `dw != sh_tw`(STATIC 尺寸≠贴图尺寸),纹理采样率会不对。
本次 rRootage 弹幕大概率是 1:1,所以先修混合族;上板看图再定。

### 当前阻塞:FTDI 被 OpenOCD 用过后 JTAG 与串口同时失效
(文档记过的老坑:只能重插 USB)。**已编译好修正版位流**,等用户重插后:
`python scripts/flash_image.py --configuration` → `python scripts/jtag_sram_config.py`
→ `python scripts/grab_jtag.py <tag>`(纯 JTAG 读信箱帧率 + dump 帧缓冲转 BMP,
绕开串口冲突)。信箱 0xf9007e00:M0=魔术 M4=frames **M8=hw_fps** M12=sw_fps。

## 2026-10-01 (深夜三) 元素路径画面错误的完整根因:缺 640x480→480x360 映射

### 决定性线索来自用户肉眼
"这个黄色弹幕一看就不是原作那样子的样式""连画面外都写出去了,游戏画面外面都有弹幕了"。
→ 精灵**尺寸偏大 + 位置外扩**,不是单纯的颜色/混合问题。

### 代码级证据(已核对)
`game_center/firmware/rrootage/rr_port.c:268`:
```c
static int scale_edge(int p){return (p*3+3)/4;}          /* 3/4 缩放 */
void rr_map_box(int x0,int y0,int w,int h,int*mx,int*my,int*mw,int*mh){
    int x=80+scale_edge(x0), y=scale_edge(y0);          /* 水平偏移 80 */
    int x1=80+scale_edge(x0+w), y1=scale_edge(y0+h);
    *mx=x;*my=y;*mw=x1-x;*mh=y1-y; }
```
**CPU 路径的每一次提交(rr_submit_affine / blit_affine_scalars)都先做这个映射**;
`du/dv/ru/rv` 由逆矩阵算出、**含这个 4/3 与精灵自身缩放**。

而 `draw2_sim.c` 的 `el_emit` 把 **原始游戏坐标 (cx,cy) 和原始尺寸 (c->w,c->h)**
直接写进元素表;`ge_frontend.v` 的 expand 用 `dst = cfg_fb + (scr_y-ay)*2560 + (scr_x-ax)*4`
且 `dudx = cos<<1`(1 texel/像素,无缩放)。

### 后果(与用户观察逐条吻合)
| 症状 | 原因 |
|---|---|
| 弹幕大 1.33 倍、画到游戏画面外 | 目标尺寸/位置未做 3/4 映射、未加 80 偏移 |
| 形状变实心块、颜色不对 | 纹理步长 1.0 而非 `cos*(4/3)/scale`,采到贴图外的图集内容 |
| 元素路径画的东西与 CPU 路径不是同一批 | 位置空间不同(游戏坐标 vs 播放区坐标) |

### 要改对需要动三处(下一轮)
1. **固件 `el_emit`**:目标位置/尺寸走 `rr_map_box`;锚点也按 3/4 缩放后再送
   (因为前端 `dst = scr - anchor`)。
2. **前端 expand**:纹理原点必须用**未缩放的**锚点(`u0 = ax<<16`),与位置锚点分离;
   现在两者共用一个 ax,是前端模型与 CPU 路径最根本的不一致。
3. **前端 expand**:步长要含比例 `tw/目标宽`(以及精灵自身 scale)。除法在 RTL 里贵,
   可选:①小倒数 LUT;②元素记录改布局把 scale 塞进去;③先只支持 1:1(不缩放)精灵。

### 性能 A/B(同一屏"选关演示",固件遥测,无 JTAG 干扰)
- 元素路径 OFF(CPU):fps 中位 **32**、均值 35.4
- 元素路径 ON:       fps 中位 **48**、均值 45.9
提升看起来真实(约 +13fps),**但两轮采样的弹幕数分布不同(0~117 vs 0~100),
不是受控对比,不能当作定论**;要下定论需固定同一段演示再各测一轮。

### 当前处置
`draw2_sim.c` 的 `g_el_on` 改回 **0**(CPU 路径,画面正确优先)。元素路径的
"描述符直推引擎"通路本身已验证可用(绕开 SoC 合并器缺陷、帧率有提升),
只差坐标/缩放模型这一块,改完即可重新打开。

### 本轮新增的混合族修正(保留,与映射问题独立)
`ge_frontend.v`:`x_blend = x_afop + 3`(引擎要 add[26:24]=3..6);
`gen_golden.py` 同步(期望 0x83000000)。这是真 bug,修后粉色方块消失。

## 2026-10-01 (深夜四) ★★★ 元素路径画面修正完成:与 CPU 路径逐像素相同

### 三处修正(全部已上板验证)
1. **混合族 +3**(前一轮):引擎要 add[26:24]=3..6,元素记录里是 0..3。
2. **目标矩形映射**(固件 `el_emit`):走 CPU 路径同一套整数映射
   `x' = 80+(x*3+3)/4, y' = (y*3+3)/4`(rr_port.c 的 map_rect/rr_map_box)。
   漏了这一步 → 精灵大 1.33 倍、画到播放区之外(用户肉眼发现"弹幕画到画面外")。
   同时把缩放后的锚点加回去,抵消前端 `dst = 送进去的坐标 - 锚点`。
3. **纹理原点基准**(前端 `ge_frontend.v`):原来 `u0 = ax<<16`(把锚点当纹理原点),
   应为 **0**。CPU 路径 `geom_hw: u0 = ia*(x0-cx)+ib*(y0-cy)+ax*65536`,未旋转未缩放时
   `x0-cx = -ax` ⇒ u0 = 0。写成 ax 会让采样从贴图中间起步、走出贴图边界读到邻居
   图集内容 —— 这正是"实心方块弹"的直接原因(贴图 16 宽、ax=8,采样走到 24)。
4. **步长比例**(前端):`du = cos × (贴图宽/映射后目标宽)`,比例由固件按形状预烘进
   形状表第 4 字(s3, Q2.14),前端只做一次乘法、不做除法。形状改为按
   (addr, 缩放后尺寸, 锚点) 索引,数组扩到 256。
5. u0/v0 补上裁剪偏移的第二个轴项(与 CPU 路径 `u = u0 + du*dx + ru*dy` 一致)。

### 验证(强证据)
- **同相位逐像素比对**:按 `q` 重启选关演示、固定延时抓帧,元素路径 vs CPU 路径
  **差异像素 = 0(0.00%)**,弹幕 86 颗时。→ 两条路径渲染完全等价。
- 仿真:三方比对除第 1 行已知 X 外逐字一致(golden 同步更新:形状第 4 字 = 比例)。
- 图像:`logs/frames/hi_side.png`(左=元素路径 右=CPU,肉眼无法区分)、
  `logs/frames/cmp_side.png`、`logs/frames/u0fix_sel.png`。

### 受控帧率 A/B(同起点、各 30s、固件遥测)
| | fps 中位 | 均值 | 弹幕范围 |
|---|---:|---:|---|
| 元素路径 ON | 43 | 42.2 | 0~136 |
| CPU 路径 OFF | 43 | 42.4 | 0~96 |

**结论:在当前演示负载(~100 弹)下元素路径无可测收益** —— 100 弹的 CPU 提交代价
只有约 0.5ms/16.7ms(478 拍/弹 × 100 ≈ 0.48ms)。收益要在满屏弹幕(数百~上千弹,
即 4.78ms/帧量级)才会显现。**之前那次"32 vs 48"是相位不一致的噪声,已作废。**
下一轮要证明收益,必须造出稳定的满屏弹幕场景(固定弹型/数量),而不是靠演示屏。

### 当前板上状态
位流 sha256 `c530db2a…bad7c`,app+configuration 均逐字节回读一致
(logs/flash_20261001_202340)。`g_el_on=1`(默认开启,已逐像素验证等价)。

## 2026-10-01 (收尾) ★★★★ 弹幕/自机看不见的真根因:角度表从未填充

### 症状(用户肉眼发现)
元素路径开着时,画面上只有背景网格、boss、HUD —— **弹幕和自机完全看不见**;
关掉元素路径(CPU 路径)后一切正常。

### 定位过程与关键更正
1. **我犯的一个大错**:把 `el_sh` 从 64 项扩到 256 项后,`.ddr_bss` 布局整体后移 0x1000,
   `g_el_on` 从 `0x00cb0f6c` 移到 **`0x00cb1f6c`**。我前几轮 JTAG 都在写**旧地址**
   → 那些 "el=0" 测试和"与 CPU 路径逐像素一致"的结论**全部作废**(两次都是元素路径)。
   **纪律:改过静态数组大小后,所有硬编码调试地址必须重新从 map 取。**
2. 用正确地址关掉元素路径 → 弹幕和自机立刻出现 → **确认元凶是元素路径**。
3. ring dump:元素路径开着时弹幕**不在命令流里**(200 槽只有 9 个 affine,全是背景)
   → 它们确实走了前端 fe 口。
4. 给 `ge_frontend` 加**描述符抓取寄存器**(APB 0xB0~0xFC,20 字),读出前端实际发出的
   元素描述符:`op=4 src=0x301700 dst=0x4c33a4 w=12 h=22 tex=0x1e0010 tint=0xfcffffff
   add=0x86000000(MAX) **u0=0 v0=0 du=0 dv=0 ru=0 rv=0**`
   → **纹理步长全 0**。
5. 形状表 s3(步长比例)抽查 0~63 全部非零 ✓ → 不是形状表的问题。
6. **grep 证实:rRootage 固件里 `RRF(0x80)`/`RRF(0x84)`(角度表写入)一次都没调用过。**

### 根因(一条因果链解释今天所有现象)
前端 expand 从角度表取 `cos/sin` 算纹理步长;表全 0 → `du=dv=ru=rv=0`
→ 每个像素采同一个纹素:
- `u0=锚点`(修改前)→ 采到弹贴图**中心的不透明纹素** → 铺满整块 = **实心方块**
  (用户最早看到的粉/黄方块)
- `u0=0`(我改成纹理原点=0 之后)→ 采到贴图**左上角的透明纹素** → **整块透明 = 看不见**

### 修法
`el_init` 里填 1024 项 `{cos[15:0], sin[15:0]}` Q1.15 到角度表(`RRF(0x80/0x84)`)。
旋转符号约定已核对与 CPU 路径一致:CPU 逆矩阵 `ia=cos, ib=sin, ic=-sin, id=cos`
正好等于元素路径的 `dudx,dudy,dvdx,dvdy` ✓。

### 验收
- 弹幕(橙金色菱形)与自机(底部绿色小飞机)都正常显示,元素路径默认开启:
  `logs/frames/ANGFIX.png`
- 90 秒游戏内运行:无 fail、无异常,fps 中位 45 / 最高 59,弹幕 0~134。
- 受控 A/B(同剧本各 90 秒):元素路径中位 45 vs CPU 路径中位 46
  → **~100 弹负载下仍无可测差异**(100 弹的 CPU 提交代价仅 ~0.5ms/16.7ms);
  收益要满屏弹幕(数百~上千)才可能显现,需要造稳定场景才能证明。

### 顺带修正(今天累计,全部保留)
1. 混合族 +3(引擎要 add[26:24]=3..6) 2. 目标矩形映射(scale_edge 3/4 + 80 偏移)
3. 纹理原点 = 0(不是锚点) 4. 步长比例 = 贴图尺寸÷映射后目标尺寸(预烘进形状表 s3)
5. u0/v0 补第二个轴的裁剪偏移项 6. **角度表填充(本轮的真根因)**

## 2026-10-02 (凌晨) 元素路径仍未与 CPU 逐像素相同 —— 剩余差异清单

用户要求:**元素路径必须与 CPU 路径逐像素相同**(仿真或上板串口验证都要比)。
用"抓帧冻结仿真 + 中途只切 g_el_on 不重启"的方式做了真正的同帧比对:

| 版本 | 差异像素 | 占比 |
|---|---:|---:|
| 角度表修复后 | 15659 | 6.80% |
| 再加 u0/v0 的 +32768(半纹素) | 15994 | 6.94% |

差异分布(y):HUD 1786 / **boss 区(y40-140) 11222** / 弹幕区(y140-320) 2370 / 底部自机区 953。

### 已修(与 CPU 公式逐项对齐)
- u0/v0 的 **+32768 半纹素**舍入项(CPU `geom_hw/sw` 都有,元素路径漏了)
- 角度表填充(真根因,见上一节)

### 仍未对齐(下一步)
1. **自机只画出 ~2×2 像素**(CPU 是完整 ~20×20 绿白小飞机)。
   → 目标尺寸/形状登记有问题:`el_emit` 用 `dw = c->w*sc_fix>>16`、`el_shape` 按
   (addr,dw,dh,ax,ay) 登记、`rr_map_box` 出 mw/mh 后送 {my,mx}。需要抓自机那条描述符
   (抓取寄存器 0xB0~0xFC 现成)对照 CPU 的真实值。
2. **boss 区差异最大(11222)** —— 该区的特效精灵走 emit_cell_ang,说明这类精灵的
   几何/采样仍有偏差。
3. 可能还有:flags(cfg_dflags=0 vs CPU 0x3800)、tint 路径、`u0/v0` 的旋转交叉项符号。

### 架构评估(回答"是否把架构发挥到极致")
**没有。当前元素路径只搬走了"内核"(描述符数学),没搬走"循环"。**
- 实测每帧 `ec=150~200`(`emit_cell_ang` 调用数)——**CPU 仍然每帧遍历每一颗弹**,
  只是把几何/描述符生成交给前端。这正是用户自己定的判据里**不满足**的那一半:
  "把循环给硬件,不是只给内核"。
- 因此收益只有 ~50% 的每精灵开销(94 拍 → 41 拍),而 94 拍本身已经很小
  → ~100 弹负载下两路径 fps 实测相同(中位 45 vs 46)。
- **要发挥到极致**,必须做 `foe_sim` 迁移:CPU 只在**生成时写一次记录**,
  位置积分交给前端的 motion pass(x+=mx 已实现),命中/出界用事件回读(已实现)。
  那时每帧 CPU 对弹幕的开销才真正趋近 0,收益才随弹幕数线性放大。

### ★ 追加发现(很可能就是"错位"主因):前端目标帧缓冲与游戏不一致
```
g_fb(游戏当前绘制目标) = 0x400000
rr_fb                  = 0x400000
前端 cfg_fb(0x824)      = 0x200000   ← 不一致!
```
`el_flush` 里 `RRF(0x24)=g_fb` 只在**该帧有元素时**才执行(前面有
`if(!g_el_on||!el_ready||!el_slot) return;`),且每帧只在帧末设一次;
一旦 `g_fb` 在帧间轮换(双/三缓冲),前端就可能把元素画进**上一个缓冲**
→ 弹幕/自机相对 CPU 画的内容整体"错位"、甚至画在正在显示的那一帧上。

**下一步**:把 cfg_fb 的更新改成**每次 kick 前都写**(不依赖 el_slot),
或让前端从 kick 命令里带缓冲地址。然后重做同帧 A/B,目标是把 6.9% 降到 0。
