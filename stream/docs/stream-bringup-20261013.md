# stream 上板基线与后续三阶段 —— 设计与施工记录（2026-10-13）

本文件由外部协作者（ZCode）写在 `stream/docs/` 下，**不提交、不推送**，仅作本机施工记录。
一切改动只在本地工作副本里做；`main` 的远端引用一个字节都不动。

## 0. 起点与身份（先钉死，别记错）

- 主线 = `riscv_hdmi` 仓库 `main`，本机检出 `2026qs/main_latest`（detached，`9bdbc0f`，2026-10-13）。
- **`origin/main` 与 `origin/arch/bullet-stream` 指向同一个提交**（`9bdbc0f`）——stream 已并入 main，
  所以"以 main 为主线"和"用队友的 stream 树"是同一件事，无需切分支。
- 队友的实验工程 = `stream/riscv_hdmi_w2.xml`（2px 写通路 + op9 批量 + sp_cfu）；
  主线工程 = `riscv_hdmi.xml`。
- SoC 配置：I$ 16 KiB / 4-way，D$ 4 KiB / 1-way，OCR 32 KiB（`ip/soc/settings.json`）。

## 1. 验收口径（用户 2026-10-13 定）

1. **玩法形态一致，允许亚像素/舍入差**：弹数、轨迹、弹幕形态、HUD 必须一模一样；
   不做位级 `desc_hash` 门，但回归用 stream 自己的逐步对拍 + 形态比对。
2. **帧率必须墙钟实测**：以板上 `rr_bench` 的 y 键风暴（≈1010 弹）与正常游戏两组数字为准；
   遥测比值不算证据。
3. **冷启动与画面手感由用户确认**：协作者不得自称"已验证"；烧写必须逐字节回读比对。
4. **对照基线**：main 现状 ≈13.5~15 fps（风暴）/ 55.8 fps（正常游戏）。

## 2. 里程碑 1：把队友这条链在本机跑通并上板拿基线

### 2.1 已知的本机环境事实（本轮踩出来的，下次直接用）

| 事项 | 事实 |
| --- | --- |
| Efinity | `D:\Efinity\2026.1`；必须先 `bin\setup.bat` 再 `efx_run.bat` |
| RISC-V 工具链 | `D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin`（`riscv-none-elf-gcc.exe` 就在 bin 里） |
| 必需环境变量 | `EFINITY_HOME`、`EFINITY_RISCV_TOOLCHAIN`（子目录 bin）、`EFXPGM_HOME`、`EFXDBG_HOME` |
| 资产生成（PIL） | Efinity 的 python311 **没有 PIL**；用 conda python（PIL 10.4.0 / numpy）先跑
`game_center/scripts/build_assets.py` 一遍，输出比输入新后 Efinity 侧会自动跳过 |
| Git Bash 调 cmd | `cmd.exe /c "..."` 会被吞（只开个壳）——一律用 Python `subprocess.run([...])` 列表形式 |
| w2 产物落点 | 中间物在**仓库根**：`main_latest/work_syn_w2`、`work_pnr_w2`、`main_latest/outflow/` |
| 宿主编译器 | conda 通道 SSL 失败（两次）；改用 `zig cc`（`C:\Users\Eren_change\tool\zig`），
编译命令与 `build_host.py` 同源，只换编译器 |
| 板测脚本 | `scripts/rr_bench.py <秒> <名> <串口>`（默认 COM22，本机板是 COM11/12）、
`scripts/test_all_games_board.py`、`scripts/run_on_board.py` |

### 2.2 步骤与判据

1. **宿主回归门**：`test_soa` + `test_foe_parity` 全绿才继续（不过就停下来查语义，不硬上板）。
2. **编 w2 位流**：`stream/scripts/build_fpga_w2.cmd`（内部：`gen_top_w2.py` → `gen_xml_w2.py` →
`build_firmware.py --init` → `efx_run.bat stream/riscv_hdmi_w2.xml --flow compile`）。产物
`outflow/riscv_hdmi_w2.hex|.bit`，**记 sha256**（位流不可复现，身份只能靠 sha）。
3. **编 SoA 固件**：`stream/scripts/build_firmware_soa.py`（生成 `*_soa.c` 并替换
`foe_sim.c/frame_sim.c/draw2_sim.c/rr_port.c`，接口与标准镜像一致）。**必须在 P&R 结束后再编**，
避免抢 `firmware/build/*.elf`。
4. **上板**：`scripts/run_on_board.py` 配位流 → 应用镜像烧 flash 并**逐字节回读比对**。
   出数字一律走 flash+run_on_board；`dev.py` 的 JTAG DDR 热加载只用于快速迭代，不用于取数。
5. **测**：风暴（y 键，≈1010 弹）、正常游戏、五游戏回归各一组；记帧率、`RRL/RRP/RRFT` 分节。
6. **交付**：数字 + 位流/固件 sha256 交给用户；冷启动与画面由用户按。

## 3. 里程碑 1 实测结果（2026-10-13，板上墙钟）

**产物身份**
- w2 位流（`outflow/riscv_hdmi.hex`）sha256 `c7e8de75cbacafc9ec1b22b928dceac051d2b829e4a641078b39850a51f00e99`
- SoA 应用镜像（`firmware/build/app.flash.bin`）sha256 `b8e4c696de3ebfb383116c551d94018234b107588233c0291c17e887e19d0371`，
  4,907,076 B，烧到 flash `0x00200000`，**逐字节回读一致**；stock 对照镜像 4,902,876 B。
- 资源：**RAM 252/256（只剩 4 块）**，其中新增的 `u_sprite_batch` 占 14 块；
  时序：`core_clk` 最坏路径 9.252 ns / 10 ns，**setup 余量 +0.748 ns，hold +0.026 ns**。

**宿主门**：`test_soa` 全绿（`hash=8651c5163347294a n=162`）；`test_foe_parity` = `PASS: foe hot loop parity`。

**同一位流、只换固件的 A/B（y 键风暴，≈1010 弹，稳态窗口）**

| 指标 | stock（AoS） | SoA | 倍数 |
| --- | ---: | ---: | ---: |
| 帧总时间 / 帧率 | 55.7 ms / **17.9 fps** | 28.0 ms / **35.8 fps** | **2.0×** |
| logic | 19.1 ms | 10.8 ms | 1.8× |
| render | 36.6 ms | 17.1 ms | 2.1× |
| render·弹幕绘制 | 26.5 ms | **7.0 ms** | **3.8×** |
| render·引擎 | 12.1 ms | 10.8 ms | ~1.1× |
| render·ringwait | 2.9 ms | 2.8 ms | — |
| 风暴逻辑 p50 / 步 | 8.7 ms | 10.5 ms | （口径不同，见下） |

**其它场景**：正常游戏（stage 0 NORMAL、按住开火）**59 fps 锁 vsync**；五游戏回归
（shmup/qb/ecs/rrootage/kit）**全部 PASS 并回到大厅**。

**读法（别误读）**
- 跨位流不可直接比：main 那条 13.5~15 fps 是在 **unified-soc + FEP2** 位流上量的；
  本轮的 2.0× 是**同一位流**下的固件 A/B，归因干净。
- stock 在 w2 上 17.9 fps ≈ 比 main 位流上的 13.5~15 fps 高 ~20~30%，这部分是
  **w2 硬件（2px 写 + op9/sprite_batch）**的贡献。
- **render 里现在最大的是引擎（10.8 ms）与 ringwait（2.8 ms）**，CPU 提交不再是主体——
  顺序与预判一致：CPU 松手后，引擎/DDR 接棒。
- `foe_p50_us` 在 SoA 上反而更高：RRBN 的逐步口径在 SoA 里被重组过（motion/collide 拆分），
  该字段两版不可直接比；以 `RRL logic` 为准。
- 最坏帧（RRPX total）= 77.6 ms，其中 `foe` 60 ms —— 风暴起爆瞬间的逻辑尖峰，
  是下一阶段要打的抖动源。

**下一阶段的量化目标**：要进 60 fps（16.7 ms）还差约 11 ms ——
logic 10.8 ms（③ 片上表把它压到 <2 ms）与 render 17.1 ms（② 把 rRootage 弹幕接 op9 喂入口，
把引擎与 ringwait 一起压下去）。

## 5. 阶段二实测：op9 硬件喂入 + 运行期旋钮 A/B（2026-10-13，全串口）

**结论：op9（硬件 sprite_batch 喂弹）已经默认开启**（`g_sp_bullets=1`，`rr_port_soa.c:158`），
所以阶段二不是"接上去"，而是"把它量出来"。同场风暴中途按 `k` 关掉它（固件回显
`[rr] sp_bullets=0`，证明开关真到被测对象）：

| | A：硬件 op9（默认） | B：CPU 环路径 |
| --- | ---: | ---: |
| 帧总时间 / 帧率 | 24.3 ms / **41.2 fps** | 49.3 ms / **20.3 fps** |
| 弹幕绘制 | **6.3 ms** | 19.8 ms |
| logic | 8.0 ms | 19.5 ms（环背压溢出到逻辑段） |
| engine / ringwait | 9.8 / 2.8 ms | 11.2 / 2.8 ms |

→ **op9 值 2.0×**（同场风暴，弹幕绘制 3.1×）。我们之前那个 35.8 fps 已含这笔。

**口径修正**：35.8 fps 是含风暴爬升/衰减窗口的平均；**满相稳态（1011~1012 弹）是
20.5 ms ≈ 48.8 fps**。

**运行期旋钮 A/B（翻转式，按固件回显归组，抵消风暴漂移）**
- `t`（flag13 双采样，默认 1）：满相 8 段 × 6 s → **开 48.8 fps / engine 6.5 ms / ringwait 2.8 ms**；
  关 46.2 fps / engine 8.1 ms / ringwait 4.0 ms。**默认正确，flag13 值 +5.6%**（先在稀疏相位测得相反
  结论，满相复测后修正 —— 稀疏相位（`bullet` 0.5 ms）不可用于 A/B）。
- `e`（环发布批次）：**不测**——记忆里已有"描述符写入/整 cache 发布/命令数经交替 A/B 已证非瓶颈，勿重试"。
- **`g`（运行期改软件环深）会挂住总线**：满相下按 `g` 后 `r_b4`（发布尾）归零、引擎不再排空、
  32 条在途卡死，固件看门狗 2 s 后报 **`FAIL=00000008`**（`fail()` 是死循环，按键救不回）。
  机制：`rr_port_soa.c` 的 `g` 分支只改 `ring_sw_slots`，没有做 `ring_toggle()` 那样的
  **先排空 + 重定位** → 触发 hw.c 的"尾对齐即视为空闲"重定位竞争。
  **建议**：给该分支补 drain+re-base，或直接删掉这个诊断键。

**恢复办法（板子被 fail 挂住时）**：`python tmp/flash_run.py` —— 它重写 app 并在结尾
JTAG 重配位流，等价一次软复位（本机 `scripts/run_on_board.py` 不可用：`ftdi_pgm.bat` 的
python env 冲突 → "Expected one FT4232H channel B"）。

**下一步的靶点（读通路）**：`[RREV]` 里 `rwait=12.6M` / `wall_us=44.1M` ⇒ 引擎约 **29% 时间
在等读数据**；渲染里 engine 6.5 ms + ringwait 2.8 ms 是满相最大项。stream 自己的
`ARCHITECTURE.md` 也把"2px 读（桥 R 口扩展）"列为未完成项（写侧已 2px）。
确认实验（把 mux 池深 4→8，看 `rwait` 是否下降）需要 **JTAG halt**（`scripts/exp_muxdepth.py`），
已推迟到用户在板边时执行。

## 6. 弹数 → 帧率 曲线（2026-10-13，"弹幕多的时候还卡吗"的正面回答）

口径：全部 `status=1` 的游戏内遥测窗口（每窗口 60 帧），帧时取 `RRL total`，最坏帧取 `RRPX total`。

| 弹数 | 场景 | 平均帧时 | 平均 fps | 最坏帧 | 最低窗口 fps |
| --- | --- | ---: | ---: | ---: | ---: |
| 0~100 | 自然游玩（6 关） | 17.0 ms | **59.0** | 66.4 ms | 50 |
| 100~200 | 自然游玩 | 18.6 ms | 53.8 | 35.2 ms | 46 |
| 200~300 | 自然游玩 | 19.1 ms | 52.4 | 57.0 ms | 36 |
| 300~400 | 自然游玩 | 18.8 ms | 53.1 | 30.0 ms | 47 |
| ~621 | 风暴（无敌固定场景） | 17.4 ms | 57.5 | 31.0 ms | 57 |
| 1000~1012 | 风暴 | 27.5 ms | 36.3（窗口平均，含起伏）<br>**48.8（满相稳态）** | 62.4 ms | 30 |

原固件同口径对照：~750 弹 51.5 fps；1000~1012 弹 **18.2 fps**。

**两个必须说清楚的结论**

1. **弹数不是单变量**：自然玩法 100~400 颗（52~54 fps）比风暴 621 颗（57.5 fps）**还慢**。
   差别在于一帧里混了 boss 弹幕机、激光、碎片与**混合弹型**（打散 op9 的四颗一批）。
   所以"弹幕多就掉帧"要修正成"**一帧里要处理多少种东西、能不能批量**"。
2. **400~800 这段填不出来**（两条路都不通，已试）：
   - 自然玩法上不到：扫了 6 关（0/6/12/20/28/34），自然弹数最多 363。
   - 停风暴不衰减：`rr_bench_stop()` 只清 `s_on`（停报告/计步），**电池是真实 boss 还在开火**，
     实测停后弹数仍 1007~1011 不降（`tmp/decay.py`）。
   - 想要这段只能改场景（减电池数）或加"无敌正常玩法"开关，两者都要动队友源码，未做。

**顺带两条负面结论（省得后人再试）**

- **板端固件没有"自机无敌的正常玩法"编译开关**：`frame_sim_soa.c` 里 `#ifdef RR_INVINCIBLE`
  落在 `#else`（host/独立构建）分支；板端定义 `RR_GAME_CENTER` 走 `#include "rr_loop.inc"`，
  而 rr_loop.inc 只有风暴 bench 那一处钉 `invCnt`（`rr_loop.inc:41`）。
  所以 `-DRR_INVINCIBLE` 编译出来的镜像是**逐字节相同**的（sha `b8e4c696…`），实测确认。
- 自然玩法里同样有单帧尖峰（0~100 弹那格最坏帧 66.4 ms），所以"卡"有时来自尖峰而非持续负载。

## 7. 演示模式 + 屏幕帧率（2026-10-13 晚间，用户点单功能）

**目的**：rRootage 有"活弹超过 180 就把逻辑步间隔从 16 ms 爬向 32 ms"的降速机制
（`foe_sim.c` 的 `interval`/`processSpeedDownBulletsNum`），会把满弹幕帧率"美化"一倍，
没法展示真实性能。演示模式 = **自机无敌 + 关掉降速**，游戏仍由玩家操作。

**开关**：手柄 **Y**（`USB_GAMEPAD_BTN_Y = 1<<15` 硬件本来就有，只是以前没往游戏层传；
`gc_common.h` 加 `GC_Y`，`gc_common.c` 映射）+ 串口键 **`i`**（同一开关，便于无手柄切换与
无人在场时自测）。回显 `[rr] demo=%u`。

**生效**（`rr_loop.inc`，约 6 行）：每帧 `nowait = g_demo ? 1 : 0;`（关降速）、
`if(g_demo) ship.invCnt = 1000;`（无敌，和风暴 bench 同法）。演示优先于风暴 bench。

**屏幕叠加**（`rr_port.c` 的 `demo_overlay()`，`rr_loop.inc` 在 `render_frame()` 后调用）：
- 位置：**游戏画面之外的右侧黑边**（游戏坐标 x 512..636 → 屏幕 x 464..557）。
  关键事实：可见场地/裁剪带是游戏坐标 `[128,512)` → 屏幕 `[176,464)`；`FB_W=640` 只能
  映射到屏幕 `[80,560)`，所以边距可画范围就是 `[464,560)`。**画在这里就不占任何游戏元素**
  （曾经画在场地内，压到了 boss 计时器那行，被用户否掉）。
- 画法：`d2_set_clip_x(0,FB_W)` 临时解除场地裁剪 → 黑底 `d2_box` 擦上一帧 → 写两行 →
  恢复裁剪。边距在游戏内不重画，所以黑底是必须的（否则残影）；大厅会重画这块，
  实测退回大厅后无残留（37 px 是大厅自己的内容）。
- 内容：上行 `FPS nn`（每帧都画），下行 `DEMO`（仅演示模式）；**一律纯白**（用户定，
  不做颜色分级）。字形用 `letter_draw`：**d=0 时字形画在锚点左侧**，所以要像
  `num_draw_center` 那样"从右往左、每字 x -= 1.7*size"，用 `letter_string` 的右向排会
  顺序反+字压字（踩过）。字形比锚点高出约 6~8 px，锚点要留出顶部余量。
- 代价：每帧多约 30 个 HUD 方块（demo_text 每字形约 3 个方块），量级 0.3~0.6 ms。

**实测（串口，y 风暴）**：普通段 33 fps / 每窗口约 58 逻辑步；**演示段 10.8 fps / 300 逻辑步**
→ 降速确已关掉。**满屏 1010 弹全速的真实帧率 ≈ 11 fps** —— 之前的 49 fps 有一半是游戏
降速换来的。这就是"把遮羞布拿掉"的结果；正常弹数下开演示模式仍满帧。

**默认关**，不动正常玩法。

## 8. 弹幕朝向回归修复（2026-10-13 晚，用户报告"子弹不旋转"）

**现象**：纯原版（stock 固件）子弹朝向正确、会转；SoA/op9 那几版朝向错、看着像不旋转。

**定位（纯代码 + 数值对比，未用视觉判断）**
- 原版绘制角 = `1023 - get_deg(x - px, y - py)`（`frame_sim.c:454`、`boss_sim.c:1195`）。
- SoA 板端绘制（`gen_foe_soa.py` 生成的 `foe_draw_bullets`）两分支都传 **`h[i].d`**（运动方向）✗。
- 但生成器**自己**在第 141 行已经算好并保存了正解：
  `h[i].ang = (int16_t)(1023 - get_deg(h[i].x - h[i].px, h[i].y - h[i].py));`（还带"增量变了才重算"的优化），
  SoA 的 `drawlist.c:115` 用的也是 `s->ang[slot]` ✓。**即：值算好了，绘制那两行没去用它。**
- 数值核对（Python 逐字复现 `tantbl`/`sctbl`/`get_deg`）：对 d=0..1023 比较 `d` 与 `1023-get_deg(dx,dy)`，
  **1024 个角度全部不等**（d=0→1023、1→1022、…、256→767），约 180° 反向/镜像。

**修复**：只改生成器 `stream/scripts/gen_foe_soa.py` 的两处 —— 两条分支（硬件 op9 / CPU 环）都改用
`h[i].ang`。改生成器而不是生成物（`foe_sim_soa.c` 每次构建重生成，改它会被冲掉）。
给 `stream/include/foe_soa.h` / `stream/src/foe_soa.c` 加 `ang` 字段的两行**已回退**（那是 SoA 核那条路，
与板端无关，保持改动最小）。

**验证**：宿主回归门 PASS（`test_soa` + `test_foe_parity`，后者本身就是 SoA 对拍 foe_sim）；
编译 ✓；烧板 app sha `cb00983a…`（逐字节回读一致）；五游戏回归全 PASS；
风暴 30.5 ms / 32.8 fps（同量级，无退化）。**弹幕朝向的最终确认需要用户肉眼。**

## 9. 里程碑 2/3（等基线数字回来再细化）

- ① 的**真正落点**：SoA 固件替代了 `foe_sim.c` 但数据来源仍在 DDR，所以里程碑 1 量到的是
  "布局 + dense live + BML 只在发射"的收益，**不含片上表**。
- ③ 的缺口：`stream/rtl/bullet_unit.v` 存在，但 **w2 顶层只有一行注释**（`ddr3_example_top_w2.v:756`），
  固件也不编它。要上板必须：接顶层 + 接固件（spawn 写口、tick、完成中断）+ 解决 BRAM。
- **③ 开工前必须先定的取舍**：弹体表按现布局（每弹 387 bit ≈ 48 B）在 N=1024 时要 ≈48 块，
  而全芯片只剩 18 块。两条路：瘦记录到 15~23 块，或缩纹理缓存（48 块）让位。**开工前单独确认。**
- ② 最轻：op9 批量硬件已在 w2 位流里、kit 那条路的固件也已就绪，缺的是把 rRootage 弹幕接到
  op9 喂入口。

## 4. 风险与回滚

- 位流不可复现 → 每版记 sha256；烧写逐字节回读（历史上有两次假 "PASS"）。
- 改数组大小会让 `.ddr_bss` 漂移（曾漂 0x1000 导致写错 `g_el_on` 地址）→ 本阶段不动大小、不写死地址。
- 扫描输出行预取被饿 → 粉条/underflow；任何 DDR 相关改动都要看 `underflows` 计数。
- 回滚：本阶段只"编 + 烧 + 量"，除装工具（zig）外不改源文件即可回退。
- 磁盘：C: 曾 100% 满；PnR 中间物与 hex 副本是大头，出问题先删可再生的中间物。
