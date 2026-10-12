# maxarch — 第一性原理性能架构

不预设「某某方案没用」。只从负载与平台硬约束推最优解。

## 负载

| 每逻辑步 (60 Hz) | 量级 |
| --- | --- |
| 弹体积分/出界/慢速 | N ≤ 1024 |
| 自机碰撞 | N |
| 弹幕解释 (BML) | 仅**发射时刻**，不是每弹每步 |
| 绘制描述符 | N 条 affine |
| 引擎消费 | 写 2px/拍 + 读 2px/拍 |

## 平台硬约束（芯片事实）

- RV32IMFD 100 MHz；OCR 32K；**D$ 4K / 1-way**（容量墙）
- 共享 DDR：帧缓冲 + 纹理 + 游戏状态
- 有限 BRAM（~256 块）；已用约 238
- qmath 组合环勿再塞逻辑

## 架构原则

1. **热状态离开 DDR** — 弹体 SoA 进 BRAM/scratch，按顺序流，不赌 D$
2. **解释与物理分离** — BML/Emitter 只在 spawn；活弹是纯积分体
3. **硬件做 O(N) 整数循环** — CPU 发事件、收 DrawList，不做 1024 次循环体
4. **等待用中断** — 引擎满/环满时让出，不空转读状态寄存器
5. **总线一次算两像素** — 读/写皆 2px/拍
6. **描述符批量** — 同变换/同 cell 合并提交

## 框架

```text
          spawn/change (少)
  CPU  ─────────────────────►  BulletUnit (BRAM SoA)
   │  Emitter / BML IR             │ integrate + oob + slow
   │  custom: flush_line           │ collide AABB (自机一点)
   │  IRQ wait                     ▼
   │                         DrawList (s16.16, ang, cell)
   │                                 │ batch
   ▼                                 ▼
  submit ring (64) ──► blit 2px W/R ──► DDR FB
         ▲                    │
         └──── IRQ: B / slot ──┘
```

## 模块

| 模块 | 职责 | 实现 |
| --- | --- | --- |
| `max_soa` | BRAM 布局 SoA + dense live | `src/max_soa.c` |
| `max_step` | 整数积分/出界/慢速/AABB | `src/max_step.c` |
| `max_draw` | DrawList → 批 affine 参数 | `src/max_draw.c` |
| `max_emit` | Emitter 事件（非逐步 VM） | `src/max_emit.c` |
| `max_hal` | IRQ 等待环/引擎 | `src/max_hal.c` |
| `bullet_unit` | 片上 SoA 步进核（积分/oob/slow/AABB + done_irq） | `rtl/bullet_unit.v` + `tb_bullet_unit.sv` |
| `irq_ctrl` | bullet/engine/ring 三源 IRQ 聚合 | `rtl/irq_ctrl.v` |
| `flush_line` | D$ 行写回/无效 自定义指令契约 | `include/max_csr.h` |
| 2px 读 | 桥 R 口扩展（写侧已 2px） | `axi_bridge_w2` 注释契约 |

## 自定义指令（契约）

| insn | 语义 | 为何 |
| --- | --- | --- |
| `FLUSH_LINE rs1` | 写回并无效一条 D$ | 环发布不必整 cache |
| `DOT2X16 rd,rs1,rs2` | 两个 16×16→32 乘加 | 积分/仿射步进 |
| `DEG rs1,rs2 → rd` | getDeg 查表 | 绘制角，免可变除 |

与「实验性自定义指令」不同：这三条都打**已知热点操作**，不是泛化 ALU。

## 预期（结构推断，待同口径板测）

- SoA+BRAM：去掉 4K D$ 容量未命中 → move/draw 访存降一个量级
- BML 只在发射：N_active 的 VM 开销从每步 O(N) 变为 O(发射数)
- IRQ 等待：满载时去掉 `B(0x64)` 自旋
- 2px 读写：引擎拍数减半
- 批描述符：ring 发布次数下降

## 约束

玩法/像素/命令流语义不变；数值与旧 `desc_hash` 可对拍。
