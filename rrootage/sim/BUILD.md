# sim/ 构建与运行（阶段② PC 端逻辑仿真器）

工具链：`C:/Users/Eren_change/Downloads/MinGW/bin/{gcc,g++}.exe`（GCC 13.2, x86_64-w64-mingw32）

## 1. 编译 barrage（XML → 二进制 token 流）
```
python tools/bmlc.py                 # 全部 6 个模式（68 个 XML）→ sim/barrage/<mode>/<name>.bml
python tools/bmlc.py --dump-all      # 只打印解析后的树（与参考实现对拍用）
```
表数据来自 `tools/gen_bml_tables.py`（从 tmp/bulletml_ref/calc.cpp 提取 Bison 表，生成
`tools/bml_tables.py`）。重跑：`python tools/gen_bml_tables.py`

## 2. 参考实现（原版 double 语义；对拍基准）
```
cd sim/ref
g++ -std=c++14 -O1 -w -I. -include cstring -include cstdio -include cstdlib \
    -o ref_driver.exe ref_driver.cpp bulletml/*.cpp bulletml/tinyxml/*.cpp
```
源码 = BulletHaven 所带的 bulletml C++ 实现（`sim/ref/bulletml/`，见其 README 溯源），
`boost/smart_ptr.hpp` 是把 boost::shared_ptr 映射到 std::shared_ptr 的最小 shim。

## 3. 定点实现
```
cd sim
gcc -std=gnu99 -O1 -w -I. -o fix_driver.exe fix_driver.c foe_sim.c bml_vm.c -lm
```

## 4. 逐帧对拍
```
python tools/bml_diff.py                 # 默认 frames=300 rank=0.5
python tools/bml_diff.py --rank 0.25     # rank 会影响 sequence 累加的边界命中率
```
口径：同一 XML / 参数 / rand 序列下逐帧逐子弹比对 (x,y,d,spd,cnt,shapeType)。

## 5. boss 弹幕场景（②b-3c）
```
cd sim
gcc -std=gnu99 -O1 -w -I. -o boss_sim.exe boss_sim.c foe_sim.c frag_sim.c player_sim.c shot_sim.c bml_vm.c blit2_sim.c draw2_sim.c letter_sim.c -lm
./boss_sim.exe <barrage_root> <round> <rank> <frames> [seed] [kill_at] > scene.txt
#   round 1..4（越大电池组越多）；seed 决定 boss 布局
#   kill_at：指定帧把 boss 切到 DESTROIED（测碎裂/衰减动画）
BOSS_DEBUG=1 FOE_TRACE=1 打开调试输出（stderr）
```
输出行格式见 `boss_sim.c` 文件头（H/C/E/N/W/K/T/B/Z/Y）。

## 6. 场景 → PNG
```
python tools/render_sim.py <scene.txt> <out_prefix> --frames 100,150,299
```
会画背景网格 + boss 线框/翼板 + 四色子弹（用 art2/atlas.bin 的 cell）。
刻意不含自机/激光/碎片/UI —— 那是下一步。

## 7. 目录里的可执行文件
| 文件 | 用途 |
|---|---|
| `fix_driver.exe`  | 单 battery 弹幕，与参考实现对拍（`tools/bml_diff.py`）|
| `ref/ref_driver.exe` | 参考实现（原版 BulletML C++ + double），对拍基准 |
| `boss_sim.exe`    | 完整 boss 场景（电池组/换弹幕/状态机/limiter）|

## 8. 游戏壳（④：TITLE → IN_GAME → STAGE_CLEAR/GAMEOVER → TITLE）
```
cd sim
gcc -std=gnu99 -O1 -w -I. -o shell_sim.exe shell_sim.c foe_sim.c frag_sim.c player_sim.c shot_sim.c bml_vm.c blit2_sim.c draw2_sim.c letter_sim.c -lm
./shell_sim.exe <barrage_root> <frames> [start_stage] [mode] [select] > shell.txt
#   start_stage 0..39（40 关，每 4 关一档 rank）；mode 0=NORMAL 1=PSY 2=IKA 3=GW
#   select = 标题菜单里高亮的格（-4..-1 模式 / 0..39 关卡 / 40 QUIT）
python tools/render_sim.py shell.txt art2/shell --frames 30,120,1700
```
`shell_sim.c` 用 `#define BOSS_SIM_NO_MAIN` 把 `boss_sim.c` 当库 include，共用整套战斗逻辑。

## 9. 阶段③b 对比
```
python tools/compare_sim.py art2/sim_v4_0199.png art2/orig_1.png art2/cmp
# 产出 <prefix>_side.png（左右并排）/ <prefix>_overlay.png（半透明叠加）
# 并打印统计：总亮 / 非背景占比 / 弹色像素 / 青色（激光）/ 亮线（骨架）/ 分区亮度
```
口径：原版截图是玩家实时游玩的一帧，**不能逐像素 diff**；比的是统计特征与构图对齐。

## 10. 板子环境（引擎路径）：游戏 → draw2 → blit_dma_v2 模型 → framebuffer
```
gcc -std=gnu99 -O1 -w -I. -o frame_sim.exe frame_sim.c foe_sim.c frag_sim.c \
    player_sim.c shot_sim.c bml_vm.c blit2_sim.c draw2_sim.c letter_sim.c -lm
./frame_sim.exe sim/barrage 260 3 0 --ppm-dir /tmp/ef --stride 130
```
- `sim/blit2_sim.{h,c}`  pixel_operator_v2 + blit_dma_v2 的功能模型：6 种 op 的算术
  （含 16 位回绕、div255 位移实现）、op7 affine 的整数步进（与 tb_blit_dma_v2 的
  aff_check 同式）、描述符队列、DDR 布局（FB0=0x100000 / FB1=0x230000，stride 2560）、
  以及自检 `blit2_selftest()`（把 TB 的 T4/T5/T6/T7 在模型上重跑，当前 PASS）。
- `sim/draw2_sim.{h,c}`  把 screen.c/background.c 的绘制函数落到引擎命令（op7 贴 atlas cell、
  op5 add、op1 solid）。**游戏逻辑一行未改**，只换渲染后端。超过 affine 源上限（64x64/4096px）
  的 cell 在载入时自动降采样（当前只有 star_big/title）。
- `sim/frame_sim.c`  整帧路径 + 每帧命令/包围盒/周期预算报告。

### 预算实测（stage 0 / 260 帧）
平均 **199 条命令/帧**（峰值 300）、描述符峰值 **23.4 KiB/帧**、
包围盒 **2.84M 像素/帧** → est **3.3M cycles/帧**（100 MHz 下 16.6 ms = 1.66M）。
**瓶颈是背景网格**：3 层 × 24 条**斜**线（绕 Z ±32°），斜线包围盒 ≈ 570×119，
72 条合计 ≈ 2.4M 像素 —— 占预算的 ~73%。affine 只能贴图，斜线按包围盒付费。
引擎侧的三条出路（都不动游戏逻辑）：背景改成轴对齐网格线（1×N 的 rect，便宜约 100 倍）、
给引擎加"线段原语"、或把每层网格预烘成 ≤64×64 的 tile 用 rect 平铺。

### 试过的"不改 RTL"的快通道：只省 1%（负面结果，记下来）
`d2_bg_line_axis()`：轴对齐的线段走 rect（op5 ADD + 预烘的 1xh / wx1 cell），斜线仍走 affine。
实测 bbox 2.84M → 2.78M（**只省 1%**）。原因：3 层背景里只有 `d1=0` 那层是轴对齐的，
而贵的是另外两层 —— **绕 Z ±32° 的斜线**（48 条，每条包围盒 ≈570×119）。
结论：背景的这笔开销**绕不过引擎改动**，要么给引擎加"线段原语"（按 Bresenham 走线，
成本 ∝ 线长而不是 ∝ 包围盒面积），要么把每层网格换成能平铺/可 wrap 的表示。
渲染组织层面（命令怎么发）解决不了它。

## 11. 上板：v2 引擎的 ModelSim 自检 + 板端 app
```
# v2 RTL 自检（上电 / ID / rect / affine / 描述符队列 / AW-B 握手计数）
cd board && bash tests/run_blit_v2_sim.sh            # 输出在 tests/blit2_v2.log
# 板端 app（smoke 自检 / 阶梯探针）
powershell -NoProfile -ExecutionPolicy Bypass -File firmware/build_smoke.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File firmware/build_smoke.ps1 -Main queue_probe.c -Out probe
# 位流（只跑综合，不动 bootloader 的 RAM 初始化）
cd board && cmd //d //c compile_bit.cmd
# 上板：JTAG 编程 + 下发 app + 实时抓串口
python tools/deploy_app.py firmware/build/smoke.bin
```
- `board/tests/tb_blit_dma_v2.sv` 的从机模型刻意做成 **2 深 AW FIFO + 1 深 AR 队列**，
  并检查 **AW 握手次数 == B 响应次数** —— 1 深模型会掩盖"AWVALID 越过握手"这类真 bug
  （板上表现为写通道被幽灵突发占死、CPU 连取指都停）。
- `firmware/queue_probe.c` 是上板专用阶梯探针：每做一步引擎操作就测一次 DDR 读/写，
  用"谁没打出来"定位挂点。没它就只能靠猜。
- 串口读线程必须自愈（pyserial 在 Windows 上偶发 ctypes 异常），
  否则会把"读线程死了"误判成"板子挂了" —— `tools/deploy_app.py` 已处理。

## 12. 游戏本体上板（板端 app = PC 仿真的游戏逻辑 + 真引擎）
```
bash firmware/build_game.sh                     # 烘焙素材 + 编 RISC-V app（默认 normal/stage3/mode0）
bash firmware/build_game.sh normal,simple 3 0   # 可选：多带一个模式的弹幕
python tools/deploy_app.py firmware/build/game.bin            # JTAG 编程 + 下发 + 抓串口
python board/tools/make_flash_app.py firmware/build/game.bin board/tmp/qb_game.bin
cd board && python flash_tool.py write 0x380000 tmp/qb_game.bin   # 固化到 Flash（上电即游戏）
python tools/boot_trace.py board/outflow/riscv_hdmi.bit 25 --no-spam   # 冷启动验证
```
- 板端编译要点：`-include firmware/rr_board.h` 先占 `BLIT2_SIM_H` guard，于是 sim 里的
  `#include "blit2_sim.h"` 变空操作 —— 游戏侧代码一行不改，接到真寄存器/真队列/真 DDR。
- `start_app.S` 要**单独汇编**（`-include` 的 C 头不能喂给汇编器）。
- `-lc -lm -lgcc`：libgcc 提供软浮点（RV32IM 无 FPU），libm 提供 sqrtf/cosf；
  newlib 的 syscall 由 `firmware/nosys_stubs.c` 兜（printf 走串口）。

## 13. 第二轮上板（wrap 只写 + HUD 点阵字 + IKA/GW 自机弹）

- **`cfg_flags[1]` = 只写 affine 源**：源按 KEY 处理（tile 底色 = cfg_key 的纹素不写），
  且**跳过每 32 像素块的 dst 读突发**。背景三层网格 = 3 条 `op7` 命令
  （`sw=64/sh=32` 平铺 + `flags=3`），底色与清屏色相同 → 三层互不覆盖。
- **RTL bug（只在板端暴露）**：`cfg_sw[5:0]`/`cfg_sh[5:0]` 装不下 64 —— `64[5:0]==0`
  让 `sw_pow2=0`（`dims_aff_ok` 失败 → 每帧 `error 1`），且平铺行距塌成 0（每行都取第 0 行）。
  已改 7 位 `sw_m`/`sh_m`；`rtl/blit_dma_v2.v` 与 `board/rtl/blit_dma_v2.v` 同步。
- **TB**（`board/tests/run_blit_v2_sim.sh`）：新增 `affine wrap+keyed write-only`
  （同形状 blend 12 次 AR vs key 4 次 → 证明不读 dst）与 `affine wrap64`
  （sw=64/sh=32，`dst(5,3)` 必须取 `tile(5,3)`；回退修复会 FAIL）。注意 TB 的
  `do_cmd_f` 现在**先写 flags 再发命令**（原来写在后面，等于上一轮的 flags 生效）。
- **HUD 点阵字**：`sim/letter_sim.c` + `letterdata_sim.h`（字形=实心小方块 → `d2_box`）。
  板端 `drawBossState`：计时器 + 血条上的护盾/换弹幕护盾数字。
- **IKA/GW 自机弹**：`sim/shot_sim.c`（`shot.c` 的移植）+ `d2_shot`（图集 `shot_c0..c2`）；
  foe 侧补 IKA 弹色收敛（`fe->color--` 后 `&=1`）与电池翻色；触发经可选回调 `g_foe_ship_hit`。
- 板端实测（真板 100 MHz）：开局 2.24M cycles（45 fps）、中期 ~4.8M（21 fps）、
  弹幕密集期中位 7.8M（13 fps）。清屏+三层背景 = 1.23M px ≈ 2.2M cycles（≈1.8 cycle/px）。
