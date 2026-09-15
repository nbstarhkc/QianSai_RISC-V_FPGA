# rrootage 上板方案（仿 riscv_hdmi 的 UART bootloader 链）

> 依据：`demo_runs/riscv_hdmi/firmware/{boot.c,link.ld,link_app.ld}`、`build_boot.ps1`、
> `build_app.ps1`、`DATAFLOW_ARCHITECTURE.md`。**riscv_hdmi 一个字不改**。

## 1. 他们现在的启动链（照抄自源码）

**bitstream 里烘的只有 bootloader**（不再是游戏）：

| 环节 | 事实 | 出处 |
|---|---|---|
| bootloader 链接 | `ORIGIN = 0xF9000000, LENGTH = 3K`（官方 Sapphire reset vector；上 1 KiB 留栈/邮箱） | `firmware/link.ld` |
| 烘进 RAM 初始化 | `boot.bin` ≤3072 B → 填进 4096 B 镜像 → 按 4 个 byte lane 生成 `EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol0..3.bin`（每 lane 1024 word 的 0/1 文本），写三处：根目录、`ip/soc`、`ip/soc/source/hardware/netlist` | `build_boot.ps1` |
| 应用链接 | `ORIGIN = 0x00001000, LENGTH = 0x000A0000`（DDR，640 KiB）；**栈 0x000B0000 向下**；"stops below 0x00100000, which is where the frame buffers live" | `firmware/link_app.ld` |
| 上电后 | 初始化 UART（`REG(UART+8)=107; REG(UART+12)=7`）→ 打印 "on-chip loader (flash boot + UART update)" | `boot.c` |
| Flash 启动 | 读 `APP_FLASH = 0x00380000` 的 16 B 头 `'QBAP'(0x50414251) \| u32 len \| 保留 \| 保留` → 合法则把 `+16` 处 `len` 字节搬到 `0x1000`；再读 `MAP_FLASH = 0x00400000` 的 `'QBM1'` 头，把 stage map 搬到 `0x400000`；然后 `fence.i` + `((void(*)(void))0x1000)()` | `boot.c` |
| UART 更新 | `'APP1' \| u32 len \| <bytes> \| u32 校验和` → 载入 0x1000 并跳转；`'ASET' \| u32 addr \| u32 len \| <bytes> \| u32 sum` → 写资源到任意 DDR 地址后继续等；回 `OK ...` / `OKA ...` | `boot.c` |

**结论（对我们最重要的一条）：板子不需要为 rrootage 重烧 bitstream。** 只要现有 bitstream 带这个 bootloader，
就能用 `APP1`/`ASET` 两个包把 rrootage 的 app 和素材灌进 DDR，`fence.i` 后跳到 0x1000 执行。

## 2. rrootage 侧要产出什么

```
rrootage_engine/firmware/
  start_app.S        照抄 riscv_hdmi 的（同一个 _start：设栈、清 bss、call main）
  link_app.ld        照抄，但把 LENGTH 收到 0x000A0000（同他们）★见 §3 的容量问题
  blit2_regs.h       引擎寄存器/描述符契约（从 rtl/blit_dma_v2.v 的文件头抄）
  blit2.c/h          引擎驱动：发命令、门铃、等 desc_done、等 vsync 邮箱
  game/              游戏逻辑（从 sim/ 的 C 移植：bml_vm + foe + boss + player + frag + draw2）
  main.c             初始化 → 每帧：逻辑 → draw2 发描述符 → 门铃 → present
```

**驱动要写的其实就是 `sim/blit2_sim.c` 的寄存器侧那几行**（`blit2_reg_w/rd` + 队列语义都已在
PC 模型里验证过）：APB 写 `desc_base`/`desc_count` → control bit2 门铃 → 轮询 `desc_done`。

## 3. DDR 地址地图（rrootage 版，必须与 bootloader/scanout/v2 三方无冲突）

| 区 | 地址 | 大小 | 依据 |
|---|---|---|---|
| app 代码/数据 | `0x00001000` | ≤640 KiB | `link_app.ld`（bootloader 约定） |
| 栈 | `0x000B0000` 向下 | 1 KiB 片内 + DDR | `link_app.ld` 注释 |
| **FB0** | `0x00100000` | 1228800 B (0x12C000) | `video_scanout.v`：`FB0=0x00100000` |
| **FB1** | `0x00230000` | 1228800 B | 同上 `FB1=0x00230000` |
| 描述符环 | `0x00360000` 起 | 4096×80 = 320 KiB | 我们在 `sim` 里定的布局（在 FB1 之后） |
| 素材（atlas 等） | `0x003B0000` 起 | 见下 | 同上，`sim` 里 atlas 实测 300~640 KiB |
| Flash APP 槽 / stage map | `0x00380000` / `0x00400000` | — | bootloader 的 Flash 槽（这是"拷贝源"，不是 DDR 运行区） |

**容量问题（必须先解决）**：`art2/atlas.bin` 现在 **575 KiB**，而 app 区只有 640 KiB ——
代码 + 定点 VM + 68 个 barrage 二进制（≈70 KiB）塞不进剩下的 65 KiB。
三条路，按推荐顺序：
1. **瘦身 atlas**：重建图集时去掉重复/极少用的 cell（现在 85 个 cell 里很多只有几像素内容、
   且 `star_big`/`title` 已被迫降采样），并对 sheet 用 RLE；目标 <200 KiB 放 DDR 素材区
2. **素材走 `ASET` 通道**：不占 app 二进制，由上位机在灌完 app 后灌素材到 `0x003B0000`
   —— 这与 bootloader 的设计意图一致（app 和资源分开传）
3. barrage 二进制（`sim/barrage/**`，68×~1 KB）也建议走 `ASET` 或压进 app 的只读段

## 4. 上板步骤（我来做前 4 步；第 5 步你来验收）

```
1. 综合+布局布线（Efinity）：现有 riscv_hdmi 工程 + bootloader RAM 初始化
   （bootloader 已经在里面了；rrootage 不需要动 bitstream）
2. 用 MinGW 交叉编译 rrootage app：
   riscv-none-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding \
     -nostdlib -nostartfiles -Wl,-T,firmware/link_app.ld -Wl,--no-relax firmware/*.c -o app.elf
   → objcopy -O binary app.bin
3. 组装 UART 包：'APP1' | len | app.bin | 校验和  （素材另发 'ASET' 包）
4. 串口发送（115200，UART 分频 107/7 已固定），等 "OK ..." 后板子自己跳转执行
5. 【你验收】屏幕上应出现 rrootage 的画面；用串口日志/按键走流程
```

## 5. 还没做（按依赖顺序，这是上板前必须补完的）

1. **引擎效率优化 ①②③**（见 README「效率优化」）：斜线包围盒（背景占 73%）必须靠**引擎加线段原语**
   或换背景表示；宽 AXI；分层合成。**② 不做，这一帧在板上是超预算的（196%），上板也跑不动。**
2. **板端固件**：`blit2_regs.h` + 驱动 + 游戏逻辑从 `sim/*.c` 移植到 RISC-V（定点 VM 已经是
   为这个准备的：无 FPU、无动态分配、静态容量全按实测上限定）。
3. **素材瘦身 / ASET 通道**（§3 的容量问题）。
4. **app 内的 vsync 与双缓冲调度**：现在 `sim` 是"整帧发完命令再跑"，板上要改成
   "渲染到 back buffer → present 邮箱 → 下一帧"，并等 `desc_done` 再复用描述符环。
5. **串口上位机脚本**：仿 `build_app.ps1` 的发送端（Python 更方便，包协议就 §1 那两个）。

---

# 上板实测记录（2026-09-13/14，v2 引擎）

## 已完成并验证的事实

| 项 | 证据 |
|---|---|
| v2 位流下 SoC/loader 正常 | `tools/boot_trace.py` 抓到 `BOOT: on-chip loader` + `BOOT: waiting (APP1 len data sum...)` |
| 引擎可达 + ID 正确 | 串口读回 `id=424c5432`（'BLT2'）、`st=8`（ddr_ready=1） |
| 描述符队列握手 | `done=0x12 idx=0x12`（18 条全跑完）、`px=0x51c00`（334,848 px）、`cy=0x98155`（**1.86 cycle/px**） |
| 显示链路 | `sc=0x05`、`frames` 持续增长（scanout 在扫），电视上有画面 |
| 像素正确性 | 回读：清屏 `ff0d0f12` ✓、实色块 `ff208040` ✓、色块空挡 `ff0d0f12` ✓、affine 采样到贴图中心 `ffe0e0e0` ✓、ADD 辉光 `ffffcf72` ✓ → `[SMOKE] PASS` |
| 从 Flash 自启动（**上电路径**） | JTAG 编程后**不抢 UART**：`BOOT: running application from SPI flash, len=00001498` → 应用自己跑出 `[SMOKE] PASS`，全程无串口下发 |

## Flash 现在的实际内容（W25Q64 8 MiB）

| 偏移 | 内容 | 写入方式 |
|---|---|---|
| `0x000000` | v2 位流（Efinity 原生 hex，本轮 **734,022** 行） | `flash_tool.py active outflow/riscv_hdmi.hex` |
| `0x380000` | 应用槽：`'QBAP'` 头 + **游戏 app**（462,924 B） | `flash_tool.py write 0x380000 tmp/qb_game.bin` |

历史值：`write 0x0 outflow/riscv_hdmi.hex 727781` 里的 727781 是上一版位流的行数，
`active` 会自己算字节数，旧文档那个数别再用（app 槽以前放的是 `smoke.bin`）。
| `0x400000` | stage map（邻居的，未动） | — |

**上电流程**：Flash 配置 FPGA → loader 1.5 s 窗口（发任意字节进 UART 更新模式）→ 否则把
`0x380000` 的应用搬到 DDR 0x1000、把 map 搬到 0x400000 → `fence.i` + 跳 0x1000。

## 复现命令

```bash
# 1) 改 RTL 后重新出位流（不动 bootloader 的 RAM 初始化）
cd board && cmd //d //c compile_bit.cmd
# 2) 板端 app（引擎烟测自检 / 阶梯探针）
powershell -NoProfile -ExecutionPolicy Bypass -File firmware/build_smoke.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File firmware/build_smoke.ps1 -Main queue_probe.c -Out probe
# 3) 上板：JTAG 编程 + 下发 + 实时串口
python tools/deploy_app.py firmware/build/smoke.bin
# 4) 固化到 Flash（掉电可重启）
python board/tools/make_flash_app.py firmware/build/smoke.bin board/tmp/qb_smoke.bin
cd board && python flash_tool.py write 0x380000 tmp/qb_smoke.bin
cd board && python flash_tool.py active outflow/riscv_hdmi.hex  # 位流 -> flash 0x0（自己算字节数）
# 5) 冷启动自检（不抢 UART，等价上电）
python tools/boot_trace.py board/outflow/riscv_hdmi.bit 25 --no-spam
```

## 还没做的（按依赖顺序）

1. **游戏本体上板**：`sim/` 的 C（bml_vm / foe / boss / player / frag / shell / draw2）移植到 RISC-V。
   已知两个坑：① `bml_f_div` 的 64 位除法在 RV32IM 上会拉 `__divdi3`（要么换成移位/32 位算法，
   要么显式 `-lgcc`）；② 世界→屏幕的 `PX=38.6274` 是浮点（RV32IM 无 FPU，改定点或上软浮点）。
   素材：atlas 575 KiB 塞不进 640 KiB 的 app 区 → 走 `ASET` 通道（先 ASET 灌素材再 APP1 启动），
   barrage 二进制（68×~1 KB）直接进 app 的只读段。
2. ~~效率优化 ②~~ **已做**：affine 源坐标 wrap（平铺，1 条命令画一层网格）+ `cfg_flags[1]` 只写（跳过 dst 读突发）。板端：清屏 + 三层背景 = 1.23M px ≈ 2.2M cycles。
   离 60 fps 还差的是"每 32 像素块一次 AXI 读突发"的延迟（ADD 密集元素），需要多 outstanding
   读路径（动 SoC 的 DDR 主口属于"两个工程合并"议题）。
   踩过的坑：`cfg_sw`/`cfg_sh` 的 6 位切片装不下 64（`64[5:0]==0`），曾在板端每帧报 `error 1`
   且平铺行距塌成 0 —— 已改 7 位，并有 TB 用例 `affine wrap64` 兜底。
3. **v1/v2 合并**：见 README 的 op 号冲突表（v1 的 op5/6/7 = 批量，v2 的 = ADD/MOD/AFFINE）。
