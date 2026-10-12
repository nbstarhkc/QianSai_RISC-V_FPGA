# 新对话提示词：让五款游戏全部吃到硬件加速增益

复制以下全文作为新对话首条消息：

---

任务：riscv_hdmi 工程（C:\Users\31212\Desktop\riscv_hdmi\riscv_hdmi，分支 arch/bullet-stream），
目标 = **让五款游戏（shmup/qb/ecs/rrootage/kit）全部吃到硬件加速增益**，不只 rRootage。

## 已完成基线（勿重做，已板上终验）

rRootage op9 环内喂弹（sprite_batch 硬件喂弹）已打通并验收：`scripts/rr_bench.py 15`
486 步 0 FAIL、bullet 段 w3=7.0ms（CPU 路径 24.4ms）、五款回归全 PASS、综合全 PASS。
当时修了 4 个 RTL 真 bug + 2 处固件计数源（FIFO 满死锁→子描述符 staging→核心旁路；
fe_kick 同拍丢弹→n_run 修复；busy 早退→busy|fe_kick；sb_stb 同拍吞 APB 写→pready 门；
completed 被子描述符放大 5 倍→回收改 f_got=B(0xb8)；帧栅栏改等队列排空 0x58）。
根因链与全部坑见 `HANDOFF.md` 2026-09-28 两段、`AGENTS.md` 当前有效结论。

## 硬件加速使用面（已盘点，实测）

| 加速 | shmup | ecs | qb | kit | rrootage |
|---|---|---|---|---|---|
| 引擎 DMA + WRP2 2px 写 + RDP2 + 行管线（blit() 统一注入 flags） | ✓ | ✓ | ✓ | ✓ | ✓ |
| op4 仿射 + 纹理 cache + dual_sample | ✗ | ✗ | ✓ | ✓ | ✓ |
| op9 sprite_batch 硬件喂弹（描述符数学下放，4 字/弹） | ✗ | ✗ | ✗ | ✗ | ✓ |
| QMTH Q16.48 公式 ALU | ✗ | ✗ | ✗ | ✗ | ✓ |

- shmup 精灵走 `blit(OP_COPY/OP_BLEND)`（game_center/firmware/game_shmup_branch.c 的
  sh_blit_sprite），ecs 同类；qb/kit 有仿射但无 sprite_batch 下放。
- **增益主菜 = op9/sprite_batch 喂弹通道**（rRootage 实测 bullet 段 3.5×）：把精灵/弹幕重的
  场景（shmup 弹幕、ecs 敌潮投射物、kit 384 敌人、qb 精灵）改走 cell 表 + 4 字/弹的
  op9 路径。参照接入面：`stream/scripts/gen_draw2_soa.py` 的 sp_draw_bullet/sp_frame_setup
  + `stream/scripts/gen_foe_soa.py` foe_draw_bullets 的 `g_sp_bullets` A/B 开关模式。
- QMTH 只对定点数学的游戏有意义（其余用 FPU/整型），优先级低。
- 另一条已实测的大刀（rRootage）：**foes[] 池访存**——mv 数学段每弹 ~230 拍而算术仅 20-40 拍，
  差值是 1024×224B 池 vs 4KB D-cache 的冷 miss；热字段拆密集数组（同 BmlImpl 热/冷手法）
  预期砍近半。五款的实体池同病，可一并做。

## 工程守则（违反会翻车，全部实测踩过）

- 改动只在 stream/（build_firmware_soa.py 对 firmware/hw.c 的既有补丁模式除外）；不 reset/push；
  玩法与像素语义不变。**一切结论要有测量支撑（板上计数器或逐拍仿真），别猜。**
- 构建：`python stream/scripts/build_firmware_soa.py`（产物 firmware/build/blit.bin）；
  RTL 综合 `cmd /c "set EFINITY_HOME=E:\Efinity&& stream\scripts\build_fpga_w2.cmd"`（~18 分钟）。
  **坑：综合脚本内部用 stock build_firmware.py 覆盖 blit.bin——综合后必须重跑
  build_firmware_soa.py 再上板。**改 C 要改 stream/scripts/gen_*_soa.py（生成物会被重生成）。
- 上板：`cmd //c "call E:\Efinity\bin\setup.bat && python scripts\run_on_board.py"`（刷 bit）
  → 同法 `python scripts\dev.py --no-build --boot --observe 6`（下载固件）→
  `python scripts/rr_bench.py 15 <name>` / `python scripts/test_all_games_board.py`。
  板子 fail() 后会卡死（引擎未排空则 dev.py 重载报 Blit engine did not drain），
  必须先 run_on_board 重刷 bit 再下固件。COM22 独占，用完释放。
- 仿真：最小台 `stream/tb/tb_fe_kick.sv`（sprite_batch 协议）、`tb_op9full.sv`（满 FIFO 死锁）、
  `tb_apbbatch.sv`（APB 喂弹批）、`tb_op9.sv`（链路）；金标 `tb_sbq.sv`（逐位对拍，一轮数小时，
  超时保护已放宽——大图元批合法慢速 ~145µs/颗不是卡死）。tb 的 AXI 写模型 B 必须跟 WLAST
  （按拍数推断会与宽度桥互等死锁）。
- python 打补丁用 Write/Edit 工具，别用 heredoc 嵌套转义。

## 测量面（现成，改动后直接读数验证）

- 引擎 14 事件 [RREV]（stream/firmware/rr_perf.c）+ `stream/scripts/rrev_analyze.py <uart.log>`。
- foe 内部：RRBN 的 `bml_us/mv_us` + RRP2 的 `vm .../mv_math/mv_rest`（`build_firmware_soa.py
  --rr-prof` 仪表构建）。
- 引擎归因现状（bullet 窗口）：DDR 读 40%/仿射采样 35%/写 25%；每弹引擎仅 ~350-390 拍。

## 本任务建议顺序

1. 选一款精灵最重的游戏（建议 shmup：弹幕 + 精灵全走基础 COPY）做 sprite_batch/op9 接入
   （cell 表初始化 + 每弹 4 字 + g_sp_bullets 式 A/B），像素语义对拍后上板量 bullet 段。
2. 成功后推广到 ecs/kit/qb 的精灵热点。
3. 可选并行刀：实体池热字段拆分（foes[] 访存）——五款通用。
4. 每步都用既有测量面读数，验收 = 各游戏该段耗时显著下降 + 五款回归 PASS。

---
