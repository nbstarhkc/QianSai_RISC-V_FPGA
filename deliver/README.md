# deliver/ —— 可直接上板的产物（rRootage 引擎版）

这一版是当前最新且已在板上验证过的：**位流 + 应用**成对，必须一起用（位流里多了 op8 的
`field_only`/`bleed` 语义、门铃提交队列、能力位 `0xa4=0xf`；老位流配新应用会出问题）。

| 文件 | 大小 | 用途 | 烧到 Flash 的地址 |
|---|---|---|---|
| `riscv_hdmi_engine.hex` | 2,529,315 B | 位流（Efinity 原生 hex）| `0x000000` |
| `riscv_hdmi_engine.bit` | 2,529,255 B | 同一个位流的二进制形式，走 JTAG 部署用 | （JTAG，不烧 Flash）|
| `game_flash.bin` | 515,588 B | 应用（`QBAP` 头 + 515,572 B app）| `0x380000` |

## 身份（校验用）

```
riscv_hdmi_engine.hex  sha256 eba7ab4a73914b1c9cb937138c326fb4687ab93250a5073f2984a7334f252a31
riscv_hdmi_engine.bit  sha256 a8886cfd7ce68243cab8021a89ca56a57fb1a4a3424674aea469c75f1fa47752
game_flash.bin         sha256 66b268a3f97540fa1f5b8f7b88fb9a7462693eb0450e20acf2e4df5cf2da84fd
应用 build_id          fc1feafc5f6709e2
hex 行数               843105        ← `flash_tool.py write` 的第 4 个参数就传这个数
```

## 上板：固化进 Flash（推荐，掉电即游戏）

在仓库根（`board/`）执行。**注意**：`flash_tool.py active`（直连 SPI）在本板不可用
（FTDI 的 SPI 通道没接到 flash），必须走 `write`（jtag_bridge）路径。

```bash
cd board

# 1) 位流 → flash 0x0（第 4 个参数是字节数 = hex 行数）
python flash_tool.py write 0x0 deliver/riscv_hdmi_engine.hex 843105

# 2) 应用 → flash 0x380000
python flash_tool.py write 0x380000 deliver/game_flash.bin
```

两条都应打印 `JTAG2SPI programming...done` + `FLASH WRITE PASS`。工具内部会先加载
flash-loader（会看到 `FLASH LOADER PASS`），然后擦除/写入/回读校验。

写完之后**断电重上电**（或按板上复位），串口应看到：

```
BOOT: on-chip loader (flash boot + UART update)
BOOT: stage map copied, len=00040000
BOOT: running application from SPI flash, len=0007... 
[rr] blit_dma_v2: BLT2 ready
[rr] hw 26091503 ext 7 caps f id 52525033 st 8      ← 关键：hw 修订号与 caps 要对上
```

- `hw 26091503` = 位流修订号（含门铃队列 + BG3 边带）
- `caps f` = 能力位（bit3 = 门铃提交队列）
- 若看到 `hw 26091502`/`caps 7`，说明板上还是旧位流，位流那一步没写进去。

## 上板：JTAG 临时部署（不改 Flash，迭代用）

```bash
python tools/deploy_app.py firmware/build/game.bin --bit deliver/riscv_hdmi_engine.bit --secs 8
```
（`firmware/build/game.bin` 需要在本工程用 `bash firmware/build_game.sh` 编出来；
`deliver/game_flash.bin` 是它加了 16 字节 `QBAP` 头之后的镜像，只用于烧 Flash。）

## 操作方式

- 板上 4 个键：**游戏内** KEY1=上 / KEY2=左 / KEY3=下 / KEY4=右
- **标题页**：KEY3=开始、KEY2/KEY4=选关 ∓1、KEY1=切模式
- 标题里**金色放大**的格子是实测弹幕最密的"演示关"（每个模式各三个）：
  NORMAL 18/16/15、PSY 33/17/30、IKA 26/33/35、GW 24/28/20（0 基）
- 串口也可操作：回车=标题确认、WASD/hjkl=移动、m=切模式、p=抓帧、k=立刻打爆 boss（压测）

## 这一版包含的关键改动（相对仓库外那棵旧树）

- 引擎：BG3（op8，三层背景并行一次写出）、仿射稀疏采样、8 小槽+1 大槽纹理缓存
- 引擎：op8 `field_only` + `bleed`（游戏内只重画 `[128,512)`）
- 引擎：门铃提交队列（忙时也能提交，CPU 不再自旋等引擎空闲）
- 引擎：op6 MAX（子弹叠加取最大值，不再累加过曝）
- 游戏：boss/碎片/线段/翼板绘制去掉软浮点（float 几何镜像 + 整数线段/三角形发射）
- 修复：背景细线滚动抖动、boss 翼板不受击闪绿、最炫关卡金色标记

详细的实测数据与定位过程见 `AGENTS.md`（2026-09-15 各轮记录）与
`docs/perf-results-2026091*.md`。
## 已做过的回读校验（2026-09-15）

在本板上用 `flash_tool.py read` 把两个区域读回来逐字节比对，结果：

| 区域 | 回读长度 | 结论 |
|---|---|---|
| `0x380000` 应用区 | 515,588 B | 与 `game_flash.bin` **逐字节一致**（sha256 `66b268a3f97540fa…`）|
| `0x000000` 位流区 | 843,105 B（镜像长度）| 与 `riscv_hdmi_engine.hex` 解码内容 **逐字节一致**（sha256 `f0f5595702d05988…`）|

说明两点（免得后面有人困惑）：

1. Flash 里存的是 **Efinity hex 文本**（开头是 `Version: 2026.1.132.4.5`），不是 `.bit` 二进制。
   `flash_tool.py write 0x0 <hex> <行数>` 那个数字是**镜像字节数**（= hex 文件的行数），
   本版是 **843105**。别拿它跟 `riscv_hdmi_engine.bit` 的 2,529,255 B 比大小。
2. 位流镜像之后的 `0xCE000` 附近还留着 **6,619 B** 的旧镜像残渣（超出镜像声明长度，
   配置控制器不会读它，无害）。想彻底干净可以先 `python flash_tool.py erase 0xCE000 65536` 再写位流。

**仍未验证的一项**：真实断电后 FPGA 从 Flash 配置位流这条路径。本板的“冷启动”验证是用 JTAG
先把位流打进去、再让片上 loader 走 Flash 路径读**应用**（`BOOT: running application from SPI flash`），
所以**应用**那条路是验过的，**位流**那条路需要真的拔电/复位一次才能确认。
