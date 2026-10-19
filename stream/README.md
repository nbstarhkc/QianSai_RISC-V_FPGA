# stream — 全游戏中心最大性能重构（隔离树）

分支 `arch/bullet-stream`。**所有改动只在本目录**；主树 `rtl/`、
`firmware/`、`game_center/` 保持不动，玩法/效果金标准不变。

| 子目录 | 内容 |
| --- | --- |
| `include/` `src/` | 弹幕 SoA / dense live / motion / collide / DrawList / Emitter |
| `rtl/` | 硬件底层：`axi_bridge_w2` 引擎 64bit 双像素写、`pixel_pair` |
| `tb/` | 流水线/桥测试 |
| `tests/` | 宿主单测与 storm 基准 |
| `firmware/` | 接入游戏中心的适配层（进行中） |

## 硬件主攻（玩法/像素不变）

- **写通路 2px/clock**：原 32-bit `e_wdata` 是 p07 节拍源；`axi_bridge_w2`
  每拍可收 2 像素（`e_wstrb[7:4]==0` 兼容单像素），DDR 侧仍 128-bit 满宽。
- **`pixel_pair`**：even/odd 双 `pixel_operator` 并行，算子语义逐 bit 复用。

## 构建

```text
python3 scripts/build_host.py     # SoA 单测 + storm
# RTL（有 iverilog 时）：
iverilog -g2012 -I. -o build/tb_w2 tb/tb_bridge_w2.sv rtl/axi_bridge_w2.v rtl/efx_bram_sdp.v
```

## 约束

玩法、弹幕数量、特效、像素语义 **一律不变**；优化只允许布局/并行/吞吐。

## 与旧树分工

| | 旧 rrootage | stream |
| --- | --- | --- |
| 状态 | AoS `Foe` 224B | SoA 平行数组 |
| 遍历 | 1024 槽全扫 | `live_idx[0..n)` |
| 绘制 | float + get_deg 每帧 | s16.16 + 缓存 ang |
| BML | 每弹每步解释 | 仅 Emitter（IR 后） |
| 金标准 | `desc_hash=45eadcdb4d5e9db3` | 逐步对拍迁移 |

> **2026-10-19 金标准更新**：由 `desc_hash=81b3d2084fa82a52 ops=449453444` 改为 `desc_hash=45eadcdb4d5e9db3 ops=461995446`。差异来自 `c078729` 的输入路径改造（RT 开火、演示模式每步钉无敌/nowait），不是渲染回归 —— 在同一提交上把探针定义移回后，旧代码同样复现新哈希。

## maxarch（第一性原理最优架构）

见 `ARCHITECTURE.md`。核心：热弹体片上 SoA、BML 只在发射、HW 步进、IRQ 等待、读写 2px、批描述符。实现 `src/max_*.c` + `rtl/bullet_unit.v` + `include/max_csr.h`；`test_maxarch` PASS。

## P0–P2 落地（stream/）

| 刀口 | 产物 | 状态 |
| --- | --- | --- |
| dense live | `foe_sim_soa.c`（`gen_foe_soa.py`）| move/clear 只扫活弹 |
| 僵尸 BML | 同上 | 全 end 后不再进 VM |
| SoA 弹体 | `bullet_soa`/`motion`/`foe_soa` | 公式 parity PASS |
| 缓存 ang / 绘制 | `drawlist`/`draw_submit` | d2_shape 同表达式 |
| Cmd 池 | `rr_rt.c` `StCmdPool` | 按需 alloc/free |
| emit 矩阵缓存 | `rr_rt.c` `StEmitCache` | 同 ang+scale 命中 |
| 碰撞 AABB 先行 | `rr_rt.c` `st_ship_hit_aabb` | 8000 早退 |
| 实体 | `entity_soa` + hitset | Frag/Shot/Kit 位图 |
| 写通路 2px | `rtl/*_w2` | 综合 PASS + 板五款 |

测试：`test_soa` / `test_foe_parity` / `test_rr_rt` / `tb_blit_w2` / `tb_bridge_w2` 全 PASS；`desc_hash=45eadcdb4d5e9db3` 保持。

**硬件写通路（2px/clk）**
- [x] `blit_dma_w2` pair 步进 + `pixel_pair` + `axi_bridge_w2` 跨字 spill 冲刷
- [x] `blit_queue_w2` / 顶层 overlay / Efinity 工程
- [x] 综合 PASS；core +0.366 ns @100 MHz；RAM 238/256

**弹幕 SoA 全链（rRootage 热路径）**
- [x] `bullet_soa` dense live + 热平行数组
- [x] `motion` / `collide` / `drawlist`（缓存 ang，去掉每帧 get_deg+float 除）
- [x] `foe_soa` FoeHot ↔ SoA 桥（BML 冷态仍挂 Foe）
- [x] `draw_submit` → `d2_shape` **同表达式**（像素/命令流不变）
- [x] `test_foe_parity` 公式逐位 PASS
- [x] `entity_soa` Frag512 / Shot64 包；Kit 布局说明 `docs/entity_layouts.md`

**性能（host @986 弹）**
- motion **45.4 µs/步**（46 ns/体）；drawlist **3.3 µs/步**（3.3 ns/体）
- 旧路径手测量级：motion ~51–24 ms、draw ~25 ms/帧（板端 1024 弹）—— SoA 把扫描常数打下来

**金标 / 整机**
- [x] `desc_hash=45eadcdb4d5e9db3 ops=461995446` 保持
- [x] `tb_blit_w2` / `tb_bridge_w2` PASS
- [x] 板端五款可玩全 PASS（`logs/gc_controls_stream_w2`）
- [ ] 板端 `rr_peaks` p07 写节拍 A/B（写通路 2px 的实测兑现）

- [x] SoA / dense / motion / collide / drawlist / 单测
- [x] Emitter 骨架（way 发射，占位 IR）
- [x] `blit_dma_w2` pair 步进 +2（`pref_idx`/solid）
- [x] `blit_queue_w2` 64bit 端口 + `blit_dma_w2` 例化
- [x] `pixel_pair` out_last/out_write（pair tag `4'h8`）+ 桥 `p1_be`
- [x] `tb_blit_w2` fill/copy/blend/key 含奇数宽全 PASS
- [x] `tb_bridge_w2` PASS
- [x] host `test_soa` PASS；`test_rrootage` `desc_hash=45eadcdb4d5e9db3`
- [x] 顶层 overlay（`gen_top_w2.py` → `ddr3_example_top_w2.v`）+ Efinity 工程
- [x] 综合 map/pnr/pgm PASS；RAM 238/256、XLR 81.57%、DSP 61；core +0.366 ns @100 MHz
- [x] 桥 pair 跨字溢出冲刷（`w_spill_flush`）— 板上 `copy20u` 自检 0
- [x] 板端五款实机验收全 PASS（`logs/gc_controls_stream_w2`）
- [ ] 与旧 spawn/motion 数值对拍
- [ ] 真实 BulletML → IR
- [ ] 板端五款实机验收

## 整机可玩路径（stream）

```text
python stream/scripts/gen_top_w2.py      # 生成 64bit 顶层拷贝
python stream/scripts/gen_xml_w2.py      # 生成 stream/riscv_hdmi_w2.xml
stream\scripts\build_fpga_w2.cmd         # 综合 bit（独立 work_*_w2）
python stream/scripts/build_firmware_w2.py   # 固件（APB/像素与基线一致）
scripts/run_on_board.py                  # 先 bit
python scripts/dev.py --boot             # 再固件（JTAG 重配会清 DDR）
```

主树 `rtl/` `firmware/` `game_center/` 不改；金标准 `desc_hash=45eadcdb4d5e9db3`。


## op9 环内喂弹（2026-09-27，当前架构）

rRootage 弹幕绘制走硬件 sprite_batch：CPU 每弹只算参数并写 4 个字进 DDR 命令环，
4 颗组成一条 op=9 的 20 字描述符；环取指器照常流入 FIFO，队列在 Q_CONFIG 首字
识别 op=9 后转 Q_SPFEED 把 20 字直喂 sprite_batch（fe_we/fe_slot/fe_data +
fe_kick），等 sb 排空（Q_SPDRAIN）再弹下一条 —— 命令流保序，无逐弹 APB。

- 逐位一致：`tb_sbq` 对拍 sb→FIFO 描述符 vs C 参考式（emit_cell_ang + rr_submit
  映射 + blit_affine_scalars 字序），含裁剪窗口、边界 drop、APB 0x5c 交错、
  ring fetch 并发、op9 五类场景。
- 已修的坑（勿回退）：
  1. `fifo_wen = packing || (f_wr && !packing)` —— 加 sb_stb 时误删过，FIFO 写口
     被绑死 → 引擎弹 RAM 初值 op=0 → FAIL=0x201。
  2. 取指与 sb packing 共享 FIFO 写口：提交（submit/sb_submit）必须等
     `fetch_idle`（f_state==F_IDLE），否则环描述符被撕成两半（同 FAIL=0x201）。
  3. sprite_batch 的 mul16 必须真 64 位乘积 `((int64)x*y)>>16`；旧的
     `(x*(y>>>8))>>>8` 便宜式在 y 低 8 位非零时（sc/inv 低位任意）不等。
  4. 微码共享乘法器 `pr <= mo1*mo2` 必须放在 always 块**末尾**（块首会采样到
     上一拍旧操作数，整条流水错位）；操作数用阻塞赋值。
  5. `pr[31:0]` 部分选择丢 signed —— 跨位宽运算统一走 `wire signed [31:0] pr32`。
  6. div3 用魔数乘（走共享乘法器）：`q=(n*0x55555556)>>32，n<0 时 +1`；
     case 分支里各写一个 `/3` 会被综合成 6 个除法器（~4k LUT 不收敛）。
  7. sprite 槽位数组加 `(* syn_ramstyle="registers" *)`：BRAM 打包的写旁路
     共享读口会生成 60+ 级组合链拖垮全设计（cpd 13.4ns）。
  8. 固件等忙位：sprite_batch 0x08 的 `{done,busy,18'b0,n_spr}` 只有 26 位，
     busy 实际在 bit24 —— 已改 `{done,busy,24'b0,n_spr}`（done=bit31 busy=bit30）。
  9. `sp_init_cells()` 必须真正被调用（cell 表全 0 → src=0 → tex_source_ok
     失败 → error_code=1）。
- 固件：`sp_frame_setup()`（每帧 4 次 APB：fb/flags/cap/cli + 一次性 cell 表）、
  `sp_draw_bullet()`（算参数 + 4 环写）、`sp_flush()`（尾批提交）。
- A/B：诊断键 `k` 切 `g_sp_bullets`（1=硬件喂弹，0=CPU 环路径 d2_shape）。
- 板上实测（2026-09-27，bit+SOA 固件）：bench 15 无 FAIL、五款回归全 PASS；
  bullet≈24.4ms @1012 弹——**瓶颈已证实是引擎对小块仿射命令的固定开销**
  （engine≈12.4ms + 队列串行），CPU 侧准备已归零。下一刀在引擎侧
  （小命令开销/纹理缓存），不在喂弹路径。
