# -*- coding: utf-8 -*-
"""第十二轮文档更新：README 加一节 + AGENTS.md 顶部记忆更新。"""
import io

CRL = chr(13) + chr(10)

# ---------------- README ----------------
p = 'README.md'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'

anchor = "## 剩余工作（精确交接）"
section = """### 第十二轮：背景细线闪烁根因 / 碎片卡顿 / boss 颜色 / 最炫关卡标记

**① 背景网格细线"滚动时抖"的根因：1 texel 宽的线在 1.086 像素/texel 的采样下宽度在 1↔2 像素间跳**
BG3 原来的线判定是 `u[21:16]==0`（texel 下标 mod 64 == 0），也就是**正好 1 个 texel 宽**；
而这一层的映射是 64 texel = 一个 3 世界单位的格子 ≈ 69.6 像素 ⇒ **1 texel ≈ 1.086 像素**。
采样是最近邻、按像素中心取一次：亚像素相位每帧漂移时，同一条线有时盖住 1 个像素、有时盖住 2 个
→ 宽度/亮度来回跳 = 肉眼看到的"细线抖"。原版是 GL **几何线**（光栅化恒为 1 像素），没有这个现象。

修法（RTL + 软件，协议不变）：判定改成"**像素中心到网格线的距离 < 半个像素**"——
`(u mod 64texel) < u_half || (u mod 64texel) >= 2^22 - u_half`，v 同理（周期 32 texel = 2^21）。
阈值 `u_half = 0.5·|∇u| = 0.5·kx/s_ ≈ 0.46 texel`（`v_half ≈ 0.345`），**与平面旋转无关**所以是常数；
软件把它放在 op8 描述符的 **word10/word13**（仿射路径不用的两个字，因此描述符格式/校验都不用改），
`blit_dma_v2.v` 把它们接到 `bg3_engine` 的新端口 `u_half/v_half`。
效果：每条线**恒为 1 像素宽**、位置取最近的像素、按整像素步进 —— 与原版观感一致（网格线平均亮度会略降 ~8%，
因为原来平均是 1.086 像素宽）。

**② boss 被打爆那一帧的 150 ms 卡顿：碎片生成走了 double 软浮点 + 128 位长除**
板上 5 分钟日志分解出：`upd 84 ms`（boss 段）+ `build 66 ms`（frag 段）。
代码里 `boss_sim.c` 的 DESTROIED 分支 `for (j=0;j<16;j++) addBossTreeFrag(t)`，每条边走
`frag_add_line_ofs` → 2 次 `bml_f_div`（逐位长除，RV32 上约 1800 周期）+ `QF((double)v/10000)`
（RV32 无硬件双精度 → 每次约 2k 周期的软浮点库调用）+ double 除法。一帧里几千次 → 84 ms。
修法（纯软件，几何不变）：
- `QF((double)v/FIELD_SCREEN_RATIO)` → `qf_ratio(v)`（整数：`q*2^48 + r*2^48/10^4`，向零截断）；
- `bml_f_mul(ox, sctbl<<48)` → 直接 `ox*sctbl`（恒等，因为 `sctbl<<48` 是整数）；
- `bml_f_div(t, QF(256.0))` → `fix_div256(t)`（半进位右移 8，与 bml_f_div 同式）；
- `QF((double)get_distance_float/2.0)` → `(fix_t)dist_oct<<47`。
逐位对拍（`tools/test_frag_int.py`）：**速度/宽度数值 0 处不一致**；位置最大偏差 1 个 2^-48 单位
（=3.6e-15 世界单位，约 1e-13 像素），极端范围 ≤1.1e-13。视觉无差别，但**涉及碎片的帧 hash 会变**
（碎屑是随机的，重放审计需重新取基线）。

**③ boss 翼板颜色写错**：原版 `drawBossWing` 用 `boss.r/g/b`（受击时 `shape.r/2, 255, shape.b/2`
整只 boss 闪绿），我们写死 `240,240,120` —— 骨架线恰好等于常量所以看不出，翼板不跟着闪。已改为 `boss.r/g/b`。
boss 的**对称性**另行核对：`setBatteryGroupPos`（左右 x 镜像）、`setBossTree`（`right->x=-left->x`）、
调用点（`for i+=2: setBossTree(&batteryGroup[i], &tree[i], &tree[i+1])`）与原版逐字一致，形状对称 ✓。

**④ 标题"最炫关卡"标记（每模式各标自己的）**：`tools/sweep_density.py` 逐关实测
40 关 × 4 模式的峰值在场弹数（PC 仿真，每关 300 帧），每模式取前三，标题里画成
**放大 1.7 倍 + 金色 `(250,205,60)`**：

| 模式 | 最炫前三关（0 基） | 峰值弹数 |
|---|---|---|
| NORMAL | 18 / 16 / 15 | 647 / 520 / 511 |
| PSY | 33 / 17 / 30 | 1017 / 815 / 566 |
| IKA | 26 / 33 / 35 | 654 / 619 / 549 |
| GW | 24 / 28 / 20 | 1020 / 1020 / 930 |

板端抓帧核对：三个金色方块各 289 像素（17×17）落在正确格子坐标上，非最炫关卡 0-11 个杂散像素 ✓。

**⑤ 构建侧的两处调整（装不下 + 优化级别）**：应用长到约 660 KB，链接区 0xA0000 装不下
（溢出 4.7 KB@-Os / 17.8 KB@-O2）→ `firmware/link_app.ld` 的区域扩到 **0xA4000**
（0xA1000..0xB0000 之间本来空着 61 KB，栈仍留 44 KB）；`firmware/build_game.sh` 默认改 **-Os**
（比 -O2 小 13 KB，且对 32 KB I-cache 更友好）。

**本轮未做（下一批）**：boss 绘制段 5.7 ms/帧的整数化 + 出屏剔除（`emit_line_c/emit_cell` 的浮点
bbox 与 LINE_SPLIT）、`desc_problem` 从生产路径摘掉、HUD 0.53 ms。提频上限实测 **111.6 MHz**
（新位流 setup slack +1.037 ns @100 MHz），要提频得先重跑时序与 DDR/HDMI 侧验证。

## 剩余工作（精确交接）"""

assert anchor in s
s = s.replace(anchor, section.replace('\n', CR), 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok README')

# ---------------- board/AGENTS.md ----------------
p = 'board/AGENTS.md'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'
anchor2 = "## 2026-09-15 最终交付（优先于下面历史记录）"
add = """## 2026-09-15 第十二轮（本次追加，优先于下面的 09-15 交付记录）

**状态**：位流 `board/outflow/riscv_hdmi.hex`（840874 行）+ 应用 `firmware/build/game.bin`
（513308 B，build 走 `firmware/build_game.sh`＝`tools/build_game.py --opt Os`）**已固化进 Flash**
（0x0 位流 / 0x380000 app，两条 `FLASH WRITE PASS`），冷启动/掉电回到的就是这一版。

**改动**
1. **BG3 线判定**：`bg3_engine.v` 新增端口 `u_half/v_half`（`blit_dma_v2.v` 接 `cfg_m00/cfg_m11`，
   即 op8 的 word10/word13；**op8 描述符格式与校验都没变**）。判定从 `u[21:16]==0`（1 texel 宽）
   改成"到线的距离 < 半个像素"，线恒为 1 像素宽、按整像素步进 —— 修掉背景细线滚动时的抖动。
   阈值语义：`u_half = 0.5·kx/s_` texel（Q16.16），`v_half = 0.5·ky/s_`；软件在
   `draw2_sim.c:d2_bg_plane_tile` 里按 tile 的 kx/ky/s_ 算好（`g_bg_uhalf/g_bg_vhalf`），
   `d2_bg3_submit` 写进 word10/13。**op8 的 word10/13 从此有语义，不要再当空闲字用。**
2. **碎片生成整数化**（`sim/frag_sim.c`）：`qf_ratio/fix_div256/dist_oct` 取代 double 与 128 位长除；
   boss 死亡帧的 84 ms 级卡顿来自这里（DESTROIED 的 16×addBossTreeFrag + 逐边 2 次长除 + 软双精度）。
   逐位对拍工具 `tools/test_frag_int.py`（速度/宽度完全一致；位置 ≤1 个 2^-48 单位）。
   **涉及碎片的帧 hash 与旧版不同，重放/审计要重取基线。**
3. **boss 翼板**用 `boss.r/g/b`（受击闪绿），不再写死 240,240,120。
4. **标题最炫关卡**：每模式前三关放大 1.7 倍 + 金色（表在 `sim/frame_sim.c:g_hot_stages`，
   密度实测工具 `tools/sweep_density.py`：NORMAL 18/16/15，PSY 33/17/30，IKA 26/33/35，GW 24/28/20）。
5. **构建**：`firmware/link_app.ld` 区域 0xA0000 → **0xA4000**（应用约 660 KB，栈仍留 44 KB）；
   `firmware/build_game.sh` 默认 **-Os**。

**验证**：ModelSim 套件未跑（BG3 判定改动不在现有 TB 的断言范围内，编译通过）；
板上 JTAG 实测 `uf 0`、无 engine error、59 fps、帧内 ~16.8 ms；标题金色标记按坐标核对通过。
**待用户肉眼确认**：背景细线是否还抖；爆炸帧的卡顿是否消失。
**已知未做**：boss 绘制段 5.7 ms/帧整数化、`desc_problem` 生产路径剥离、HUD 0.53 ms；
提频上限实测 111.6 MHz（setup slack +1.037 ns @100 MHz）。

## 2026-09-15 最终交付（优先于下面历史记录）"""
assert anchor2 in s
s = s.replace(anchor2, add.replace('\n', CR), 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok AGENTS.md')
