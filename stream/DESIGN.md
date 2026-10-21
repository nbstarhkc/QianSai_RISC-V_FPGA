# bullet-stream — rRootage 弹幕数据流重构

分支：`arch/bullet-stream`  
目录：`stream/`（与旧 `game_center/firmware/rrootage` 并行，单干，不污染主板路径）

## 为什么重构（架构结论）

旧路径在 **100 MHz 单核 + 4 KiB 1-way D$ + 共享 DDR** 上，把 1024×~224 B 的 AoS
`Foe` 当 CPU 工作集，每逻辑步扫一遍、每帧绘制再扫一遍，每颗弹还要：

- 解释器调用（含已 end 的僵尸 VM）
- `get_deg` 可变除 + 2× float 除 + 描述符/逆矩阵

这是 **O(弹数) × 高常数 × 缓存必败**，C 微优化到不了一个数量级。

## 目标形态

```text
电池/发射器 (BML/IR)  ──spawn──►  SoA 弹体流
                                      │
                         ┌────────────┼────────────┐
                         ▼            ▼            ▼
                    motion+collide  DrawList    recycle
                    (整数热循环)   (s16.16)    (dense free)
                         │            │
                         ▼            ▼
                      玩法状态      引擎命令
```

| 层 | 职责 | 数据 |
| --- | --- | --- |
| **Emitter** | BML/规则、开火、morph | 少量、低频 |
| **Body SoA** | 位置/速度/角/尺寸/cell | 1024×16–24 B 热数组 |
| **dense live** | 存活下标 | `int16 live[n]` |
| **DrawList** | 本帧精灵实例 | 连续、只读活弹 |
| **Submit** | 仿射/引擎 | 只吃 DrawList |

原则：

1. **状态上片上/顺序流**，DDR 只放帧缓冲与纹理（后续可把 Body 滚入 OCR）。
2. **BML 不再每弹每步解释**；子弹出生后是纯物理体 + 少量标量（速度曲线）。
3. **绘制不读 AoS**；整数 s16.16，无 `get_deg` 每帧重算。
4. **碰撞只测自机邻域**（SoA 线性筛 + 精确扫掠）。
5. 数值语义可对拍：同一 spawn 序列 → 同一 DrawList / 命令流哈希。

## 目录

```text
stream/
  include/   公共类型与 API
  src/       SoA / motion / collide / drawlist / emitter
  tests/     宿主单元与微基准
  scripts/   构建与 bench
  docs/      对拍与迁移记录
```

## 与旧树的关系

- 旧 `game_center/firmware/rrootage` **保留**，`desc_hash=45eadcdb4d5e9db3` 仍是玩法金标准（2026-10-19 新基线；旧 `81b3d2084fa82a52` 因 `c078729` 输入/演示模式改造失效）。
- 本树先做 **宿主可跑的 SoA 核 + 与旧运动/发射语义对拍**，再接到板端 HAL。
- 迁移策略：Body/DrawList 稳定后，旧 `Foe` 变成薄封装或直接删除。

## 性能判据（固定场景，键 y 同负载）

| 指标 | 旧路径（1024 弹） | 目标 |
| --- | ---: | ---: |
| foe move+collide | ~8–24 ms/步 | < 2 ms/步 |
| bullet draw | ~25 ms/帧 | < 6 ms/帧 |
| CPU 随弹数 | 近似线性 | 线性但常数 ≪，且 D$ 友好 |

## 风险

- 位级一致：整数管线必须自证与 `(float)x/10000` 同像素或单独金标。
- 玩法：Emitter IR 要覆盖 ref/repeat/$rand/morph，否则改弹幕。
- 资源：Body 若进 BRAM，需从 238/256 抠或缩纹理缓存。
