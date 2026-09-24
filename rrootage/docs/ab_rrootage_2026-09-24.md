# rRootage 公平 A/B：合并版 vs 我的版本（2026-09-24）

**前提工程**（先量、再改）：`tools/ab_rrootage.py` —— 一条命令测一版，再 `--compare` 出对照表。
两版的 profiler 分节名是同名的（他移植了我的 profiler），所以 `bg/boss/laser/frag/ship/bullet/hud`
**可以逐项直接对比**，这是这次能做公平对拍的关键。

```bash
python tools/ab_rrootage.py --which A --seconds 120     # 我的版本
python tools/ab_rrootage.py --which B --seconds 120     # 合并版
python tools/ab_rrootage.py --compare
```

- A = 我的版本：`blit_dma_v2` 引擎，帧缓冲 **640×480 原生**，OCR 4 KiB / I$ 32 KiB / D$ 16 KiB
- B = 合并版：同伴引擎，帧缓冲 **640×360 内部 2× 放大**，游戏按 **3/4 缩放**（480×360），
  OCR 32 KiB / I$ 16 KiB / D$ 4 KiB
- 同关（stage 0 NORMAL）、同输入、同时长（120 秒，35 秒结果一致）

## 结果（中位 µs，120 秒稳定态）

| 分节 | A 我的 | B 合并 | B/A |
|---|---:|---:|---:|
| bg | 100 | 198 | **1.98×** |
| **boss** | **2760** | **7183** | **2.60×** |
| bullet | 1247 | 1273 | 1.02× |
| hud | 2280 | 1909 | 0.84× |
| laser / frag / ship | ≈0 | ≈0–3 | — |
| **fps 中位** | **59** | **59** | 打平 |

帧级（口径不同，仅参考）：A `upd 2170 / build 6912 / sub 8114`；
B `logic 914 / render 16275 / engine 7729 / ringwait 3903 / total 16910`。

## 怎么读这张表

1. **在最容易的关卡上两版都满速（59 = 60.00 被整数除法截断）**，所以"感觉变慢"在这个场景看不出来。
2. **但 B 的 CPU 分节成本高得多，而且它是用"少画 44% 像素"换来的满速**：
   - B 的游戏场地 480×360 = 172,800 px，A 是 640×480 = 307,200 px（**B 只有 0.56 倍**）
   - 在像素少 44% 的前提下，B 的 `boss` 分节还是 A 的 2.6 倍
   - **折算到单位像素：B 的 boss 成本约是 A 的 4.6 倍**
3. 结论：**B 的余量是靠缩小画面借来的**；一旦到了重场景（boss 弹幕爆炸、密集关卡），
   这个 2.6 倍的差距会直接把帧预算吃穿 —— 这与"boss 爆炸时很卡"的现象一致。
4. `hud` 是 B 唯一更快的一项（0.84×，他做了 HUD 直绘）。
5. `bullet` 在 120 秒窗口下打平（1.02×），说明弹幕路径两版相当；**问题集中在 boss 几何路径和背景提交**。

## 根因假设（下一步验证）

同一份游戏逻辑、同一个 profiler、同一个 100 MHz 时钟，**B 的 `boss` 分节却是 2.6 倍** ——
差别只可能在**取指/取数的停顿**上。最可能的是 **B 的 CPU cache 只有我的一半到四分之一**：

| | A 我的 | B 合并 |
|---|---|---|
| I-cache | **32 KiB** | 16 KiB |
| D-cache | **16 KiB** | 4 KiB |
| OCR | 4 KiB | 32 KiB |

- boss 绘制走的是"几何镜像数组 + 线段/三角形发射器"这条 CPU 热点路径，
  `emit_seg_i` 一条就 253 条指令；**4 KiB 的 D-cache 装不下几何镜像**，几乎每次访问都去 DDR。
- 他自己的结论"**增大 CPU cache 无效**"是从 **Kit 游戏**测出来的（Kit 的热代码在 OCR 里跑，
  取指不是瓶颈）。**对 rRootage 恰好相反** —— 这正是"OCR 换 cache"那个取舍的代价。
- 背景 `bg` 也是 2× （100 → 198 µs）：BGP1 与 BG3 的提交路径成本不同。

**可验证的两种改法**（都不动游戏逻辑）：

1. **零 BRAM 成本**：把 rRootage 的 boss 绘制/发射器函数标成热代码，进 OCR 的 hot 段
   （他的 `link.ld` 已有这套机制：`*hw.o(.text .text.*)`、`render.o(.text.transformed …)`）。
   代价：hot 段空间紧（他文档记 936 B 余量），要腾。
2. **重生成 SoC 放大 cache**：I$ 16→32 KiB、D$ 4→16 KiB 需要额外约 28 KiB 片上 RAM，
   而他现在 **230/256 BRAM 只剩 26 块** —— 得先腾出 BRAM。这一步做完要重跑五款游戏回归。

## 这次对拍的已知边界（诚实标注）

- A 的构建带我的诊断补丁（异步日志已改回，公平；但另有 demo 分段标记和 ring_wait 兜底）。
- B 是我**从源码现编的**（本机没有他编好的合并版位流）：素材用系统 python + PIL 重新生成，
  解压后的内容一致，但压缩字节与他的提交版不同（`git status` 可见），**不影响工作负载**。
- **只测了 stage 0 NORMAL**。重场景（密集关卡 / boss 爆炸）还没测，原因是：
  - 我这版的遥测**只在游戏内打印**，标题页（=选关页）静默，所以"导航到关卡 N"无法在
    日志里确认是否生效（实测导航没生效，仍停在 stage 0）；
  - 我这版有 `k` = 立刻打爆 boss 的压测键，他的版本没有对应的键。
  - 补齐办法：① 让我这版在标题页也打一行当前选中关卡，导航即可确认；
    ② 或给他那版加一个"打爆 boss"的调试键，两边就能做爆炸帧对拍。

## 本次产物（身份）

```
tools/ab_rrootage.py                      A/B 工具（两个解析器都已在真实日志上验证）
firmware/build/ab_stage0.bin   471076 B   A 版应用（stage 0 NORMAL，异步日志）
tmp/merged_review/outflow/riscv_hdmi.bit  2915424 B  B 版位流（本机现编）
tmp/merged_review/firmware/build/blit.bin 4871340 B  B 版固件（本机现编）
logs/ab_rrootage/{A,B}.json + *.uart.log + compare_120s.txt
```
