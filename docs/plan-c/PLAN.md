# 方案 C 执行手册：去 F/D + 定点化 + 元素表前端加速器

最后更新：2026-10-21
状态板：[STATE.md](STATE.md)（每轮工作先读它，只做「下一步」，做完更新它）

## 1. 目标

1. SoC 从 RV32IMFD 收到 **RV32IM**（先 F-only 过渡），释放 `system_fpu_logic`
   约 **7,642 XLR / 3,491 LUT4 / 1,937 FF / 9 DSP**。
2. 用释放的资源和剩余余量做三件 CPU 正在代劳的事：
   - **元素表前端**：CPU 只写 16 B/精灵的紧凑表，硬件取指 + 展开 + 送 sprite_batch；
   - **硬件运动**：`x += vx`、`y += vy`、离屏回收入口在硬件里做；
   - **硬件发射 / 命中**：环形/螺旋/扇形/墙由参数生成；玩家/激光包围盒命中走事件 FIFO。
3. 普通关卡（BML）与简化场景（元素表）两条线都保持可玩：
   - 普通关卡目标：1000 颗 BML 弹 ≥ 38 fps（当前 ~30 fps）；
   - 简化场景目标：2000–3000 颗 @ 60 fps（当前 16×16 约 950 @ 60）。
4. 视觉不降级：定点化后逐像素 A/B 一致（允许 ±1 像素的舍入差，需逐项记录）。

## 2. 硬约束（不得违反）

- **不推远端**：所有提交只在本地；推远端必须用户另行明确授权。
- 提交身份：`troub1e1 <1824140840@qq.com>`。
- 不改 `riscv_hdmi` 工程；不改 rRootage 游戏逻辑（只改渲染/数据通路/定点实现）。
- 烧写必须逐字节回读比对；每个镜像 compile 前重跑 `build_boot`。
- 冷启动验证只有用户能做：涉及上电/复位后的功能，记录为「待用户冷启动」，不要自称已验证。
- 用户游戏时不要弹窗口。
- 回复用中文。

## 3. 验收口径

| 阶段 | 验收 |
|---|---|
| M1 | 元素场景 16×16/950 保持 60 fps；与浮点版同帧逐像素一致（±1 像素舍入） |
| M2 | 普通关卡同场景、同 seed、同帧数下画面一致；无 d2 回退异常 |
| M3 | 固定 seed 的 BML 关卡逐帧对比，弹道/形态一致；BML VM 无 float/double |
| M4 | 位流资源报告无 FPU；`-march=rv32im` 全量编译通过；普通关卡 fps 不低于基线 |
| M5 | 元素表前端 2000 颗 @ 60 fps；逐像素 A/B 一致；CPU 提交时间每颗 ≤ 1 µs |
| M6 | 硬件运动/发射/命中与软件对应物逐帧一致；命中事件不丢批 |
| M7 | 报告、曲线、演示脚本、决赛材料全部更新 |

所有 fps 结论必须墙钟实测，且「满池」和「稳态」分开报；A/B 开关必须先证明真的到了被测对象。

## 4. 工作循环（每轮定时任务执行）

1. 读 `STATE.md`，确认当前阶段和「下一步」。
2. 只做下一步的一个可验证切片；改动前先记录基线（命令、日志、sha256）。
3. 能自动验证的就自动验证：宿主机构建、ModelSim 逐位比对、串口遥测、flash 回读。
4. 需要冷启动/人工确认的，写进 STATE 的「待用户验证」并继续下一个独立步骤。
5. 更新 STATE（做了什么、证据、下一步），本地提交（用户身份）。
6. 全部里程碑 DONE 时：汇报并停止，不再开新工作。

## 5. 里程碑拆解

### M0 基线（当前）
- 浮点使用点全量清单（按调用频率排序）。
- 资源基线：FPU 逻辑、设计总量、BRAM/DSP。
- 性能基线：普通关卡 1000 弹、元素场景 950/1100、引擎分段。
- 构建/烧写链复核：`build_firmware_soa.py --init`、`flash_image.py`、`build_fpga_w2.cmd`。
- 证据落到 `docs/plan-c/M0-baseline.md`。

### M1 元素场景热绘制定点化
- `sp_make_words`：`sx = 320 + x*K` 改 Q16 整数；`sc = size/nominal` 与 `inv` 改为
  `(size_class, cell)` 预计算表；`ds` 里存 Q16 尺寸或尺寸档位。
- `sp_emit_words` 不变（描述符仍是 4 字）。
- 用「抓帧冻结」做逐像素 A/B；再上板跑 16×16/950 与 14×14/1100 的墙钟帧率。
- 证据：`docs/plan-c/M1-fixedpoint.md`。

### M2 普通关卡绘制/d2/boss
- `d2_shape` 及其几何（`d2_*`）定点化；Boss/Laser/Frag 的 float 字段逐个替换。
- 保留 `d2_*` 的契约（越界弹走 CPU 路径），只改数值表示。
- A/B：同一关卡、同 seed、同帧号抓帧逐像素比对。
- 证据：`docs/plan-c/M2-fixedpoint-d2.md`。

### M3 BML 梯度去浮点
- `bml_grad_t`（`double`）改 Q16.16/Q32.32；`bml_vm.c` 的算术逐条核对。
- 固定 seed + 固定帧数，对拍弹道哈希与逐帧画面。
- 证据：`docs/plan-c/M3-bml-fixed.md`。

### M4 SoC 去 F/D
- 先 F-only：保留单精度、去掉双精度，验证构建/ABI/性能。
- 再 RV32IM：改 `-march/-mabi`、BSP、启动代码、库；重编位流，核对资源报告。
- 回归：五游戏启动、普通关卡、元素场景；冷启动留给用户。
- 证据：`docs/plan-c/M4-soc-rv32im.md`。

### M5 元素表前端
- 新列表命令 `{base,count,stride,format}`；AXI 16 B/精灵取指，小 FIFO；
- 展开器：屏幕映射 + 缩放 + cell → 4 字描述符 → sprite_batch；
- 完成事件（不轮询）；CPU 每帧只写表。
- 先隔离自检，再游戏内替换；逐像素 A/B。
- 证据：`docs/plan-c/M5-frontend.md`。

### M6 硬件运动/发射/命中
- 运动：定点 `x+=vx`，离屏回收；
- 发射：环形/螺旋/扇形/墙参数化；
- 命中：玩家/激光包围盒，事件 FIFO。
- 证据：`docs/plan-c/M6-motion-emit-hit.md`。

### M7 收尾
- 普通关卡 + 简化场景两条演示线；报告/曲线/演示脚本；决赛材料。

## 6. 风险与退路

- **两周窗口**：M1–M3 是软件改动，风险低；M4 去 F/D 是分水岭；M5/M6 是新增 RTL，
  最可能延期。若 M5 在截止前未稳定，退回「M1–M4 已完成」的版本，前端作为下阶段。
- **视觉回归**：每个定点化步骤都必须有逐像素 A/B；不一致先回退再定位。
- **工具链**：RV32IM 需要确认 Efinity RISC-V 工具链的 multilib；若无，保留 F-only 作为交付版。
- **板子状态**：烧写/回读可自动；冷启动功能必须用户验证。

## 7. 关键文件

- 生成器：`stream/scripts/gen_foe_soa.py`（元素场景、热视图、绘制）
- 绘制：`game_center/firmware/rrootage/draw2_sim.c`、`foe_sim.c`、`boss_sim.c`
- BML：`game_center/firmware/rrootage/bml_vm.c`、`barrage_table.h`
- SoC：`stream/` 下的 SoC 配置与 `build_fpga_w2.cmd`
- 参考：`demo_runs/gpu_soc`（P1–P5b 前端）
- 脚本：`scripts/perf/*.py`、`stream/scripts/build_firmware_soa.py`、`scripts/flash_image.py`
