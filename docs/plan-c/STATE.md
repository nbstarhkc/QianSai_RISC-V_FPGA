# 方案 C 状态板

更新：2026-10-22 00:25（当前会话；下一轮定时任务从本文件续跑）
阶段：M2 — 普通关卡绘制/几何（进行中）
下一动作：`d2_shape`/`emit_cell` 与线段/三角形路径定点化；`rr_fastmath.h` 的
`d2_sqrt_d`/`d2_div_d` 换整数实现，并测爆炸帧；宿主 A/B 后构建。

## 已完成

- M0 基线：`docs/plan-c/M0-baseline.md`（浮点站点、资源、构建链、风险）。
- M1 元素场景热绘制：`docs/plan-c/M1-fixedpoint.md`
  - `sp_scale_fix` + `sp_make_words_fx`，元素 `Elem` 存 `sc_fix/inv_fix`；
  - 宿主 A/B：网格/边界 0 差，随机 400 万点 42 个 ±1（0.0013%），无 >1；
  - 固件 4,963,956 B 烧写回读一致。
- M2 第一片：普通关卡绘制走 `sp_make_words_c`（64 槽 sc/inv 缓存，未命中才
  用原浮点表达式计算），元素与普通两条路径都不再每颗做浮点除法。
  - 清掉元素场景已取代的 3 条定制 BML（t0/t2/t4）与 boss 的强制 program
    覆盖；弹幕 blob 回到 68 条原始程序；释放约 0.5 KB 代码/资产余量。
  - 固件 4,964,108 B，sha256
    `85c1ee91c8fcd69735c217ca743b1c18aa30fcc344e423925e7048e8d9eafd9c`，
    烧写回读一致（`logs/flash_20261022_001611`）。

## 待用户验证

- **UART 输入在 flash 后无响应**（COM11/COM12 发键无效；板子停在大厅
  `GC hub idle`）。需要重插 USB 或冷启动；之后：
  - 元素场景：`auto_bench.py COM11` 跑 16/14 尺寸，确认 950/1100 仍 60 fps；
  - 普通关卡：进 rRootage 正常关卡，确认画面一致、帧率不降；
  - 冷启动后的功能只有用户能做。

## 已知约束/风险

- app 的 5 MB DDR 窗口只剩约 1 KB 级余量；M3 的 BML 定点化必须控制代码体积，
  或继续清理死代码/资产。
- `rr_fastmath.h` 现在依赖 D 扩展做 double 开方/除法（爆炸线段）；去 D 前
  必须换整数或专用加速器，否则爆炸帧会明显变慢。
- BML 的 `lin_grad`/`lin_get` 仍用 double 承载 Q16.112；M3 需 128 位整数
  逐位对拍（`rr_wide.h` 已有 `rr_u128_mul`/`rr_u128_div64`/`rr_grad_q112`
  的整数基础）。
- `ELEM_MAX` 已从 4096 收到 2048（标定上限 2000）。

## 证据

- `docs/plan-c/M0-baseline.md`、`M1-fixedpoint.md`
- `scripts/perf/check_sp_fix.py`（宿主 A/B）
- `tmp/build_m1.log`、`tmp/build_m2c.log`、`tmp/flash_m1.log`、`tmp/flash_m2.log`
- 基线性能：`docs/perf-element-20261021.md`

## 备注

- 每轮先读 PLAN.md 的验收与约束；只做「下一动作」。
- 本地提交，禁止推远端。
- 改动前先留基线；不能自动验证的，写「待用户验证」并继续。
- 定时任务之间用 `.lock` 防并发：本轮结束时删除；崩溃留下的旧锁由 180 分钟规则接管。用户交互会话优先。
