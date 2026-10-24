# 竞赛 Demo 分支：640×480 + Kit 精灵风暴

分支：`feature/competition-demo-640x480`（从 main 的 demo/audit 基线切出）。
main 的 720p/五游戏基线不在本分支的兼容范围内；本分支只保证大厅、Kit 和
bench 可用。

## 分辨率接口

软件唯一入口是 `firmware/display.h`：

| 项 | 值 |
|---|---|
| 有效 framebuffer | 640×480 ARGB8888，stride 2560 |
| 输出 | native 640×480@60 HDMI |
| 像素时钟 | 25.2 MHz（25 MHz ×126/125） |
| 时序 | H 640+16+96+48=800，V 480+10+2+33=525 |
| 同步 | VGA 负极性 |
| 缓冲 | 双缓冲 FB0=0x00100000，FB1=0x00400000 |
| FB2 | 0x00540000 仅保留，`NUM_BUFFERS=2`，不呈现 |

RTL 对应参数在 `rtl/ddr3_example_top.v` 的 `video_scanout` 实例；
`rtl/video_scanout.v` 仍保留 720p/2× 的默认参数，所以旧的
`tb_video720` 不需要改。PLL 在 `riscv_hdmi.peri.xml`（`clk_25m` 参考，
FB=126 / slow=125 / fast=25），SDC 已同步到 39.683 ns / 7.937 ns。

改分辨率时必须同时改：`display.h`、顶层 scanout 参数、PLL/SDC、FB 基址。
不要只改 `W/H`。

### 内存影响

- FB0 结束于 0x0022C000；FB1 结束于 0x0052C000。
- 0x00400000 不再是“第三帧”；五款移植游戏放在该处的 atlas/QB/shmup 资源
  在本分支不兼容，未做迁移。
- Kit atlas 0x00300000、preview 0x00363000、ground 0x003A0000 不受影响。
- bench 的 640×480 目标 scratch 改到 0x00680000..0x007AC000，避开字体
  0x005A0000。
- 0x00600000 的 tile band buffer 仍在，但 tile 诊断默认关闭；它与保留的
  FB2 地址段重叠，正常双缓冲演示不使用 FB2。

## Kit 精灵风暴

入口：大厅选择 Kit（幸存者）→ 开始游戏 →：

| 键 | 动作 |
|---|---|
| `0` | 进入/退出精灵风暴 |
| `5` | 开始/停止 60 FPS 上限扫描 |
| `7` | Color Key + 50% alpha 图层开/关 |
| `2` | op9 sprite_batch 开/关（默认关；A/B 用） |
| `T` 或手柄 X | 全屏切换 CPU 软件 / FPGA 引擎 |
| `A`/`B` | 大厅/Kit 原语义，不被风暴占用 |

风暴模式 `kit_demo_mode==7`：

- 从 Kit 的 28 类敌人中取 21 类普通敌人，随机分布在 640×480 视口内移动。
- 不跑 AI、碰撞、刷怪、掉落或奖励；`kit_demo_step` 只推进视觉相位和位置。
- 初始 N=64；扫描每档 **60 帧**，先预热 10 帧，要求平均
  `work <= 1,666,667` cycles 且该档无 missed VBlank，才把该 N 记为 `MAX60`，
  之后 N += 4；第一次失败记录 `FAIL` 并回到上一个稳定 N。
- `work` 是 VBlank 等待前的完整帧工作（CPU 逻辑 + world + HUD + cache
  flush），不是引擎忙时间。
- **风暴模式下停掉每 60 帧一次的 1.3 KB 常规调试报告**，只保留
  `HW fps=/eng=` 一行和扫描的 `STORMS` 记录。实测这份报告在 N≈280 时
  自己会制造周期性丢帧；停掉后同一套渲染代码的上限从 280 提到 344。
  常规 Kit 游戏仍保留完整报告。

专用 HUD：

```
SPRITE STORM  N 384  ON 393  MAX60 384  FAIL 0  IDLE（最好一次）
HWFPS 59  SWFPS 0  BACKEND ENGINE  KEY ON
WASD/STICK MOVE  7 KEY ON/OFF  T CPU/HW  0 EXIT  5 SCAN
```

`ON` 是实际可见元素（含玩家和 8 个 key 精灵），`N` 是目标敌人数量；
`BACKEND ENGINE` 为 FPGA，`SOFT` 为 CPU 软件。

## 最终板上结果（2026-10-22）

- bit：`outflow/riscv_hdmi.bit`，SHA-256
  **`227b338aff2dff6fbdb5a08ef0f512233da7dd647c5ca65bee275ced8e7e5e1d`**
- 应用：**4,662,556 B**；ring 256×2 KiB；scanout 160 beat×1/行；
  map/interface/pnr/pgm 全 PASS
- XLR **50,052/60,800**；setup **+0.800 ns**、hold **+0.026 ns**
- 风暴扫描（预热 10 帧、窗口 60 帧、步长 4），扫描期间 **零 UART**：
  每个 plateau 的结果先写入 `.ddr_bss`，扫描结束后一次性 dump。
- **MAX60=384，ON=393，FAIL=0**：最终固件两次干净复跑都是 miss=0，
  `work 15.68/15.69 ms`、`eng 11.65/11.65 ms`、`cmd 974/974`。
- 384 是 `KE_MAX` 敌人池上限，扫描到池满正常结束，没有 388 档。
- 16.667 ms 预算还剩约 0.98 ms；这已是池上限，不是失败点。
- 同帧 `pixel audit 0`、`underflow=0`、`axi_errors=0`
- 截图：`logs/frames/final_clean_repeat.png`（N=384/ON=393/MAX60=384/FAIL=0）、
  `logs/frames/final_clean.png`（同固件复跑）
- 物理 HDMI 目视、断电冷启动、五款游戏回归：**未测**。Flash 未写。

### 逐档扫描（最终固件，op9 关）

| N | work ms | eng ms | cmds | miss | 判定 | MAX | FAIL |
|---:|---:|---:|---:|---:|---|---:|---:|
| 64 | 7.32 | 5.70 | 330 | 0 | PASS | 64 | 0 |
| 128 | 8.84 | 6.92 | 462 | 0 | PASS | 128 | 0 |
| 192 | 10.46 | 8.11 | 590 | 0 | PASS | 192 | 0 |
| 256 | 12.11 | 9.25 | 718 | 0 | PASS | 256 | 0 |
| 280 | 12.76 | 9.70 | 766 | 0 | PASS | 280 | 0 |
| 320 | 13.84 | 10.44 | 846 | 0 | PASS | 320 | 0 |
| 344 | 14.52 | 10.89 | 894 | 0 | PASS | 344 | 0 |
| 380 | 15.55 | 11.55 | 966 | 0 | PASS | 380 | 0 |
| **384** | **15.69** | **11.65** | **974** | **0** | **PASS（池上限）** | **384** | **0** |

最终干净复跑（`logs/final_clean.log` 与 `logs/final_clean_repeat.log`）：
N=384 两次都是 `15.68/15.69 ms`、`eng 11.65/11.65 ms`、`cmd 974/974`，miss=0。
384 是 `KE_MAX` 池上限，扫描正常结束，`FAIL=0`。

### 优化推进表（同一 640×480、alpha+key 场景）

| 配置 | MAX60 / FAIL | work @MAX | eng @MAX | 说明 |
|---|---:|---:|---:|---|
| 旧 32 位引擎 + scan 80×2 | 200 / 204 | 13.89 | 11.03 | 起点 |
| w2 64 位对写 + scan 80×2 | 200 / 204 | 13.27 | 8.28 | 引擎 -25%，CPU 仍墙 |
| + B 响应队列 + w_pend=4 | 200 / 204 | 13.24 | 8.16 | p1b 19.2→18.1% |
| + scan 160×1 | 208 / 212 | 13.80 | 8.40 | p15 11.1→10.2% |
| + 阴影 type-cache（常规报告仍在） | 280 / 284 | 13.87 | 9.72 | wshad 5.6→3.95 ms |
| + 风暴模式停常规大报告 | 344 / 348 | 15.84 | 10.88 | 去掉测量自身造成的周期性丢帧 |
| + 阴影 O(N) 分桶（最终） | **384 / 0（池上限）** | **15.69** | **11.65** | 28×N DDR 扫描改稳定类型分桶 |

表格每行都是同一块板、同一应用、同一场景；前六行逐步换引擎/扫描/阴影数据源，
最后一行只把阴影分组从 28 趟扫描改成 O(N) 稳定分桶。最终到 **384（敌人池上限）**；
风暴模式本身也不打印常规大报告。扫描窗口内额外确认：不读 PER1、不执行 `lvchk`/`count_*`、不发任何 UART；只剩每帧一次 `V(0x14)` 丢帧计数和少量 `tick()` 探针（合计 <0.02% 帧时间）。

## Demo 测试数据矩阵

以下快照来自带一次性 `#` 诊断的测量固件；最终固件已移除该诊断，渲染路径相同，
最终扫描的 `work` 还略低（384 档 15.69 ms）。快照的 60 帧窗口内 UART 只发这一条，
不参与任何扫描 plateau。

### N=64：HW vs SW、Key ON/OFF

| 配置 | work | cpf / FPS | eng | cmd | wshad | wbody | wterr | wsort | HUD | ON |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| HW, Key ON | 7.32 ms | 16.67 ms / 60 | 5.70 ms | 326 | 0.86 | 0.94 | 1.15 | 0.80 | 2.42 | 73 |
| HW, Key OFF | 7.35 ms | 16.67 ms / 60 | 5.73 ms | 327 | 0.86 | 0.95 | 1.15 | 0.79 | 2.45 | 73 |
| SW, Key ON | 16.77 ms | 17.67 ms / **5.7** | 0.50 ms | 282 | 1.14 | 2.18 | 12.65 | 0.79 | 0.28 | 73 |

- Key ON/OFF 差 <0.03 ms，说明 8 个 50% alpha + Color Key 精灵的硬件混合成本可忽略；
  视觉差别是 ON 时不规则角色、OFF 时完整品红方块。
- SW 的 76% 时间在软件地形（`wterr 12.65 ms`），不是精灵；同 N 下 HW 60 FPS，
  SW 5.7 FPS，约 **10.6×**。另一次同 N 快照为 `26.8 ms / 3.6 FPS`，
  软件地形对 DDR/cache 状态敏感，量级仍在 4–6 FPS。
- 截图：`logs/frames/demo_matrix_b.png`（HW/Key ON）、`logs/frames/keyoff_clean.png`
  （HW/Key OFF，8 个品红方块）、`logs/frames/sw_backend.png`（BACKEND SOFT）。

### N=372：高负载交互（移动后）

| 配置 | work | eng | cmd | wshad | wbody | wterr | wsort | HUD | ON | px |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| HW, Key ON | 15.75 ms | 11.43 ms | 948 | 4.04 | 5.38 | 1.16 | 1.74 | 2.05 | 381 | 1620 |
| HW, Key OFF | 15.75 ms | 11.42 ms | 949 | 4.04 | 5.37 | 1.16 | 1.74 | 2.06 | 381 | 1620 |

- 10 次 `d` 脉冲把 `px` 从 1600 推到 1620，高负载下仍 60 FPS、underflow/AXI 0。
- 这轮扫描在 376 丢帧，所以**交互场景保守上限 372（ON 381）**；静止扫描可到 384。
- 截图：`logs/frames/high_move_keyoff.png`（高负载 Key OFF、N=372）。

### 高负载 op9 A/B

| 配置 | work | cpf / FPS | eng | cmd | wbody | HUD | ON |
|---|---:|---:|---:|---:|---:|---:|---:|
| op9 关 | 15.75 ms | 16.67 ms / 60 | 11.43 ms | 948 | 5.38 | 2.05 | 381 |
| op9 开 | 17.78 ms | 33.33 ms / **30** | 11.74 ms | 577 | 3.84 | 4.73 | 381 |

op9 把 `wbody` 从 5.38 降到 3.84 ms、命令数减半，但 `HUD` 和 `work` 反而升高，
最终掉到 30 FPS；因此默认关闭。

### 静止上限（最终固件）

| N | ON | work | eng | cmd | miss | MAX/FAIL |
|---:|---:|---:|---:|---:|---:|---:|
| 380 | 389 | 15.55 ms | 11.55 ms | 966 | 0 | 380/0 |
| **384** | **393** | **15.69 ms** | **11.65 ms** | **974** | **0** | **384/0（池上限）** |

最终固件两次干净复跑都是 384/miss=0，`work 15.68/15.69 ms`，距 16.667 ms
还剩约 0.98 ms。384 是 `KE_MAX`，没有 388 档。

## 阴影 type-cache（208→280 的关键）

`enemy_marker` 为了按类型分组画阴影（避免 28 类纹理轮踢），原来是：

```c
for (kt=0; kt<28; kt++)
  for (k=0; k<n; k++) {
    i = order[k];
    ty = (i<KE_MAX) ? kenemies[i].type : kdeaths[i-KE_MAX].type;
    if (ty==kt) enemy_marker(fb,i);
  }
```

即 **28×N 次**读 224 B 的敌人结构体（随机 DDR 顺序）。N=208 时 5824 次，
`wshad` 5.6 ms。现在在剔除阶段把 type 写进紧凑 `tybuf[k]`（栈上 1 B/项），
分组只读 `tybuf[k]`；遍历次数不变，但不再碰 DDR 结构体。
`wshad` 5.6→3.95 ms（N=280 时），阴影绘制顺序和像素结果不变，pixel audit 0。

## op9 sprite_batch（已实现，默认关闭）

`g_sp_kit=0` 默认；`2` 键现场切换。op9 把 4 个 Kit 精灵压进一个 20 字环
描述符，由 `sprite_batch`（APB page 0x09）展开成普通 affine 命令。

同渲染配置实测（缓冲扫描日志改动前；日志每 60 帧只多 24 B 写，不影响结论）：

| 配置 | MAX60 / FAIL | work @MAX | eng @MAX | cmds @MAX |
|---|---:|---:|---:|---:|
| op9 关（默认） | **384 / 0（池上限）** | 15.69 | 11.65 | 974 |
| op9 开 | **352 / 356** | 16.20 | 11.38 | 562 |

op9 把 CPU 命令数从 974 降到 562（约每个敌人省 1 条），但帧墙从 384 掉到
352。`sprite_batch` 的串行展开/背压让同样的敌人负载多花约 0.3–0.9 ms；
省下的提交时间没有变成可用帧预算。**因此保留为演示能力，不作为默认路径。**

## 总线开销（N=280，w2 + B 队列 + scan 160）

N=384 时风暴模式已停常规 PER1 报告，所以完整 PER1 表取同一固件、同一 bit
在 N=280 的窗口。`perf_ticks≈99.74M`（约 60 帧），事件互相重叠，不能相加。

| 事件 | 占窗口 | 折算 |
|---|---:|---:|
| `p00 engine_busy` | 57.6% | 引擎忙 9.6 ms |
| `p07 narrow_write_beats` | 23.0% | 约 92 MB/s 窄写数据 |
| `p18 wide_write_beats` | 12.6% | 约 202 MB/s 128 位写（含打包开销） |
| `p10 shared_read_beats` | 8.8% | 约 141 MB/s 共享读 |
| `p11 video_read_beats` | 4.6% | 约 73 MB/s（640×480×4×60） |
| `p12 dma_read_beats` | 4.0% | 约 64 MB/s DMA 读 |
| `p15 shared_read_gap` | 11.7% | 读服务缺口约 1.9 ms |
| `p1b wide_response_wait` | 23.1% | 等 DDR 写响应约 3.8 ms |
| `p03 narrow_read_wait` | 8.7% | 等读数据约 1.4 ms |
| `p0a producer_buffer_wait` | 9.4% | 行缓冲/生产者等待约 1.6 ms |
| `p05 narrow_ar_wait` | **0.0%** | 读地址接受不堵 |

推导：

- 128 位@100 MHz 理论 1.6 GB/s；总读写约 **343 MB/s**（读 141 + 写 202），
  只有 **约 21%**，**不是带宽墙**。
- 扫描输出固定约 **73.7 MB/s**，与理论一致；它享有扫描优先仲裁。
- 766 条 CPU 命令/帧 ×80 B = **61.3 KB/帧 ≈3.7 MB/s**；命令环字节量很小。
- 引擎空转约 **42.4%（7.1 ms）**，最大单项是写响应 3.8 ms；但整帧
  `work 13.83 ms` 里 CPU 侧仍更大，`p1b` 不是提高上限的当前瓶颈。
- `p05=0` 说明 AR 接受端完全不堵，**再加环深度不会解决任何问题**。
- `p1b` 是**每个写突发的 B 延迟**；一个 64×64 精灵每行一个非连续目标行，
  天然产生很多短写突发。要真正压低它，需要把多行写合并成更大的目标块
  （tile/band 缓冲），而不是继续加环或 cache。

## 64 位写合并与 B 响应队列做了什么

- 采用 `blit_dma_w2`/`blit_queue_w2`/`axi_bridge_w2`：引擎峰值 2 像素/时钟，
  写拍 64 位，bridge 仍打包成 128 位 DDR 拍。
- 效果：窄写占空比 **34.6%→23.0%**（N=280 口径），行缓冲等待
  **21.2%→9.4%**，引擎忙 **64.8%→57.6%**，引擎时间 **11.0→9.7 ms**。
- `axi_bridge_w2` 增加 4 深 B 响应队列，SoC 的 B 通道不再等引擎取走；
  `w_pend` 由 2 提到 4。单独 A/B（scan 80×2）`p1b 19.2%→18.1%`，
  `p0a 8.6%→7.6%`，`work 13.27→13.24 ms`，MAX 仍 200。
- 64 位对写**没有减少 AXI 写突发数**：bridge 仍按行块发 AW/B，所以
  `p1b` 不会因为引擎从 1px 变 2px 而减半。真正减少 B 数只能靠目标块合并。

## 扫描读：80×2 → 160×1

- 每行从 2 个 1280 B 突发改为 1 个 2560 B（160 beat）突发；
  AR 请求 **960→480/帧**。
- `p15` **11.1%→10.2%**，但 `p1b` **18.1%→19.3%**：长突发占用共享读口
  更久，把写响应窗口挤小。净效果是 MAX 200→208（两次复跑一致），保留。
- `underflow/AXI` 仍为 0；`tb_video480` 已改 160 beat 期望并通过；
  `tb_video720` 仍用默认 80×2，通过。

### 关于“tiled/分块布局”

- 全宽行块（640×H）在行主序内存里**本来就是连续的**；把两行拼成一个
  “row-pair tile”不会改变地址布局，唯一能做的是让 scanout 一次读 2560 B，
  也就是上面的 160×1。
- 真正的子行 tiling（如 64×64 tile）会把每条扫描行拆成 10 段 64 px 的小读，
  scanout AR 数反而增加，且精灵跨 tile 时要拆命令；在 640×480 线性帧缓冲上
  没有收益。
- 能同时减少引擎写 B 数和扫描读的是**硬件 band/tile 写合并缓冲**：先把一个
  band 的精灵合成到片上，再整块写 DDR。现有 CPU tile replay 实测比直接画慢
  （HANDOFF 记录），本轮没有把这条大改塞进 bit。

## FPU 移除、qmath 移除与 lean 构建

- 用官方 IP 生成器 `scripts/generate_soc_nofpu.py --custom-instruction` 生成
  **FPU=0 / FPEXT=0** 的 SoC，保留 CustomInstruction（`0x500f` 整 cache 冲刷）；
  旧 IP 备份 `logs/soc_fpu_backup`。
- 固件自动切到 `rv32im_zicsr_zifencei / ilp32`；反汇编无 F/D 指令，也无
  `__adddf3/__muldf3/__divdf3` 等软浮点调用。
- lean demo 只编大厅、Kit、bench；五款移植游戏不编入
  （`DEMO_ONLY=0` 仅恢复五游戏源码链，no-FPU 全量镜像仍未解决 5 MiB 溢出，
  未验证）。
- 本分支不再实例化 rRootage 的 `qmath`（APB page 0x05）；删除后 XLR
  52,017→**50,052**，setup 从 -0.104 ns 回到 **+0.800 ns**。
- `-O2` 曾试，因 12 KiB hot 区溢出 564 B 未采用；保留 `-Os`。

## 验证入口

```text
python scripts/dev.py --boot --observe 3
# 大厅进 Kit 后发送 0/7/T/2/5；抓帧：
python scripts/dev.py --attach --grab --out logs/frames/storm.bmp
wsl -e bash -lc "cd ... && python3 scripts/test_kit.py"   # 含 test_storm/test_affine
python scripts/test_rtl.py tb_video720                    # 旧 720p 参数
iverilog -g2012 -s tb_video480 -Irtl -o /tmp/tb480 tests/tb_video480.sv \
  rtl/video_scanout.v vendor/efinix_sim/efx_ram10_lite.v \
  vendor/efinix_sim/efx_dpram10_lite.v && vvp /tmp/tb480
```

`tb_video480` 逐像素检查 640×480 1× 输出、负极性同步、160 beat 突发、
无 underflow/AXI 错误；`tb_video720` 仍检查默认 80×2 的 2× 路径。
op9 的 RTL 覆盖：`stream/tb/tb_kitsp.sv` A/C 段 PASS（B 段是故意复现
环交错撕裂，不计入 PASS）；`tb_blit_w2`、`tb_bridge_w2` PASS。

## 单个敌人的边际成本（最终固件，op9 关）

对 64→384 稳定段做线性拟合：

| 项目 | 每次增加 1 个 Kit 普通敌人 |
|---|---:|
| CPU 提交/world 墙时间 | 约 **26.2 µs** |
| 引擎忙时间 | 约 **18.6 µs** |
| 命令数 | **1.0 条** |

固定截距约 **5.6 ms**（地面 80 条、HUD、8 个 Key 精灵、玩家、基础队列）。
CPU 仍大于引擎，所以当前上限是 CPU 提交/world 墙 + 瞬态 VBlank，而不是
引擎写响应。阴影 type-cache + O(N) 分桶已把 CPU 最大项从 5.6 ms 降到约 4.0 ms
（N=280 口径）。

## 关于“500 多个东西”

启动日志的 `elements=00000481` 是**池容量**：384 敌人 + 256 投射物 + 512 掉落 + 1 玩家 =
1,153 个槽，不是当前活跃元素数。实际 HUD 的 `ON SCREEN` 才是活跃数。
同板 640×480 实测：

| 场景 | 活跃元素 `ON SCREEN` | 实测 FPS | 拆分 |
|---|---:|---:|---|
| Kit `b`：384 敌人冻结 | 385（384 敌人 + 玩家） | **29–30** | `world 18.95 ms`（`wshad 10.38` + `wbody 5.58` + terrain 1.03 + sort 1.59）、`eng 13.67 ms`、`wait 12.86 ms`；`work` 已超过 16.67 ms 预算 |
| Kit `9`：300 敌人围攻 | **805–825**（384 敌人 + 掉落 + 弹幕等） | **17–30** | `ncp 132–186` 弹幕、`drops` 大量；`work peak 51.6 ms`、`eng` 峰值 17.7 ms |
| 风暴扫描，alpha+key（最终） | 384 敌人 + 8 key + 玩家 = **393** | **60** | `work 15.69 ms`、`eng 11.65 ms`、`cmd 974`；384 是池上限，FAIL=0 |

- 384 敌人冻结场景的 `world 18.95 ms` 已超过 16.667 ms，必然丢 VBlank；
  它的阴影也是按 28 类扫描，type-cache 后应同样受益，但本轮没有重测该场景。
- 825 个活跃元素里很多是掉落/弹幕，实测只有 **17–30 FPS**；当前日志没有
  “500+ 活跃元素 @60”的记录。
- 风暴的 393 个活跃元素是 **384 敌人 + 8 key + 玩家**，不是 500；
  `elements=1153` 是池容量。

## 高阶项完成状态

- **Alpha**：`key` 精灵纹理把 Kit 玩家帧的可见像素改成 50% alpha，使用
  `OP_BLEND` 读背景并混合。
- **Color Key**：纹理透明背景替换为品红 `0xFFFF00FF`，`OP_BLEND` 带
  `flags bit0`、`key=0x00FF00FF`；`7` 键开关。
- **交互**：WASD/摇杆移动玩家，摄像机固定。
- **60 FPS 上限**：**MAX60=384 / ON=393 / FAIL=0**（池上限；最终固件两次 miss=0）；
  屏幕已修成 640×480 全高，底部精灵不再被 360 行裁剪。
- **截图**：`logs/frames/final_clean_repeat.png`（384/393/FAIL0）、
  `logs/frames/final_clean.png`（复跑 384）、`logs/frames/op9_bucket_final.png`（op9 开，352）。

## 已知边界

- 本分支不追求五款移植游戏的 0x00400000 资源布局兼容；main 基线仍保持原状。
- `p1b` 在 N=280 仍 23%，但 CPU 墙更大；继续加环/cache 不会改善（`p05=0`）。
  下一步只能做目标块写合并/硬件 band 缓冲，或继续减少 CPU 侧帧工作。
- op9 sprite_batch 已实现并可选，但最终固件下 MAX 352 vs 384，默认关闭。
- 风暴模式停常规大报告是**测量/演示口径**：常规 Kit 游戏仍会每 60 帧打印
  完整报告；不能把 384 外推到五款游戏或常规 Kit 战斗。
- 物理 HDMI 目视、断电冷启动、五款游戏回归未测；Flash 未写、未提交/推送。
- 当前 key 精灵是 8 个同帧 Kit 角色，用于证明 Alpha+Color Key 语义；不是
  8 种不同敌人的完整美术批次。
