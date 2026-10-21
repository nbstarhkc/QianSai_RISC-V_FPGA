# M0 基线：方案 C 的起点

日期：2026-10-21
范围：main `3c7d639`（元素表 Boss 测试模式已上板验证）
结论先行：**FPU 可以去掉**——真正逐弹的热点只有 `sp_make_words` 的屏幕映射和
`sc/inv` 两处浮点；Boss/自机/命中这些每帧一次的浮点用软浮点也可接受；真正
需要小心的是 `rr_fastmath.h` 的 double 开方/除法（爆炸线段）和 BML 的 Q16.112
梯度，这两处必须在去 D 之前换掉。

## 1. 资源基线

来源：`outflow/riscv_hdmi.hier_util.rpt`（当前位流，main 3c7d639 + 手柄 X 计数）。

| 项 | 数值 | 说明 |
|---|---:|---|
| 设计总量 | 60,782 XLR | 器件约 60,800，余量极小 |
| `system_fpu_logic` | **7,642.5 XLR**（12%） | 去掉后是主要腾挪空间 |
| FPU LUT4 | 3,491 | 其中独立 2,442 |
| FPU FF | 1,937 | |
| FPU DSP | 9 | |
| BRAM | 255 / 256 | 不可再增（除非复用） |
| DSP | 65 / 160 | 有空间 |
| 最差 setup slack | +0.09 ns | 已经很紧；去掉 FPU 应会改善 |

位流：`outflow/riscv_hdmi.bit`，sha256
`1ec33c5cebaa07c3bb2a6330f368ba3e5cb71bb0366e44e4c5ec4dd4e5de40b1`。
（位流构建不可复现，身份以 sha256 + 报告为准。）

## 2. 构建与烧写基线

- SoC 配置：`ip/soc/settings.json`，当前 `FPU=1'b1`、`FPEXT=1'b1`；
  `MULDIV_EXT=1'b0`（M 扩展仍按 `rv32im` 编译，M4 需确认该选项语义）。
- 工具链：`scripts/build_firmware.py` 按 settings 自动选
  `-march=rv32imfd -mabi=ilp32d`；`FPU=0` 时会自动变成 `rv32im/ilp32`。
- 固件：`stream/scripts/build_firmware_soa.py --init`（生成 SoA 树 → 调
  `scripts/build_firmware.py`）。
- 产物：`firmware/build/app.flash.bin`，4,935,036 B，头部长度 0x4b4d5c，
  CRC 0xac44fbfd，sha256
  `586b35810624e2e70a4940bedafb992e2316a8cc9167f3b9e3bb6bd6818d7497`。
- 烧写：`scripts/flash_image.py --image ... --configuration`，逐字节回读；
  冷启动仍需用户验证。
- FPGA：`stream/scripts/build_fpga_w2.cmd`（需 `EFINITY_HOME`）。
- 环境：`EFINITY_HOME=D:\Efinity\2026.1`、
  `EFINITY_RISCV_TOOLCHAIN=D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin`；
  Python 3.8：`C:\Users\Eren_change\AppData\Local\Programs\Python\Python38\python.exe`；
  串口脚本用 miniconda 的 python（pyserial）。

## 3. 浮点站点清单（按热度和风险排序）

| 站点 | 频率 | 当前实现 | 处理 | 里程碑 |
|---|---|---|---|---|
| `sp_make_words` 屏幕映射 | 每弹每帧 | `x/10000*38.6274+320`，两次 float 乘加 + 取整 | Q32 常数乘 + 移位，整数取整 | **M1** |
| `sp_make_words` 的 `sc/inv` | 每弹每帧 | `size/nominal`、`65536/sc` 两次 float 除 | 按 (尺寸, cell) 预计算；或 Q16 乘 + 倒数 | **M1/M2** |
| `ds.size` / `bsize_f` | 每弹生成/回写 | Q8 尺寸转 float 再转 Q48 | 热视图存 Q8 或 Q16，去掉 float | M2 |
| `d2_shape` / `emit_cell`（CPU 回退、异形） | 超出硬件契约的弹、激光、碎片 | 大量 float（199 处），`sqrtf`、`lrintf` | 定点化；保留接口 | M2 |
| `rr_fastmath.h` 的 `d2_sqrt_d`/`d2_div_d` | 爆炸线段/三角形，每帧数百条 | **double 开方/除法**（靠 D 扩展） | 换整数开方/除法或专用加速器 | **M2/M4** |
| BML `bml_grad_t` | 每段设置一次 + 每帧 `lin_get` | **Q16.112 用 double 承载** | 128 位整数 Q16.112，逐位对拍 | **M3** |
| Boss/自机/Shot/Frag 逻辑 | 每帧数次 | 普通 float（`frame_sim.c` 105 处、`boss_sim.c` 70 处） | 先软浮点；超预算再定点 | M4 |
| 文字/格式/探针 | 少量 | float 格式、探针 | 无所谓，软浮点 | — |

关键量：

- `D2_PX = 38.6274f`，`FIELD_SCREEN_RATIO = 10000`；
  `K = D2_PX/10000 = 0.00386274`；建议 `K_Q32 = round(K*2^32)`，
  `sx_q16 = (320<<16) + ((wx*K_Q32) >> 16)`，再按原版
  `(int)(sx±0.5)` 的“远离零”规则取整。
- `wx` 范围约 ±40960、`wy` 约 ±61440（`FIELD_WIDTH_8/2`、`FIELD_HEIGHT_8/2`），
  乘积在 64 位内，Q16 屏幕坐标在 int32 内。
- `sc = size/nominal`，`sc_fix = sc*65536`，`inv_fix = 65536/sc`；
  `nominal` 来自 atlas（每 cell 一个 float）。元素场景尺寸固定 0.4，
  4 个颜色 × 1 个形状，`sc/inv` 每帧只需算 4 次。
- BML 梯度的精度要求：`0.5/60*15` 这类值必须靠 double 的 2^-56 分辨率
  才能落回 0.125，Q16.16 不够——M3 必须用 Q16.112（128 位）整数，
  不能降精度。
- `rr_fastmath`：`d2_div_d` 的整数替代是 64 位除法；`d2_isqrt64` 的
  参考实现是 32 轮位循环。去 D 后这两条路径要么用整数实现，要么用
  M5 释放出的逻辑做专用 sqrt/div 加速器。**这是去 D 的最大功能风险。**

## 4. 性能基线

- 普通关卡（BML，1000 弹）：约 30 fps；每颗 CPU 13–18 µs
  （BML 2.5 + 运动 1.4 + 扫描/命中 4.3 + 绘制 10.4）。
- 元素场景：16×16 → 950 颗 @ 60 fps；14×14 → 1100 颗 @ 60 fps；
  2000 颗时 16×16 43 fps、14×14 47 fps；边际 6.0 / 4.3 µs/颗。
- 引擎固定段约 11–12 ms（背景 4.9 ms、弹幕 ~0.4 ms、其余为同步/HUD/扫描）。
- 结论：普通关卡的瓶颈是 CPU 逐弹提交；元素场景在 950–1100 颗时已贴 60 fps，
  再往上受 CPU 提交限制（4096 颗时 16–20 fps，与尺寸几乎无关）。

## 5. 风险与未知

1. **IP 重新生成**：`ip/soc` 是 Efinity IP Manager 生成的网表；改 `settings.json`
   后必须重新 GenerateIP（`scripts/generate_rr_soc.py` 里有可复用的 IPM 调用，
   但它是硬编码 FPU=1 的隔离候选，需要改造成主 SoC 的 FPU=0 版本）。
2. **ABI/工具链**：`FPU=0` 后 `build_firmware.py` 自动切 `rv32im/ilp32`；
   需确认所有库、启动代码、`__floatunsisf` 等软浮点符号可链接。
3. **软浮点性能**：Boss/自机/Shot 的每帧浮点若用软浮点，需实测是否 <1 ms；
   若超，M4 再定点化这些每帧路径。
4. **`rr_fastmath`**：去 D 后 double 开方/除法的软件实现可能让爆炸帧更慢；
   必须先用整数实现或加速器替代，否则 M4 的帧率回退。
5. **BML 梯度**：Q16.112 的 128 位乘法/除法在 RV32 上要软件实现；
   需确认每次调用的频率（每段设置一次，`lin_get` 每帧）和开销。
6. **60 fps 口径**：现有数据是 59 fps 台阶；验收时按墙钟和 p99 分开报，
   不把 59 当 60。

## 6. M1 的具体做法（下一步）

1. 在 `gen_foe_soa.py` 增加 `sp_make_words_fx(wx, wy, sc_fix, inv_fix, ...)`：
   - 屏幕映射用 Q32 常数 + 64 位乘 + 移位 + 远离零取整；
   - `sc/inv` 由调用方预计算。
2. `elem_draw` 每帧用现有浮点路径算 4 个 (type=0, col=0..3, size=0.4) 的
   `sc_fix/inv_fix`，然后逐元素调用 `sp_make_words_fx`。
3. 宿主单测：对 wx∈[-40960,40960]、wy∈[-61440,61440] 的网格和 4 个颜色，
   比较新旧 4 字输出，记录 ±1 像素差异的位置和数量。
4. 上板：元素场景 16×16/950 与 14×14/1100 墙钟帧率 + 抓帧逐像素 A/B。
5. 证据写入 `docs/plan-c/M1-fixedpoint.md`，更新 STATE。

## 7. 证据索引

- 资源：`outflow/riscv_hdmi.hier_util.rpt`（`system_fpu_logic` 行）
- 配置：`ip/soc/settings.json`
- 构建：`scripts/build_firmware.py`、`stream/scripts/build_firmware_soa.py`
- 性能：`docs/perf-element-20261021.md`、`docs/bench-main-20261021.md`
- 代码：`stream/scripts/gen_foe_soa.py`（`sp_make_words`）、
  `game_center/firmware/rrootage/rr_fastmath.h`、`bml_vm.c`、`draw2_sim.c`
