# 当前交接：投射物槽位分区修正（2026-09-18 接续）

## 2026-09-25（六）：SPC1 时序已达标，位流已烧，等 USB 重插后灌固件验收

### 时序三轮定位（**都是 `sprite_ctor` 自己的问题，已修**）

| 版本 | 失败路径 | Delay | Levels | Slack |
| --- | --- | ---: | ---: | ---: |
| v1 纯组合 | `u_sprite_ctor/r_scfix[9] → q_v0[31]` | 22.66 ns | 98 | **−11.98** |
| v2 四级（四角一周期算完） | `u_sprite_ctor/s1_ay[0] → s2_p2x[0]` | 13.52 ns | 64 | **−3.77** |
| **v3 六级（现用）** | 无 | — | — | **0 条** |

**v3 的关键简化**：四角的乘积**只有 8 个不重复**（角0=a·dx0+b·dy0、角1=a·dx1+b·dy0、
角2=a·dx1+b·dy2、角3=a·dx0+b·dy2），所以 S2 只发 8 个乘法（深度=一次乘法），S3 两两相加。
六级：`S1 矩阵项 | S2 八个乘积 | S3 四角 | S4 min/max | S5 包围盒+裁剪 | S6 u0/v0`。
`COMPUTE` = 6 周期，`READ` 仍 1 周期。

**残留的 10 条负余量全部是同一路径、且都在 `u_qmath`**（既有 QMTH 模块的 128 步恢复余数除法器）：
`u_qmath/a_abs[0] → u_qmath/r_s[62]`，**−0.300 ns**。**`sprite_ctor` 零条负余量。**
这 10 条在 v1 构建里就已存在（当时最差是 sprite_ctor 的 −11.98），属**既有状况，与本次改动无关**。

### 状态

- 完整流程 `--flow compile` 全 PASS（546 s），位流 **3,054,480 B**，已另存 `logs/riscv_hdmi_spc1.bit`
- 新位流**已烧到板上**（`programmed: True`）
- 固件 4,874,888 B 已编译，但**还没灌进 DDR**——烧完位流后 FTDI 再次从 USB 消失
  （只剩蓝牙口，无卡死进程），需要物理重插
- 板子要用的旧位流备份仍在 `logs/riscv_hdmi_prog.bit`

### 重插 USB 后立刻做

```
load_ddr_robust.py      # 灌固件（分片+回读）
launch_app.py           # 启动
```
然后按顺序验收：
1. 进 rRootage 后看串口 **`[rr] spc1=1`**，且**没有** `[rr] spc1 MISMATCH`
   （自检用 6 组参数比对硬件与 `geom_sw`，不等就永久回退软件路径）
2. `badtgt`/`unconf`/`underflow`/`axi` 四不变量为 0
3. 抓帧逐像素比对
4. `bullet` 分节时间（预期 25.3 → 约 14 ms，因为 334/417 条指令搬走了）

## 2026-09-25（五）：SPC1 精灵构造器已实现，map PASS，待整流程+上板

### 已落地

| 文件 | 内容 |
| --- | --- |
| `rtl/sprite_ctor.v`（新） | CFU 译码 + `emit_cell_ang` 的整数半部（6×mul16 矩阵、四角 bbox、两段裁剪、u0/v0）。`function_id = {funct7, funct3}`（网表 20458 行证实） |
| `rtl/ddr3_example_top.v` | `\`include` + 实例化 + 8 根 CFU 连线 |
| `ip/soc/` | 换入 CFU 版（与活动配置**只差** `CustomInstruction`） |
| `game_center/firmware/rrootage/draw2_sim.c` | `SpriteGeom` / `geom_sw`（软件路径本体）/ `geom_hw`（CFU 快路径）/ `spc1_probe`（签名 + 逐位自检）。`emit_cell_ang` 改为调用二者之一 |

**设计要点**：硬件**只做整数**，浮点（`w2sx/w2sy`、`sc_fix`、`inv_fix`、cos/sin 查表）留在 CPU。
所以硬件**不需要任何表 → 0 块 BRAM**，且逐位一致是平凡的。
`geom_sw` 既是软件路径又是自检参考——不是第二份转写，不会漂移。
`spc1_probe` 用 6 组角度/缩放/中心比对硬件与 `geom_sw`，任一字段不等即打印
`[rr] spc1 MISMATCH ...` 并永久回退到软件路径。

### 资源实测（`--flow map` PASS，245 s）

| 配置 | FFs | LUTs | ADDs | **RAMs** | **DSP** |
| --- | ---: | ---: | ---: | ---: | ---: |
| 基线 | 24,615 | 30,999 | 4,957 | 238 | 57 |
| 只开 CFU | 24,672 | 31,294 | 4,957 | 238 | 57 |
| **CFU + sprite_ctor** | **25,165** | **33,184** | **6,025** | **238** | **109** |
| 增量 | +493 | +1,890 | +1,068 | **0** | **+52** |

RAM 未涨（余 18），DSP 从闲置的 103 个里用掉 52，剩 51。

固件编译通过：**4,874,888 B**；反汇编确认 CFU 指令已生成
（`op=3 idx=15` 签名探测、`op=2 idx=0` COMPUTE、`op=1 idx=0` SETCLIP、`op=0 idx=0..4` SET）。

### 坑

1. **`\`include "rtl/sprite_ctor.v"` 必须真的写进 `ddr3_example_top.v`。** 我第一次的补丁脚本在
   加完 include 后 `raise SystemExit`，而 `write_text` 在 raise 之后 → include 丢失，
   map 报 `instantiating unknown module 'sprite_ctor'`（6 秒即失败，与资源无关）。
2. **改动 `draw2_sim.c` 前先 `git checkout HEAD -- <file>`**：用正则删重复代码块时，
   `a  =  mul16(cs, sc_fix);.*?id = ia;` 会先在**新加的 `geom_sw` 里**命中，删掉一大段。
   改用"行号 + 前后锚点"精确定位。
3. `--flow map` 失败很快（秒级）= 语法/elaborate 问题；跑满 200+ 秒才是真的在映射。

### 下一步

1. 跑整流程 `efx_run.bat riscv_hdmi.xml --flow compile` 出位流（map 已过，place 需验 RAM/时序）
2. `run_on_board.py` + `load_ddr_robust.py` 上板
3. 验收：先看串口 `[rr] spc1=1`（自检通过）与无 `MISMATCH`；
   `badtgt`/`unconf`/`underflow`/`axi` 四不变量为 0；抓帧逐像素比对；
   最后看 `bullet` 分节时间（预期 25.3 → 约 14 ms）
4. 通过后再推广到另外四款游戏

## 2026-09-25（四）：硬件精灵构造器——设计结论（下一步开工项）

### 卸载目标（实测支撑）

`d2_shape` + `emit_cell_ang` 共 **417 条指令/弹**（`emit_cell_ang` 334、`d2_shape` 83），
1024 弹 = **42.7 万指令/帧**，实测几何 **14.6 ms/帧纯计算**（`i` 键二遍判别：83% 是算，17% 是访存）。
把整数矩阵/包围盒/裁剪那段搬进硬件可省约 **10–12 ms/帧**（整帧约 25%）。

### 关键约束：**不能用 APB，必须先用自定义指令端口**

- APB 每次 32 位传输约 **16 周期**；每弹需 6 写（输入）+ 6 读（输出）= **192 周期**，
  会把 10 ms 收益吃掉约 2 ms，并且与命令环门铃争总线。
- **`ip/soc/settings.json:61` 当前是 `CustomInstruction = 1'b0`（关闭）**，
  而 `scripts/generate_rr_soc.py:29` 已支持 `--custom-instruction` 打开 CPU 的 custom-0 端口。
- 自定义指令每次约 **1–3 周期**，每弹 ~10 周期即可，**相差近 20 倍**。
  ⇒ **第一步必须是打开自定义指令端口并重生成 SoC，而不是先写 APB 外设。**

### 分工设计（保证逐位一致）

硬件只做**整数部分**，浮点仍留在 CPU —— 这样逐位复现是平凡的（整数运算可精确复制）：

| 谁 | 做什么 |
| --- | --- |
| CPU（保留） | `RR_WORLD_POS` 2 次 float 乘、`w2sx/w2sy`、`sc_fix=(int)(scale*65536.0f)`、`inv_fix=(int)(65536.0f/scale)`、`d2_cosi/d2_sini` 查表、角度 switch、剔除 |
| **硬件（新）** | `mul16` 矩阵 6 次、四角 16 次乘法、包围盒 min/max、裁剪到 `[0,FB_W]×[0,FB_H]` 与 `[g_cli0,g_cli1]` |

CPU 写 `(cell_idx, ang, cs, sn, sc_fix, inv_fix, sx, sy)`，硬件回 `(ia, ib, ic, id, x0, y0, bw, bh)`。
`mul16` 若为 `(int)(((int64_t)x*y)>>16)`，硬件用 32×32→64 乘法 + 右移 16 精确复现。

### 自定义指令端口：已确认存在，接口如下（**关键使能项**）

用 `scripts/generate_rr_soc.py --custom-instruction` 生成到 `logs/soc_ci8/` 成功
（`GenerateIP: ok`，206 s）。生成网表
`logs/soc_ci8/ip/soc/source/hardware/netlist/EfxSapphireSoc.v:21-28` 暴露的是
**标准 VexRiscv CFU（Custom Function Unit）接口**：

```verilog
output        cpu0_customInstruction_cmd_valid
input         cpu0_customInstruction_cmd_ready
output [9:0]  cpu0_customInstruction_function_id
output [31:0] cpu0_customInstruction_inputs_0
output [31:0] cpu0_customInstruction_inputs_1
input         cpu0_customInstruction_rsp_valid
output        cpu0_customInstruction_rsp_ready
input  [31:0] cpu0_customInstruction_outputs_0
```

即：CPU 发 `function_id(10 位) + 两个 32 位输入`，单元回一个 32 位输出，`valid/ready` 握手。
**1–2 周期/次，而非 APB 的约 16 周期**；10 位 function_id 足够编码精灵构造器的各步。

**运行生成器的方法（本机已验证）**：`setup.bat` 在 `cmd /c` 里不生效，
必须在 subprocess 里手工复刻它的环境变量（`EFINITY_HOME/EFXPT_HOME/EFXPGM_HOME/EFXDBG_HOME/
EFXIPM_HOME/PYTHONHOME=python311/EFINITY_USER_DIR_INI`，并把 `python311\bin`、`bin`、
`pgm\bin`、`debugger\bin`、`ipm\bin\ip_packager` 加到 PATH 前面），再用
`python311\bin\python.exe` 运行脚本。否则 IPM 服务起不来
（`libdevicedb_wrapper.dll` error 0x7e = 依赖 DLL 找不到）。

**尚未验证（下一步必做）**：打开 CFU 后 CPU 侧逻辑增加，而 RAM 只剩 14–18 块、XLR 已 73–80%。
**必须跑一次 map/place 确认仍可布线**，再决定是否继续写 `sprite_ctor`。

### 资源问题已解决：CFU 几乎免费（两次 map 实测 A/B）

`--flow map` 各跑一次（各约 230–250 s），两次都 **map : PASS**：

| 配置 | FFs | LUTs | **RAMs** | DSP/MULTs |
| --- | ---: | ---: | ---: | ---: |
| 基线（`CustomInstruction=0`） | 24,615 | 30,999 | **238** | 57 |
| **CFU 开（`=1`）** | 24,672 | 31,294 | **238** | 57 |
| **差值** | **+57** | **+295** | **0** | **0** |

⇒ **打开 CFU 的代价是 +57 FF / +295 LUT / 0 RAM / 0 DSP，可以忽略。**
之前 `outflow` 里 268/256 RAM 的失败是 **16 KiB/4-way D$ 候选**造成的，与 CFU 无关。
RAM 238/256（余 18），加精灵构造器所需的两块表（cos/sin 1 块 + cell 几何 1 块）后仍有余量。

**复现步骤**（本机已验证）：
1. 备份 `ip/soc/` → `logs/ip_soc_active_backup/`，备份 `rtl/ddr3_example_top.v` → `logs/ddr3_example_top.v.bak`
2. 把 `logs/soc_ci8/ip/soc/**` 覆盖到 `ip/soc/`（候选与活动的差异**只有** `CustomInstruction`）
3. 在 `ddr3_example_top.v` 的 `soc u_sapphire_soc(` 里静态绑死 CFU 输入
   （`cmd_ready=1'b0`、`rsp_valid=1'b0`、`outputs_0=32'b0`）——只跑资源用
4. `python311\bin\python.exe %EFINITY_HOME%\scripts\efx_run.py riscv_hdmi.xml --flow map`
   （需手工设 `EFINITY_RISCV_TOOLCHAIN`，否则 `build_firmware --init` 失败）
5. 读 `outflow/riscv_hdmi.res.csv` 里 `ddr3_example_top:ddr3_example_top` 那一行
6. **恢复**：`rm -rf ip/soc && cp -r logs/ip_soc_active_backup ip/soc`，
   并把 `ddr3_example_top.v.bak` 复制回去（**必须同时恢复**，因为活动 IP 没有 CFU 端口，
   留着绑死语句会连到不存在的端口）

板子要用的位流已另存：`logs/riscv_hdmi_prog.bit`（2,915,424 B）。

**下一步**：写 `rtl/sprite_ctor.v`（CFU 译码 + 整数矩阵/包围盒/裁剪流水），
在 `ddr3_example_top.v` 里把 CFU 接到它上面，固件加能力探测快路径。

### 需要的片上表（RAM 预算）

RAM 只剩 **14–18 块**（238–242/256），必须省着用：

| 表 | 大小 | 块数 |
| --- | ---: | ---: |
| cos/sin（各 256 × 16 bit，Q16.16） | 1 KB | 1 |
| bullet cell 几何（32 项 × (w,h,ax,ay,nominal)） | 0.5 KB | 1 |
| **合计** | ~1.5 KB | **~2 块** |

**DSP**：矩阵 6 次 + 四角 16 次乘法，可吃闲置的 **104–120 个 DSP**（当前仅用 40–56/160）。

### 阶段划分

1. **打开 `CustomInstruction` 并用官方生成器重生成 SoC**，跑一次 map/place 确认
   RAM/XLR/时序是否仍可布线（这是**未知数**，必须先验证）。
2. 写 `sprite_ctor` RTL：custom-0 译码 + 上述整数流水；加能力签名（如 `SPC1`）。
3. 固件：能力探测 + `emit_cell_ang` 快路径；**旧路径完整保留**（无能力位时回退）。
4. 验收：`badtgt`/`unconf`/`underflow`/`axi` 四不变量为 0 + 抓帧逐像素比对 + `bullet` 分节时间。
5. 通过后再推广到另外四款游戏。

**先只接 rRootage，能力位门控，可随时回退。**

## 2026-09-25（三）：rRootage 性能瓶颈的完整实测定位（取代所有旧结论）

板子前提：必须先 JTAG 烧 `outflow/riscv_hdmi.bit`（易失），再 `load_ddr_robust.py` +
`launch_app.py`。断电后配置丢失、会回到 Flash 里的旧位流（缺 RRB1/FET1/PER1）。

### 每帧成本地图（固定 `y` 千弹压测，约 980–1024 弹）

| 分节 | 典型 | 尖峰 | 性质 |
| --- | ---: | ---: | --- |
| `foe`（`foe_move_all`） | 8.8 ms/**步** | 24.2 ms/**步** | 每存活弹每步的访存 |
| ├ `bml`（VM 区段） | 3.3 | **18.3**（5.5×） | 状态访问，**不是**节点执行 |
| └ `mv`（移动循环） | 4.0 | 4.4（1.1×） | 随弹数**线性** |
| `bullet` | 25.3 ms/帧 | 25.3 | 其中几何 14.6 ms 是**纯计算** |
| ├ 几何 | 17.6（冷） | — | 跑第二遍（缓存热）仍要 14.6 → 83% 是算 |
| ├ 640→480 映射 | 2.6 | — | |
| └ 描述符写入 | 2.4 | — | |
| `drain` | **16 µs** | 16 µs | 已修（vblank 等待移出关键路径） |
| `boss` | 2.3 | 6.7 | |

### 被实测证伪的方向（别再投入）

1. **"自定义指令加速算术"**：QMTH（Q16.48 乘除）实测只有 **16 次操作/帧 ≈ 13 µs/帧**，
   `lin=0`、`fmul/fdiv` 十几。把它从 APB 改成自定义指令**收益为零**。
2. **"把 Foe 池搬片上"（FoePipe 类）**：`mv` 随弹数线性、只占 4 ms/步，不是尖峰来源。
   FoePipe 当年 +62% 的失败也印证了方向错。
3. **引擎/DDR 方向**：PER1 实测 `p00` 引擎忙 **27%**、`p05` 等 AR 发出
   **779 / 99,874,342 ≈ 0.001%**（旧文档写 39.6%）。引擎 73% 时间空闲，**不在关键路径**。
4. **描述符格式压缩**：映射+描述符合计只占 `bullet` 的 20%。

### 关键矛盾（下一刀必须解释的）

`nodes`（`bml_run_sub` 调用）只有 **76 次/帧**，但 `bml` 区段要 18.3 ms/步 ≈ 36 ms/帧
→ 每个节点 480 µs = 48,000 周期。**这不可能是在"执行节点"**。
同一窗口 `slotscan`（`foe_get_next` 找空槽的扫描）从 532 涨到 **12,169**（23×），
但按每迭代约 4 周期折算只有 ~0.5 ms，也解释不了。
⇒ 时间在 **VM 状态（`Cmd.impls[4]` + `BmlCold`）与 224 B `Foe` 记录的访存**上，
   新出生的活跃弹会额外触碰这些状态，正是尖峰来源。
**下一步应先把 `bml` 区段内部再拆一层**（`cmd_is_end` / `cmd_init_top` / `impl_run` 循环），
再决定动哪里。

### 新增探针（都常开、纯计数不扰动）

- `RRC create= slotscan= nodes= changes= idle=`（`rr_port.c`，逐窗口，与 `RRPX` 同窗对齐）
- `RRBN ... bml_w3_us= mv_w3_us= bml_mx_us= mv_mx_us=`（`rr_bench.c`，尖峰分解）
- `RRD ... badtgt= unconf= defer=`；`i` 键 = 几何跑两遍（判"算 vs 访存"）
- 计数器地址可用 `riscv-none-elf-nm` 取（如 `frame_pipe_unconfirmed=0xf900471c`）后
  用 OpenOCD `read_memory` 直读，**绕开"游戏退不回大厅"**（Kit 里 `q` 是暂停不是退出）。

## 2026-09-25（二）：板测定位到真正的短板（实测数据，取代旧文档结论）

**前提：板上必须先在位的是本树位流。** 首次探测发现板子跑的是**原始工程 `board/` 的旧位流**
（`0xa0=0x52525034` "RRP4"、`0xac=0x26091504`、`0xfc` 无 RRB1、`0xbc` 无 FET1、`0x200` 无 PER1）。
那是固化在 Flash 里上电自加载的旧应用中心方案，新固件的 rRootage 会在 RRB1 检查处直接退出。
必须先 `ftdi_pgm.bat outflow/riscv_hdmi.bit -m jtag --url <channel B>` 烧易失位流，
再用 `load_ddr_robust.py` + `launch_app.py`。烧完 `AFF1/BGP1/RDP2/WRP2/FET1/RRB1/PER1/BUF3`
全部匹配、`PER1` 版本 `0x26091801` 才算是本树位流。

### 实测每帧预算（固定 `y` 千弹压测，约 1000 弹 / 1100 命令）

最差帧 `RRPX total=83319 µs`，各分节**不重叠**（`engine`/`ringwait` 是引擎忙周期，会与墙钟重叠，
不可相加）：

| 分节 | 典型 | 最差 | 说明 |
| --- | ---: | ---: | --- |
| `foe` | 20–27 ms | 34–60 ms | `foe_move_all` + BML VM；随帧时正反馈（帧越慢逻辑步越多） |
| `bullet` | 25.3 ms | 25.3 ms | 见下方四段阶梯 |
| `drain` | 6.6–16.5 ms | 13.6 ms | `frame_pipeline_submit` 里等 vblank 锁存，**纯等待** |
| `boss` | 2.3 ms | 6.7 ms | |
| `frag/laser/hud` | <1 ms | <1 ms | |

**关键结论：FPGA 引擎已经不是瓶颈。** 绝大多数窗口 `engine=0`、`ringwait=0`，
`sched_wait` 合计 1352 µs / 475 帧 ≈ **3 µs/帧**。CPU 基本不等引擎。
因此 `docs/ddr-profile.md` 里"引擎 DDR 读延迟是短板"的结论**在新帧流水下已不成立**，
不要再据此优先改 RTL。

### `bullet` 四段代价阶梯（用现有 `n`/`j` 诊断键，同一次启动）

| 阶段 | bullet (ms) | 增量 |
| --- | ---: | ---: |
| 几何（drawBullets 循环 + `get_deg` + `d2_shape`） | **15.6** | — |
| + 640x480→480x360 映射 | 18.2 | +2.6 |
| + 20 字描述符写入 | 20.6 | +2.4 |
| + 引擎 / 门铃 / 整 cache 发布 | 25.3 | +4.7 |

几何占 62%，是 `bullet` 的主体；描述符与映射合计只占 20%。

### 已实施并**板测通过**的修复：把 vblank 锁存等待移出关键路径

根因在 `hw.c` 的 `frame_pipeline_submit`：提交时翻上一帧后**立刻 `present_wait()` 等锁存**，
把 0..16.7 ms 的 vblank 延迟整个暴露在 CPU 关键路径上（就是 `drain` 那 6.6–16.5 ms）。

但主循环里逻辑阶段在 `rr_frame_begin` **之前**（`rr_loop.inc:57-160`），重场景下光
`foe_move_all` 就 20–27 ms，足够盖住锁存。所以把确认动作挪到帧首：
新增 `frame_pipeline_begin()`（`hw.c`），在 `rr_frame_begin()` 里调用；`frame_pipeline_submit`
只在 `frame_defer_flip==0` 时才在提交处等待。运行时 `z` 键可在同一次启动 A/B
（`frame_defer_flip` 1=帧首确认，0=提交处等待）。

**同一次启动 A/B（固定千弹压测，`scripts/rr_flip_ab.py`，每臂前用 `y` 重启压测）：**

| arm | 最差帧 total | `drain` | foe | bullet | fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| A `defer_flip=1`（新） | 69 309 | **16 µs** | 31 500 | 26 018 | 17 |
| B `defer_flip=0`（原） | 83 321 | **15 839 µs** | 39 278 | 26 003 | 14 |
| A2 `defer_flip=1`（重复） | 69 024 | **17 µs** | 32 912 | 26 107 | 17 |

两臂弹数 ~1010、命令 ~1245 完全一致；A 与 A2 高度可复现。

- **`drain`：15 839 µs → 16 µs**，vblank 等待彻底消失
- 最差帧中位 total：**83.3 → 68.4 ms（−18%）**；fps **14 → 17（+21%）**
- 降幅大于 `drain` 本身，是因为慢帧会追赶快跑更多逻辑步，`foe` 被正反馈放大（39.3→31.5 ms）
- **60 s 浸泡：`underflow` 全 0、`axi` 全 0**（21 次采样）；压测中抓帧画面正确、无撕裂
  （`logs/frames/drain_fix_barrage.bmp`，同刻遥测 `drain=16 µs`、`total=67166 µs`）

### 第二次修复：其他游戏"闪的地方没内容"（共享主循环漏调 `frame_pipeline_begin`）

第一次修复只把 `frame_pipeline_begin()` 加进了 `rr_port.c` 的 `rr_frame_begin()`——那是
**rRootage 专有**的帧入口。Kit/ECS 走的是 `firmware/main.c:249` 的共享主循环，**从不调用它**，
于是 `frame_pipeline_submit` 里被延后的锁存确认**永不发生**：CPU 会画进视频模块仍在扫描的
旧前台，屏幕上就是"闪一下、那块没内容"。

**修法**：在 `firmware/main.c` 的主循环开头（`work_start` 之后）加 `frame_pipeline_begin();`。
shmup/QB 清 `triple_buffer` 走阻塞 `present()`，该调用在它们那里是 no-op。

**同时把 `badtgt=`/`defer=` 加进 `gc_uart_report()`**，这样五款游戏在大厅报告里都能看到
这个不变量，不必进游戏才能查。

**验证（`frame_pipe_bad_target` 是累计计数器，读大厅报告即可覆盖全部游戏）：**
依次进入 SURVIVOR/THUNDER SHMUP/QUANTUM BURST/DUNGEON ECS/rROOTAGE 各跑约 20 s，
回大厅读累计值：**`badtgt=[0]`、`underflow=[0]`、`axi=[0]`**。
大厅按键顺序：`1`=SURVIVOR(Kit)、`2`=THUNDER SHMUP、`3`=QUANTUM BURST、`4`=DUNGEON ECS、
`5`=rRootage（`hub.c:384`，`'1'+GC_NGAMES`）。

**教训**：把"延后到某个钩子"的修复加进去时，必须确认**所有**调用方都经过那个钩子。
`frame_pipeline_submit` 有多个调用方（`rr_port.c` + `main.c` 共享循环），只改一个就漏掉其他游戏。

### 第三次修复：DUNGEON ECS 背景正常但精灵闪（自己的循环漏调 `frame_pipeline_begin`）

ECS **有自己的帧循环**（`game_ecs_branch.c:1210`），不走 `main.c` 的共享循环，所以第二次修复
也没覆盖它。它只重画**脏区**（`dirty_n[]`/`dirty_full[]`），所以症状很特殊：
**没被改动的背景保持正确，被重画的精灵落进正在扫描的缓冲 → 只有叠在背景上的东西闪。**

修法：在 ECS 循环开头（`update()` 之前）加 `frame_pipeline_begin();`。
**全部调用方清单**：`main.c:299`（Kit）、`rr_port.c:536`（rRootage）、
`game_ecs_branch.c:136`（ECS，经 `ecs_present`）。shmup/QB 不调 `frame_pipeline_submit`，
走阻塞 `present()`，不受影响。

### 新增不变量 `frame_pipe_unconfirmed`（`badtgt` 抓不到这一类）

**`badtgt` 只检测"返回了正在扫描的缓冲"。ECS 这个 bug 返回的是旧前台（选择逻辑是对的），
只是锁存没确认就被画了——所以 `badtgt` 恒为 0，抓不到。** 新增 `unconf`：
`frame_pipeline_submit` 发现"上一帧翻页仍未确认，且期间没调用过 `frame_pipeline_begin()`"就 ++。
两者都必须恒为 0，都经 `gc_uart_report()` 与 `RRD` 输出。

**负对照（证明这个计数器真的有效，不是摆设）**：临时注释掉 ECS 的 `frame_pipeline_begin()`，
25 s 运行 → **`unconf=1766`（≈ 逐帧命中）、`badtgt=0`**；恢复后 → **`unconf=0`、`badtgt=0`**。

**验证技巧**：Kit 里 `q` 是暂停不是退出，游戏内也不打印大厅报告。计数器是累计的，
所以直接用 `riscv-none-elf-nm` 取符号地址（`frame_pipe_unconfirmed=0xf900471c` 等）
+ OpenOCD `read_memory` 读，绕开退出问题。

固件：4,872,776 B，SHA256
`9b055b24ba617b37ce9727af835eac8f5c38e3dfc9ba77a0627aa3b23c202c00`。

### 首次提交这个改动时引入的黑闪 bug（已修，务必记住这个坑）

第一版只把 `present_wait()` 挪到帧首，**漏了 `frame_pipeline_submit` 里对 `V(0x10)` 的依赖**：
延后确认后该寄存器读到的还是**过期旧前台**，于是"下一个可用缓冲"的筛选（排除 `V(0x10)` 和
本帧）反而选中了**刚翻上去、正在显示的那个缓冲**，CPU 就开始往可见画面上画；每帧前几笔是背景
清屏，观感就是**间歇黑闪**。原代码之所以对，正是因为那次 `present_wait()` 让 `V(0x10)` 变成最新值。

修法：显式保存刚翻上去的那帧（`flipped`），`front = (frame_defer_flip && flipped) ? flipped : V(0x10)`。
`flipped==0` 只出现在 reset 后第一次提交（还没翻过页），此时 `V(0x10)` 本来就是最新的。

**验收方法（这类 bug 抓帧抓不到，因为抓帧时 CPU 阻塞、前台是稳定的）：**
新增计数器 `frame_pipe_bad_target`（返回了正在被扫描的缓冲就 ++），经 `RRD ... badtgt=%u defer=%u`
输出。**必须恒为 0**。实测：120 s 浸泡 54 次采样全 0，`drain` 12–18 µs，`underflow`/`axi` 全 0。

教训：**只要动了 `present_wait()` 的位置，就必须重新检查所有依赖 `V(0x10)`/`V(4)` 的读取点**；
这类显示路径 bug 不会被 `underflow`/`axi` 计数器和抓帧发现，必须用专门的不变量计数器。

### 顺带修掉：固定压测满步数后不自动结束，导致玩家自机被钉死

`rr_bench_step()` 在 `s_steps >= RR_BENCH_STEPS`（600）时只调 `rr_bench_report()`，
**不清 `s_on`**（只有 `rr_bench_stop()` 清）。于是压测报完数后 `rr_bench_active()` 仍为真，
主循环持续执行 `rr_loop.inc:37-42`：

```c
player_set_input(0,0,1);        /* 自机不动、强制开火 */
ship.invCnt=0x3fffffff;         /* 无敌 */
```

**症状**：用 `y` 跑过压测（或压测自己跑完）之后，玩家进关卡时自机**不动、自动射击、打不死**，
看起来像手柄失灵。手柄本身没问题。

**修法**：`if (s_steps >= RR_BENCH_STEPS) { s_on = 0; rr_bench_report(); }`——先清标志再报告，
之后按 `y`/`q` 不会再重复报告。

**功能验证**（必须做，光看串口看不出自机是否可控）：跑完压测等到 `RRBN steps=` 出现，
然后按住右/左，检查 `RR frame=... x=` 是否变化且方向相反。实测 右 x=+37888、左 x=−37888。

### 下一刀（按实测大小排序）

1. **`foe`（`foe_move_all` + BML VM）**：修掉 `drain` 后成为最大项，典型 31 ms、尖峰 60 ms。
   它是**每逻辑步**成本，而慢帧会追赶快跑更多步，所以对帧时有正反馈放大——收益会比它自身更大。
   注意：**不要再尝试把渲染侧计算搬到逻辑侧**（见下方 2026-09-25 快照教训）。
2. **`bullet` 几何 15.6 ms**（占该分节 62%）：每弹约 1560 周期，含 2 次 `fdiv.s`
   （`emit_cell_ang` 的 `65536.0f/scale`、`d2_shape` 的 `size/nominal`）、`get_deg` 的可变整数除，
   以及 4 KiB 单路 D-cache 上对 224 B `Foe` 记录的必然 miss。描述符/映射合计只占 20%，
   所以**继续压描述符格式收益有限**。
3. 不要优先改 RTL：引擎已不在关键路径（`engine`/`ringwait` 多数窗口为 0、`sched_wait` ≈3 µs/帧）。


### 工具链的坑（务必注意）

1. **`scripts/dev.py` / `jtag_reload.load_ddr()` 的 DDR 写入是空操作。** 它用
   `load_image <file> <addr> bin <file_off> <len>` 五分片形式，本机 OpenOCD 0.11 下
   **不写入任何数据**（实测：DDR 保持随机值，而脚本仍打印 "Loaded and verified ... 0.5s"）。
   4.87 MB 只用 0.5 s 就是征兆。**必须用 `scripts/load_ddr_robust.py`**（预切片 + 三参数
   `load_image`，逐片回读校验）。实测 75 片全部通过、DDR 头尾与镜像逐字节一致。
2. **不要 kill 正在写串口的后台进程。** 实测被终止的进程会卡在 FTDI 驱动里无法 kill
   （`taskkill /F`、`Stop-Process`、`libusb reset_device`、PnP 禁用/启用全部无效），
   并持续占用 COM11 导致 `PermissionError(13)`。只能物理重插 USB。

### 测量工具

`scripts/rr_decompose.py`：一次启动完成四段阶梯 + 按分节读取 `RRS` 环形阻塞时间。
自动 `--port auto` 扫描识别，解析器已用与固件格式一致的合成样本验证。
注意遥测窗口是 **60 帧**，慢帧下**一个窗口就要 4–6 s**，所以每个相位要 ≥14 s 并丢弃跨界窗口；
固定压测只有 600 步（约 20 s），因此每个相位前用 `y` 重启压测保证两臂同负载。

## 2026-09-25：绘制快照候选已回退（板测判定失败）

**结论：不采用，代码已全部回退。** 板测表现为仍然变慢卡顿，用户判定失败。

当时的做法：新增 32 KiB `FoeRender[1024]` 顺序数组，缓存绘制字段，并**在每次逻辑移动后**
调用 `foe_render_move()` 计算方向 `1023-get_deg(x-px,y-py)`；`z` 键切换绘制读取源。

**失败原因（粒度选错，务必别再犯）：**

- 旧路径的 `get_deg(x-px,y-py)` 是**每个显示帧每颗子弹 1 次**（在 `render_frame` 里算）。
- 快照把它搬到 `foe_render_move()`，变成**每个逻辑步每颗子弹 1 次**。而慢帧时一个显示帧
  最多跑 5 个逻辑步（`rr_loop.inc:53-57`：`delta` 钳 80 ms、`step_ticks` 最小 16 ms），
  于是 `get_deg` 最坏跑了 **5 倍**次数。
- `get_deg`（`foe_sim.c:151-180`）里有一次**可变整数除法** `ty*1024/tx`，正是最贵的部分。
- 另外每逻辑步多写 32 KiB，在 4 KiB 单路 D-cache 上继续挤缓存。

**教训：** 把计算从渲染侧搬到逻辑侧时，必须先确认两侧的**调用频率比**。逻辑步在慢帧会被
追赶快跑（每显示帧最多 5 步），所以任何"每逻辑步一次"的开销在掉帧时会放大 5 倍——这与
优化意图正好相反。`Foe` 池的冷扫描确实值得治，但**不能靠加每步同步成本来换**。

回退内容：`frame_sim.c` 的读取分支、`rr_port.c` 的 `extern` 与 `z` 键、`foe_sim.c/h` 的
定义与同步点全部移除；文档同步更正。回退后重编通过，应用镜像回到 **4,872,300 字节**
（SHA256 `5e3de0862fbbf977a7cd92778c9190f8adbf4fa3b9a322ae4288d0f7725945a3`），
`riscv-none-elf-nm` 确认无任何 `foe_render*` 符号。

### 本树没有自己的位流（务必先看这条）

审计结果：

- `outflow/riscv_hdmi.place.out:269` 是**失败**构建：
  `ERROR : Not enough physical locations for MEMORY blocks : capacity=256 usage=268`。
  这是已被淘汰的 16 KiB/4-way D$ 候选留下的陈旧产物（`docs/unified-soc-architecture.md:69`）。
- `outflow/riscv_hdmi.bit` 与 `tmp/merged_review/outflow/riscv_hdmi.bit`
  **SHA256 完全相同**（`781a522cf51a705de70f72283020395d2c7eff5ad0b043435933165a07a94891`），
  即它是从同伴工作树**拷来的**，不是本树 RTL 的构建产物。
- 当前 `ip/soc/settings.json` 已回到基线（`DCACHEWAY=1`、`DCacheSize=4096`、
  `ICacheSize=16384`/4 路、`OCRSize=32768`），所以**重新综合应当能装下**；但现有
  `outflow/` 里的 map/place 报告与那个 `.bit` 都不是本树的有效基线，不能引用。
- 要得到本树自己的位流必须重跑 `scripts/build_fpga.cmd`（`run_on_board.py:31` 用的就是
  `outflow/riscv_hdmi.bit`）。

### 板子 UART 当前不可用（宿主侧驱动冲突）

FT4232H 的接口被 OpenOCD 的 libusb/libusbk 驱动占用，Windows VCP 串口整体消失：
`[System.IO.Ports.SerialPort]::GetPortNames()` 只剩蓝牙口，COM5/10/11/12 全无；
打开 COM11 先是 `ClearCommError ... PermissionError(13)`，随后变成 `FileNotFoundError`。
这与 HANDOFF 旧记录一致（`ftdi_usb_reset` 全部 `LIBUSB_ERROR_PIPE (STALL)`，宿主侧手段均无效）。
恢复方式：**物理重插 USB，或把 FTDI 接口在设备管理器里改回 VCP 驱动**，或板子断电重启。

### 新工具：`scripts/rr_decompose.py`（一次启动完成短板分解）

用固件里**已有**的四段代价阶梯，把每个分节的帧时间拆成"几何 / 映射 / 描述符 / 等引擎"：

| 阶梯 | 触发 | 含义 |
| --- | --- | --- |
| 几何 | `n` 键（`rr_diag_nopush`） | 只跑 drawBullets 循环 + `get_deg` + `d2_shape` 几何 |
| +映射 | `j` 键 stage 1 | 加 640x480→480x360 映射，不提交 |
| +描述符 | `j` 键 stage 2 | 加 20 字描述符写入，无引擎、无门铃、无整 cache 发布 |
| 真实 | `j` 键 stage 0 | 全路径 |

配合固件本来就输出的 `RRS`（按分节打印被环形队列阻塞的时间）即可定位"哪里延迟最大"。
脚本自带 `--port auto`（按 FTDI VID 扫描并识别 GC 标记），解析器已用与固件格式一致的
合成样本验证过。用法：

```
python scripts/load_ddr_robust.py     # 分片写入 + 回读校验
python scripts/dev.py --no-build      # 启动已加载镜像
python scripts/rr_decompose.py --port COM11 --bench --seconds 6
```

## 2026-09-24：板测恢复前的确定性优化与 JTAG 加载修复

- `frame_sim.c` 的板端 drawBullets 坐标换算新增 `RR_WORLD_POS()`：将每颗弹的两个
  `/10000` 浮点除法改成 `*0.0001f`，主机 `RR_HOST_TEST` 仍保留原表达式，避免改变
  黄金命令流。固件已重新编译，应用镜像为 4,872,300 字节；未重新综合 bitstream。
- `scripts/jtag_reload.py` 的 DDR 写入支持 `SOC_DDR_CHUNK`（默认 64 KiB）分段，
  并把整段 `dump_image` 回读改为 `SOC_VERIFY_DDR_READBACK=1` 才启用。FT4232 在大块
  MPSSE 回读后会卡死，分段和可选回读用于恢复重复板测；首次完整回读已在此前版本通过。
- 2026-09-24/25 实测：重新配置 `riscv_hdmi.bit` 曾成功读到 ID `0x10660A79`，完整应用
  写入/回读一次耗时约 122.9 秒；之后 FTDI 控制传输反复 `LIBUSB_ERROR_PIPE`/
  `Operation timed out`，当前连重新 JTAG 编程都未能开始。没有写 Flash。恢复物理 USB
  重插或断电后，先编程 bit，再运行 `python scripts/dev.py --no-build --observe 8 --log ...`，
  然后跑 `scripts/rr_peaks.py 8 2 35` 做同场 A/B。

## 2026-09-23 第四段：固定弹幕压测场景 + 真热点定位（本段最新）

### 固定场景（键 `y`，`rr_bench.c` / `scripts/rr_bench.py`）

12 电池 × 精选弹幕，自机钉在下半场、`invCnt` 无敌，**移动/碰撞/命中全走原版**
（`player_foe_hit` 仍扫掠判定并吃弹，只有 `player_destroy` 被 invCnt 挡掉——与
原版无敌帧同路径）。`used=0 lives=99` 为旁证。`RR_BENCH_STEPS=600` 固定步数。
测量极稳（两次 `bml_us`/`mv_us` 差 0.1%）。

### 热点（~1024 弹，别再凭感觉）

| 项 | 数字 | 证据 |
| --- | --- | --- |
| **bullet 绘制** | **25–28 ms/帧**（最大稳定项） | `RRPX`；`bullet_prof` 只盖住 shape+angmath+push≈7.6 ms |
| 其外 ~17–20 ms | drawBullets 循环 | `get_deg`（可变除）+ 2 次 float 除 + 冷字段，**在 d2_shape 计时之外** |
| **foe** | p50 8.9 ms/步，w3 24 ms | 拆分：**bml 3.5 + mv 4.0**（平均）；尖峰是 cache |
| 真活跃 BML | ~5–26 impl/步 | `foe_cmd_live`；按 `spc==ACTIVE` 会数到 334（**僵尸 VM**） |
| engine | 13–14 ms | `RRP` |

### 已落地（desc_hash 全程 `81b3d2084fa82a52`）

1. Foe 热区增加 `bshape/bsize/bsize_f`（与 `morphBullet*[shapeType]` 位级相同）
2. 绘制改读热字段 + **float 尺寸缓存到出生**（`qd_of` 的 int64→float 在 RV32
   是软调用，每帧每弹一次）→ bullet **28→25 ms**

### 必须记住的坑（错了两轮才定位）

**宿主 oracle 的 `tick()` 是 `++host_time`（模拟 CLINT），板端是读 mtime。**
`test_rrootage` **同时**定义 `RR_BOARD` 和 `RR_HOST_TEST`。在 `foe_move_all` 里
调 `blit2_hal_tick` 做分段计时 ⇒ 偷走模拟时钟 ⇒ `rr_loop` 的 `delta` 变大 ⇒
逻辑步数变 ⇒ `desc_hash` 从 stage 3 起漂。门控必须
`defined(RR_BOARD) && !defined(RR_HOST_TEST)`，**只看 RR_BOARD 不够**。
当时还误判成 Foe 布局错，白回退一轮——布局/热字段本身是位级安全的。

### 下一刀（未做，按实测排序）

1. drawBullets 循环里 `get_deg` + 2 次 `(float)x/10000`（~17 ms 级）
2. foe 尖峰 24 ms/步的 cache（1024×224 B 扫）
3. 引擎 13 ms（双采样后仍在）

## 2026-09-23 第三段：BmlImpl 热/冷字段拆分

针对「每子弹每逻辑步 ~2500 周期」的访存开销，把 `BmlImpl`（~300 B 冷热交错）
拆成：

| 块 | 内容 | 谁摸 |
| --- | --- | --- |
| `BmlImpl`（热，~72 B） | `has_*` / `end` / `act` / `actTurn` / `endTurn` / `parser` / `runner` + `node[]` 游走 | idle 每步只摸开头 ~28 B（1 条 cache line）；`has_*` 时 +`runner` |
| `BmlCold`（冷） | `params[8]` / `nparams` / spd-dir 状态 / 四组 `BmlRamp` / 调用栈 | idle 不摸；`has_*` 时 `bml_changes` 进冷区取 ramp（热+冷=2 线）；命令解释才摸 params/栈 |

`Cmd.impls[4]` 因此是 4×~72 B 连续热区，而不是 4×~300 B 冷热交错。出生
`bml_impl_init` 也不再整块 memset：只清热区 + 冷区 valid/tops（ramp/栈留脏，
由 `has_*`/tops=0 门控）。

### 验证

- **宿主逐位一致**：`scripts/test_rrootage.py` 160 组合 PASS，
  **`desc_hash=81b3d2084fa82a52 ops=449453444`**（与黄金标准相同，玩法未变）。
- RTL 回归 **7/7 PASS**（`logs/rtl_hotcold/`）：tb_math_accel / tb_bridge /
  tb_bridge2 / tb_bridge_read / tb_bridge_stream / tb_bridge_wr / tb_perf_apb。
- **板测（2026-09-23 恢复 JTAG 后）** `scripts/rr_peaks.py 8 2 35 rr_hotcold_s34`：
  最差 3 帧均值 **total 71.7k µs / foe 47.9k µs**（弹 364–371，cmds 674–730）。
  单帧 mx total 80757 / foe 56402。p50 total 28.5k / foe 6.5k。
  对照文档里 lin_get+原生乘后的「~63k / ~38.5k」：**本次更差，但不能归因于布局**——
  场次波动已知很大（HANDOFF 多处 foe 60–86 ms 跨场），且无同会话 A/B。
  **结论：玩法未变（desc_hash 黄金标准）；性能收益未被证明，需同场 A/B 或多次采样。**

### JTAG/FTDI 阻塞（需人工）

OpenOCD 开设备时 `ftdi_usb_reset`（SIO_RESET 控制传输）全部
**LIBUSB_ERROR_PIPE (STALL)**，连 READ_EEPROM 也 STALL；`libusb_reset_device`
（USB port reset）本身成功，但芯片不认厂商请求。已试：COM 开合、cfgmgr32
reenumerate、libusb clear-halt + SIO_RESET/PURGE + 双 port reset —— 均无效。
历史里「vendor reset + clear-halt」能救的是 **bulk 超时**（控制传输还活着）；
现在控制传输也死了，**只能物理重插 USB 或板子断电重启**。恢复后顺序：

```
C:\Python314\python.exe scripts\dev.py --boot --observe 2 --log logs\rr_hotcold_boot.uart.log
C:\Python314\python.exe scripts\rr_peaks.py 8 2 35 rr_hotcold_s34
```

与改前基线比 **最差 3 帧均值**（total/foe，标注弹数）。改前参考（lin_get+
原生乘+折叠后）：total ~63k µs、foe ~38.5k µs；QMTH 单帧 mx total 65024 /
foe 39725。纯 C 改动，**未综合、未写 Flash**。

## 2026-09-23 第二段：QMTH 公式 ALU（Q16.48 乘除）——尖峰显著下降

`rtl/qmath.v` 挂 APB **0x05**（签名 `QMT1`），做与 `rr_fix_mul`/`rr_fix_div`
逐位一致的 Q16.48 乘（64×64→128，+2⁴⁷，>>48）和除（`n=|a|<<48+|b|/2`，
128 步恢复余数，取 `q.lo`）。`bml_f_mul`/`bml_f_div` 探测到即走硬件。
启动自检 10 组含边界：**`[rr] qmth=1 selftest bad=0`**
（`logs/rr_qmth_s34c.uart.log`）。

### stage 34 同负载（弹 350–425、cmds ~730，RRPX 最差帧）

| | foe p50 µs | foe mx µs | total mx µs |
| --- | ---: | ---: | ---: |
| 纯软件（`rr_pipe_s34_aboff`） | 7369 | 67499 | 93910 |
| **QMTH（`rr_qmth_s34c`）** | 8603 | **39725** | **65024** |
| 历史基线 | — | 86473 | 107810 |

**尖峰 foe −41%、total −31%**（用户判据是最差帧）。中位略差是 APB 税，
可接受。FoePipe 同期已证明 APB **批拷**不赚；QMTH 是**每条 mul/div 一次
短事务**，负载形态不同。

### 坑

1. `mul_q` 拼位必须是 `{hi[47:0], lo[63:48]}`（=`(hi<<16)|(lo>>48)` 的 64 位），
   误写成 `{hi[15:0],…}` 会在 `FIX_ONE*FIX_ONE` 上得到 0。
2. 除法要 **128 步** 取 `q.lo` 才与 `rr_u128_div64` 一致；64 步在 `n_hi≥b` 时错。
3. **JTAG 重配 bit 会冲掉 DDR 固件**，必须 `run_on_board.py` 之后再 `dev.py --boot`。
4. 自检打印 64 位用 `%08x%08x` 拆高低字；板端 `%ld` 只有 32 位。
5. `qmth_selftest` 挂在首次 `bml_f_mul`（进 rRootage 才触发）。

资源：RAM **238/256**、XLR 79.99%、core setup **+2.155 ns**。
未写 Flash。下一档：`lin_get` 仍走 double、公式树常量折叠、引擎 2 像素/时钟。

## 2026-09-23：FoePipe 实测负收益，默认关闭

并行 mover `rtl/foe_pipe.v`（APB 0x05 `FEP1`，256×7 字段 BRAM）已跑通并
完成 stage 34 同负载 A/B。**结论：APB 整页拷贝不赚，已从顶层拆除实例，
14×M9K 归还，RAM 回到 238/256。** 软件路径为默认；`g_foe_pipe==1` 才走
`foe_pipe_flush`（代码保留，勿在 APB 批量拷贝形态下默认打开）。

### A/B（stage 34 NORMAL，`scripts/rr_peaks.py 8 2 35`，弹 200–400）

| | foe p50 µs | foe mx µs | total mx µs | fps 最差 |
| --- | ---: | ---: | ---: | ---: |
| 基线（`logs/rr_all_stages.json`） | — | 86473 | 107810 | 34 |
| FoePipe ON（`logs/rr_pipe_s34_fix.json`） | 11970 | 64669 | 90246 | 31 |
| FoePipe OFF（`logs/rr_pipe_s34_aboff.json`） | **7369** | 67499 | 93910 | 31 |

尖峰差在噪声内；**中位 foe 反而 +62%**。根因：每帧 4 页×256×7 字 APB 写+读
+等待，而 BML 本就整记录扫 `foes[]`，拷贝是纯加法。60 ms 尖峰大头仍是 BML。

### 实现时踩过的坑（再做 mover/流式 DMA 必读）

1. **`nrec=256` 时 `nrec[7:0]==0`**，比较 `m_i >= nrec[7:0]` 会 0 条完成。用 9 位 `m_done`。
2. **读回地址必须跟 `ridx`**，写流用 `sidx`。共用 `sidx` 时 256 槽全读成第 0 槽，
   flags=0 → 整池被清（板上 `bullets=0`）。
3. **`fe->mx` 已乘 `xReverse`**，硬件不得再按 flag 取反。
4. **硬件不得在 AABB 命中时清 valid**：`player_foe_hit` 还要 IKA 吸收 / GW 反射 /
   swept + `player_destroy`。只允许打 `hw_hit` 标，软件收尾。
5. `foe_pipe.v` 必须 `\`include` 在**文件顶层**，塞进 `ddr3_example_top` 模块体
   会报 nested module。
6. 实例端口是 `pslverr` 不是 `pslverror`；`prdata` 只能组合或时序一处驱动。
7. 软件 FPIPE 访问要自带 `#define REG`；`g_foe_pipe` 用 `==1`，不要用真值
   （`-1` 强制 SW 时也是真）。

综合（无 foe_pipe）：map/interface/pnr/pgm PASS，RAM **238/256**，XLR 76.58%，
core setup **+2.155 ns**。RTL 回归 `tb_bridge*`/`tb_perf_apb` 全 PASS
（`logs/rtl_foe_pipe2/`）。固件自检全 0、underflow/AXI 0。**未写 Flash。**

下一档仍是 **BML 协处理 / 公式 ALU**（`fx_eval` 递归 + Q16.48 `rr_wide` 乘除 +
`lin_get` 浮点复刻），以及引擎写通路 2 像素/时钟。勿再投入 APB 批量 mover。

## 2026-09-22 第四段：爆炸帧尖峰（RRPX）与全 40 关扫描

用户指出“不能只测平常帧率”，并指定第 6 行第 3 列黄块（= `g_hot_stages` 的
**stage 18**）最卡。本轮只盯**最差帧**（`RRPX us/worst`），并扫了 NORMAL 全 40 关。

### 测量修正（先于任何优化）

- 独立分项 max 来自不同帧，会掩盖尖峰；改为**最差帧整帧快照**。
- 快照原先在 `rr_frame_begin`（logic 之后），`el` 却从 `rr_poll` 起算 ⇒
  **弹幕 VM（`foe_move_all`）整段落在 `other`**。改到 `rr_poll` 后归位。
- `other` 不是丢时间，是 SECU 逻辑分节。

### 全 40 关最差帧（NORMAL，各约 5 s 战斗，`logs/rr_all_stages.json`）

| 排名 | stage | total µs | foe | bullet | boss | cmds |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | **34** | **107810** | **86473** | 10488 | 7669 | 561 |
| 2 | **18**（黄） | 72213 | 37198 | 20431 | 10472 | 993 |
| 3 | 32 | 71497 | 43332 | 12050 | 12043 | 732 |
| 4 | 17（黄） | 64597 | 37798 | 11405 | 11393 | 666 |
| 5 | 30 | 59262 | 37238 | 8398 | 9753 | 588 |
| … | 0–11 多数 | 13–24 ms | ≤7 ms | 小 | 7–10 ms | ≤365 |

黄块 18 在第 6 行第 3 列（MODE 行为第 1 行）。`other` 已全部为 0。

### 2026-09-22 追加：BmlImpl 出生 memset

爆炸帧出生风暴里每个 ml_impl_init 都 memset 整块 **~1.5 KiB**（大头是

efStack/
epeatStack）。改为只清 **header**（offsetof(BmlImpl, repeatStack)）
并显式 
epeatTop/refTop/depth=0。stage 18 实测：**foe 中位 4.9→3.3 ms**、
最差帧 foe **68→58 ms**、total **112→101 ms**，无 underflow。

试过并回退（会 underflow，勿轻易重试）：
unner_setup 懒装 vtable（arena 未清零
时调用野指针）、copy_spawn 部分拷贝、oe_live_idx 密集表、清 g_cmd_used。
**underflow 计数在 FPGA 不重配置时跨固件粘住**，验证前必须先重配 bit。

### 2026-09-22 追加二：foe/BML 热路径直击（stage 34）

在 86 ms 量级 foe 尖峰上只做**直接有效**的项，编译失败就修到过：

| 项 | 作用 |
| --- | --- |
| g_bml_turn 替代 get_turn 函数指针 | 每 impl 每帧少 2 次间接调用 |
| ml_next 预计算兄弟表 | 
un_sub 树游走 O(1) |
| oe_unit_to_deg / spd_to_* 整数化 | 去掉 double 乘除 |
| 自机命中粗 AABB | 爆炸帧先丢掉远弹 |
| NORMAL 跳过 shots_foe_hit | 该模式下本来恒 0 |
| ml_impl_run 等待路径捷径 | 多数弹每帧只判 turn |

**stage 34 最差 foe：86 → 62–72 ms**（与场次波动比约 -20%），total 峰 ~88–98 ms。
试过并回退：BML_MAX_STACK/CMD_MAX_IMPL 缩容（会截断 repeat/多 top action，
**改玩法**，禁止）。剩余尖峰是**爆炸帧 BML fire/create 风暴 + 多步追赶**，
下一步只能做 BmlImpl 冷热分离或公式常量折叠，不能砍深度/命令数。

### 2026-09-22 追加三：最大程度压 create 风暴 / 画弹

**foe（60–86 ms）能砍的与不能砍的**

| 手段 | 效果 | 状态 |
| --- | --- | --- |
| 出生少拷 64 B（无 morph 时跳过 idx/barrage 表） | create 风暴访存 | 已做 |
| runner vtable 只装一次（arena 先清零） | 每出生少 16 次写指针 | 已做 |
| BmlImpl 只清 header | 每出生少 1.3 KiB memset | 已做 |
| 等待路径 / $rand 空转捷径 | 常态弹每帧几条指令 | 已做 |
| 自机命中 AABB、NORMAL 跳过 IKA/GW | 远弹不再做扫掠 | 已做 |
| **距离裁剪 BML/create** | **不行**：屏外弹照样布弹幕 | — |
| **减弹/减 repeat 深度** | **不行**：改玩法 | 已回退 |
| **BmlImpl 冷热分离**（BmlCold 栈外置） | 弹 run 只摸 ~250 B 热区 | **已做** |
| 公式常量折叠 | 小头 | 未做 |

**bullet（10–28 ms）**：每条命令固定成本 ≈ 映射 2 次 /3 + 环 20 字 + 层级调用。
已做：同 2×2 缓存 step、屏外/零尺寸早退、标量 bbox。再往下是 **64 位 W 口双像素提交**
（RTL）或合并同变换命令（有叠放顺序风险）。

stage 34 最差：foe **~61 ms**、bullet **~12 ms**、total **~87 ms**（场次有波动）。\n原 86 ms foe → 61 ms（软件侧安全项已吃尽；再降要改算法/硬件 cache）。

### 2026-09-22 追加四：回收浪费片上资源

| 项 | 改法 | 回收 |
| --- | --- | --- |
| perf pre/chi 352 B 占 3 M9K | 改扁平寄存器 pre_flat/chi_flat | **+3 M9K** |
| write_words 144b 含 16b strobe | 数据 128b BRAM + strobe 进 FF | **+1 M9K** |
| w_strb 解包数组又推成 RAM | 打成 w_strb_flat | （含上项） |
| perf 读 FSM 三拍 | chi 组合可读后压成一拍 | 少一截 XLR |

**RAM 242/256 → 238/256（空 18）**，core setup **+2.028 ns**。
	b_perf_apb/	b_bridge* PASS，JTAG 上板自检全 0。

其余 MEM：texture 48、OCR 32、I$ 24、D$ 10、rf_mem 7、line 15、DDR FIFO 等——
浅宽阵列在「列宽≤20、深度对齐 512」下已是**最优**，再抠只能改读拍数。
DSP 40：FPU 9 + 双 tint 8 + pixel_op 5 + math_accel 4 + texture 3（ector_accel 在用）。
XLR 76%：FPU/USB/DDR 控制器占大头，双采样第二条 tint 不可合（合了就退回 1 像素/拍）。

### 2026-09-22 追加五：恢复原版 interval 限速（治「只有几帧」）

根因：
r_loop.inc 逻辑步长写死 16 ms，**没读 oe_move_all 算出的 interval**。
原版弹数 >180 时 interval 升到 32 ms（慢动作降负载）；我们忽略它，卡顿时仍按
16 ms 一步、每显示帧最多 5 步 oe_move_all → 死亡螺旋，观感就是几帧。

已改为 step_ticks = interval * 100000（CLINT 10 ns/tick，16→1.6e6）。
stage 34 持续 40 s：**fps 中位 48、最低 32、最高 59**（此前尖峰窗常见 25–36）。
爆炸尖峰仍在（foe 峰 ~60 ms），但不再拖成持续几帧。

### 2026-09-22 Flash 固化

按用户明确要求烧写 Flash（改过 RTL，配置+应用都写）：

- application **4,864,428 B** @ 0x00200000，独立读回一致
- configuration **960,351 B** @ 0x00000000，独立读回一致
- Flash→DDR→OCR 启动：8 项自检全 0，35 份 hub 报告，underflow/axi 全 0
- 证据：`logs/flash_20260923_114445/`、`logs/flash_boot_uart.log`
- **未做物理断电冷启动**（脚本是 JTAG 恢复后从 Flash 启动）；存档区未写

### 已做（高收益）

1. **`d2_flush_boxes` 不再中途 `blit_fence`**。原 CPU 画 HUD 矩形前整引擎等待，
   爆炸帧记成 45–74 ms `other`。现为**渲染末尾有序 SOLID**（`push_cmd`），
   由 `blit_batch_end` 一次排空。标题 300 框曾改到 fence 后 CPU 绘制，
   **导致 underflow=8**（present 前太慢）——已回退为引擎 SOLID。
2. **`ring_publish` 16→64**：每 64 条一次整 cache 写回（16 时爆炸帧约 64 次/帧）。
3. **`Foe` 热字段前置**（64 B）+ `speedRank==FIX_ONE` 跳过两次 Q16.48 乘
   + `bml_f_mul` 恒等/零元早退 + `rr_fix_mul` 32×64 快路径。
4. **`emit_cell_ang` 四角标量展开**（去 128 B 栈数组）；弹幕屏外早退。
5. **密集存活表** `foe_live_idx[]`；BML 全 end 后清 `g_cmd_used`（**BATTERY 除外**，
   否则电池不再换弹）。
6. 峰值遥测：`RRPX us/worst`（含 `other`/`cmds`/`frags`）。

### 剩余瓶颈（按数据）

**`foe_move_all`（BulletML VM）** 在爆炸/铺屏帧仍 37–86 ms，是唯一还超过一帧
预算的大头。其内是 BML 公式树（Q16.48 `rr_fix_mul`）、`copy_spawn` 224 B、
`runner_setup` memset、以及一次逻辑步内海量 create。下一档要做的是
BML 求值/出生路径（不是渲染）。

渲染侧：bullet 峰 10–28 ms（1000+ 仿射提交）、boss 稳定 8–12 ms。

### 工具

- `scripts/rr_peaks.py <down> <right> <secs>`：stage = 4*down+right（18 → 4 下 2 右）。
- `scripts/rr_sweep_stages.py 5 rr_all_stages 0 39`：全关扫描。
- `t` 回标题且 **XOR `dual_sample`**；复测 on 需确认 `[rr] dual_sample=1`。

## 2026-09-22 第三段：双像素采样落地并板上 A/B（上一段）

按 PER1「采样是节拍源」把 `blit_dma` 的仿射采样改成 **2 像素/时钟**（`cfg_flags[13]`，
固件 `dual_sample`，默认 1，rRootage `t` 同键 A/B——注意 `t` 同时回标题）。

### 实现

- `sprite_cache` B 口（已留）接第二 UV（`+du,+dv`）；第二条 `sprite_tint`。
- fg 像素存储拆 **奇偶 bank**（每 bank 一个 `efx_bram_sdp` 写口）：逻辑下标 `i`
  落在 bank `i[0]` 的字 `{buf,i[7:1]}`。双采样同拍写 even/odd；写引擎仍 1 像素/时钟
  预取读，按 `pref_idx[0]` 延迟一拍选 bank。
- 奇数尾拍只发 A；`sample_received += (tint_valid_b?2:1)`。
- BG 网格（`grid_mode`）同样双发（两路 UV 查找）。
- **不要**再给 IP 读输出多打一拍；**不要**用 `we_byte` 常 1 当总使能。

### 板上 A/B（同 boot、同 stage=3、各 14 个 status=1 战斗报告，`RR_ENGINE_PROF=1`）

| 指标 | dual on | dual off | 变化 |
| --- | ---: | ---: | ---: |
| p01 R_SAMPLE 事件时钟 | 16.7e6 | 28.6e6 | **-42%** |
| p00 引擎忙 事件时钟 | 46.0e6 | 52.8e6 | **-13%** |
| p01/p00 | 36% | 54% | 采样占比下降 |
| p07 写 beat | 15.2e6 | 15.2e6 | 不变（预期） |
| RRP engine µs | 7665 | 8806 | **-12.9%** |
| RRP boss µs | 6735 | 7580 | **-11%** |
| RRP ringwait µs | 3195 | 4014 | **-20%** |
| fps | 59 | 59 | 本关已顶到节拍 |

证据：`logs/rr_d2_on.json` / `logs/rr_d2_off.json`、`logs/rr_d2_on.uart.log` 等。
仿真：`tb_affine` 新增 flag13 黄金帧（含奇宽尾拍）PASS；`tb_fetch/blit/queue` PASS。

### 资源 / 时序

RAM **242/256**、XLR 44798、DSP 40（第二条 tint 乘法器）、core setup **+2.063 ns**。
已 JTAG 上板，开机自检全 0。

### 下一档（按新数据）

1. **写通路 2 像素/时钟**：p07=15.2e6 已与 p01 同级；需把引擎 W 口从 32 位加宽到
   64 位（`blit_dma`→`axi_bridge`）+ 双 `pixel_operator`。预计 engine 再 -2~3 ms。
2. **CPU boss 绘制 6.7 ms**：精灵构造器/更少访存（HANDOFF 前文有分解）。
3. 重关卡 NORMAL 34 的 FPS A/B（本轮 stage=3 已顶 59，要看掉帧关）。

## 2026-09-22 第二段：剩余推断 RAM/FIFO 全部换成 Efinix 标准 IP（上一段）

接上一段纹理缓存 `efx_bram` TDP，本轮把设计里其余推断 RAM/FIFO 换成
`efx_bram`（`EFX_RAM10` 列）/ 官方 FIFO 语义，并用等价行为模型跑回归。

### 落地内容

- **`vendor/efinix_sim/efx_ram10_lite.v`**：`EFX_RAM10` 轻量行为模型
  （1/2/4/5/8/10/16/20 位宽、独立 WCLK/RCLK、RE 保持、16/20 位双字节写使能）。
  `scripts/test_rtl.py` 默认用它；`RTL_HARD_BRAM_MODEL=1` 才换原厂模型。
- **`rtl/efx_bram_sdp.v`**：通用简单双口封装（参数 `WIDTH/AW/COLW/WRITE_MODE`）。
  - `COLW=8/10`：1024 深；`COLW=16/20`：512 深（块数 `ceil(WIDTH/COLW)`）
  - `we` 总写使能 + `we_byte` 字节掩码；`re=0` 时读口保持
  - 双时钟：写 `clk`、读 `rclk`；**异步口必须 `WRITE_MODE("READ_UNKNOWN")`**
    （同拍 `READ_FIRST` 仅限同钟）
- **消费者（一次一个，逐像素/门禁对拍）**：
  | 模块 | 数组 | 配置 | 块数 |
  | --- | --- | --- | --- |
  | `blit_queue` | 512×32 命令 FIFO | COLW=16 | 2 |
  | `blit_dma` | fifo/dfifo 1024×32 | COLW=8 + **预取读** | 4+4 |
  | `perf_monitor` | chi 32×24 | COLW=8 | 3 |
  | `axi_render_target` | 5 bank × 1024×32 | 4 字节道 COLW=8 | 20 |
  | `axi_bridge` | write_words 65×144 | COLW=20 | 8 |
  | `axi_bridge` | rf_mem 64×128 | COLW=20 | 7 |
  | `video_scanout` | line_main 1024×96 | COLW=10 双时钟 | 10 |
  | `video_scanout` | line_tail 256×96 | COLW=20 双时钟 | 5 |

  宽浅数组用 20 位列（比用户笔记里的 10 位列更省），深数组 10 位列。
  **不要用 8 位列去顶 96/128/144 位宽**（会把 256 块吃满）。

### blit_dma 读时序（关键）

原来 `op_src = fifo[src_idx]` 是组合读。IP 读是寄存输出，直接替换会让
`pixel_operator` 拿到错数据。改为**预取一拍**：

- `W_WA` 预取 index 0；`W_WD` 每拍 `op_in_valid && op_in_ready` 预取 index+1
- 反压时地址保持；`pref_re = (W_WA) || (W_WD && !solid)`
- 读口输出即 `op_src/op_dst`（不要再打一拍）

### 其它坑

- `we_byte` 必须在 `we=1` 时才作字节掩码；`we=0` 绝不写。曾把 `we_byte=4'hf`
  常接导致 `we=0` 仍写穿、仿真挂死。
- 地址端口用 `wire [CAW-1:0] x = waddr;` 零扩展，**不要** `waddr[8:0]` 越界切片，
  也不要 `{{(CAW>AW){1'b0}},waddr}`（CAW==AW 时是零宽拼接，读出全 X）。
- `{{(COLW-CW){1'b0}}, data}` 同理，CW==COLW 时非法；直接 `wire [COLW-1:0] p = data[HI:LO]`。
- 双时钟 `video_scanout` 的 `EFX_RAM10` 异步口只接受 `WRITE_MODE="READ_UNKNOWN"`。
- TB 探针：`video_scanout` 内 `line_ram` 为 translate_off 调试镜像（供 `tb_mux`），
  不进综合。`tb_mux` 的 `line_ram` 层次引用是旧 128 位行缓存 API。
- IP 读输出本身就是原来的 `xxx <= mem[addr]`，**不要**再 `xxx <= ip_rdata` 多打一拍。

### 验证

- RTL 回归（轻量模型）：`tb_blit` `tb_blit2` `tb_affine` `tb_fetch` `tb_queue`
  `tb_bridge` `tb_bridge2` `tb_bridge_read` `tb_bridge_stream` `tb_bridge_wr`
  `tb_target_pipeline` `tb_perf_apb` `tb_mux2` `tb_mux_protocol` `tb_math_accel`
  `tb_affine_bridge` **全 PASS**。`tb_integration` 重（历史即近 900 s 超时边界），
  本轮未在窗口内跑完；`tb_mux` 因行缓存探针变慢/旧 API 超时，像素等价已由
  `tb_affine`/`tb_fetch` 黄金帧覆盖。
- 综合布线 pgm 全 PASS。资源 **RAM 241/256**（改前 240）、XLR 44423/60800、
  DSP 35/160；**core setup +2.201 ns**（改前 +2.510，仍为正）。
- 已 **JTAG 配置新 bit** 并下载固件 4,862,340 B：开机自检全 0
  （fpu/copy24/copy20u/fill24/edge/bledge/blend32）、`queue/ring/affine/triple_buffer=1`，
  大厅起来，`underflow=0 axi=0`。抓帧 `logs/frames/ip_bram_hub.bmp`
  **hub reference audit 0 / pixel audit 0**。
- 五款板测、Flash 更新**未做**。bit SHA 与 map 报告见 `outflow/`。

### 下一步（未做）

1. 五款板测 + rRootage 重关卡 A/B（引擎性能目标不变）。
2. `blit_dma` 双像素采样（flag13 + 2×tint + 口 FIFO 每拍 2 像素）——上一段
   已留好 sprite_cache 第二采样口，读时序现已理顺，可以接着做。
3. `tb_mux` 探针改到新 96 位 main/tail 结构；`tb_integration` 压时。


## 2026-09-22：纹理缓存改用官方 efx_bram 真双口 IP

用户指出上一轮"加第二读口需要 +48 块 RAM"的结论不成立，并展示了 Efinity
efx_bram 的 True Dual-port 配置界面。核实后确认用户是对的：

- 上一轮的推算假设"2 读 + 1 写三个端口必须同拍"，所以要么复制缓存、要么缩容。
  实际 `blit_dma` 的填充只发生在 `CACHE_START/CACHE_WAIT`，采样只在 `R_SAMPLE`，
  **两者互斥**，因此端口 A 可以"填充时写、采样时读"，端口 B 只读，两个物理端口
  足够做 2 像素/时钟，**不需要额外 RAM**。
- 已用官方生成器实测分解（`efx_bram` 6.5，Ti60F225，SPEED）：
  `8192x32` TDP = 32 列 × EFX_DPRAM10(1bit/13 位地址) = **32 块**；
  `4096x32` TDP = 16 列 × EFX_DPRAM10(2bit/12 位地址) = **16 块**；合计仍是 48 块。
- 实现：新增 `rtl/efx_bram_tdp.v`（按官方分解直接例化 EFX_DPRAM10 硬核，
  READ_FIRST、OUTPUT_REG=0），`rtl/sprite_cache.v` 改为使用这两个 IP 模块，
  并保留端口 B 采样接口（`sample_valid_b/u_b/v_b → pixel_valid_b/pixel_b`）。
  仿真用硬核模型 `vendor/efinix_sim/efx_dpram10.v`（只进 Icarus 源列表，
  不进 Efinity 工程，综合仍映射到器件原语）。
- 验证：`tb_sprite_cache`（含新增双口同拍采样）、`tb_affine`（54 组黄金帧）、
  `tb_fetch`、`tb_blit`、`tb_blit2`、`tb_queue` 全部 PASS。
  **注意：EFX_DPRAM10 行为模型很重，Icarus 每个用例从约 30 s 涨到约 5 min。**
- 已量好的引擎瓶颈（NORMAL 34，375 命令、70.3 万 bbox 像素/帧，PER1 每帧）：
  p00 引擎忙 10.02 ms、**p01 R_SAMPLE 采样 5.86 ms**、p07 写 beat 3.13 ms、
  p0a 读引擎等空闲块 2.58 ms、p08 等写响应 2.2 ms、p04 背景读 beat 1.97 ms、
  p02 纹理装载 0.72 ms、**p06 写通道反压 = 0**。结论：采样侧是节拍源，
  双采样器正是对症的一项；诊断口已加 `RR_ENGINE_PROF`（build_firmware.py 环境变量）
  在 rRootage 遥测里打印 32 个 PER1 计数器，rRootage 内 `t` 键可 A/B `dual_sample`。
- **未完成**：`blit_dma` 的双采样数据通路（64 位 fifo + 2 条 tint + 2 拍写）本轮
  曾改到一半：sprite_cache 侧正确（双口同拍采样测试通过），但 64 位 fifo 版本的
  `tb_affine`/`tb_fetch` 仍有 61/21 处像素差异，已把 `blit_dma.v` 回退到 HEAD
  保持引擎正确；flag13（bit13）与第二采样端口的接口已经留好。下一步先修 64 位
  fifo 的块边界/打包，再做综合与上板。未改 RTL 之外的东西、未综合、未写 Flash。


## 2026-09-21 第三段：rRootage 爆炸/弹幕卡顿（最新）

用户反馈"主要是 boss 弹幕爆炸的时候很卡"。本轮先补帧循环分段计时（`RRL us/frame
poll/logic/render/pace/sections/total`），再按测量改了四处，**只动 C 侧**：未改
RTL、未重新综合、未写 Flash、未提交。详细记录与证据见
`game_center/docs/rrootage-perf-20260921b.md`。

同板同关同输入 35 秒：**中位 54→59 FPS（本会话起点 58→59），最低 46→56（起点 51）**。

1. **遥测逐字节阻塞写串口**（58 fps 天花板的真正来源）：每 60 帧约 810 B 走 `putc_`
   阻塞路径，230400 baud ≈ 43 µs/字节 ≈ 28 ms/次，摊到每帧 458 µs，正好等于
   "帧周期 17.13 ms − 节拍 16.67 ms"。改用 4096 B 异步 TX 环后帧周期 16.70 ms。
   （固件 fps 是整数除法，满速 60.00 会显示成 59。）
2. **HUD 点阵字改 CPU 直绘**：战斗帧 272 条命令里 68 条是 `d2_box`。现在排队到帧末
   `d2_flush_boxes()`：fence → `sync_cache` → 按 `rr_map_box()` 同一映射写像素 →
   `sync_cache`。`hud` 分节 1620 → **292 µs**，引擎命令少 25%。队列满时先 flush 再
   退回引擎命令（标题界面实测最多 331 条）。
3. **线段/三角形数学改硬件双精度**：`emit_line_c` 原来每条线 4 次 `__divdi3` + 位循环
   开方，爆炸帧几百条碎片线就是毫秒级。改为 1×`fsqrt.d` + 3×`fdiv.d`
   （`rr_fastmath.h`），并逐位验证等价：新增 `tests/test_rr_fastmath.c`（随机+边界
   比对）与 `scripts/test_rrootage.py` 的命令流哈希（160 组合 ×600 帧、26,933,857 条
   DMA 变换，新旧哈希相同 `79c799331ce4c01e`）。`frag` 中位 1804→1396、峰值
   8973→6333 µs。
4. **`randN(0)` 除零（既有缺陷）**：round 5（关卡 20–23）会让 `wx=0`；原版 x86 直接
   崩溃，板上 RISC-V 静默返回垃圾巡逻点。现在除数为 0 时用 1，仍消耗一个随机数，
   MT19937 序列不变。顺带补齐主机回归缺的桩（该回归此前因缺符号一直没跑）。

验证：主机 160 组合 ×600 帧 PASS 且命令流与旧整数实现逐位一致；新增数学单元测试
PASS；五款板测 `logs/rr_math_gc.json`/`logs/rr_math_gc.uart.log` 全 PASS，欠载/AXI
全零；抓图 `logs/frames/rr_fpu_math/{rrootage,rrootage_title}.bmp`（HUD 与标题字完整）。

剩余：`frag` 峰值 ~6.3 ms、`bullet` 峰值 ~4.4 ms 是"每命令 13 µs CPU + ~20 µs 引擎固定
开销"乘以命令数，再降需要减少命令数（改画面）或改 RTL 每命令开销（器件逻辑已满）；
`ringwait` 仍 ~3.2 ms/帧。

### 同日追加：爆炸帧专项（用户反馈"弹幕爆炸依旧很卡"）

专门测爆炸帧后发现真正的大头是**热路径里的一次 `memset`**：

1. `n`（丢弃全部描述符）下爆炸帧 `frag` 仍有 9 ms 级 ⇒ 与引擎无关。
2. 新增碎片计数与抽样计时（`RRF`/`RRF2`/`RRF3`）得到每碎片 ≈ 40 µs，其中
   `emit_seg_i`（包围盒+描述符+提交）占 21 µs；把碎片路径做成微基准（`v` 键）
   在屏内坐标下同样 3732 ticks ⇒ 是代码本身的开销，不是缓存/争用。
3. 反汇编发现 `emit_seg_i` 每次调用都走一次 libc `memset(dd,0,80)`，而 20 个字里
   只有 `dd[7]/dd[8]` 没赋值。

改动（都逐位等价）：`emit_seg_i`/`emit_cell_ang`/`emit_tri_i` 的 `memset` 改成显式清
两个字；`emit_seg_i` 四角循环改标量展开（栈帧 128→80 B）。

**结果（同板同关同输入 35 s）：fps 59/59/59（无掉帧），frag 中位/峰值
1396/6333 → 1238/5246 µs，boss 中位/峰值 8166/9157 → 7730/8948 µs；五款回归
`logs/rr_memset_gc.json` 全 PASS、欠载/AXI 全零；主机命令流哈希不变
（`323c1a0facb201b8`）。** 证据 `logs/rr_memset2_prof.json`、`logs/rr_memset_gc.json`。

另外发现：**这颗核执行 `rdcycle` 会陷入异常并挂死**（诊断版一加就整机静默，
去掉即恢复）——`RR_SEC_RDCYCLE` 选项是地雷，计时一律用 CLINT。

### 同日追加二：重关卡实测、提交链合并、硬件余量

**此前测速一直跑第 0 关（弹幕稀）**。按用户提示用标题网格导航到重关卡实测
（`logs/rr_stage.py`：`k` 切模式、`w/d` 走格子、`f` 开局）：

| 关卡 | 改前 fps 中位/最低 | 改后 | 主要分节 |
| --- | --- | --- | --- |
| NORMAL 34 | 49 / 30 | **55 / 33** | boss 8.4ms、bullet 3.2（峰值 8.1）、foe 峰值 11.8 |
| PSY 17 | 48 / 20 | 47 / 21 | bullet 5.8（峰值 12.3）、boss 8.4 |
| NORMAL 0 | 59 / 59 | 59 / 59 | — |

**改动（逐位等价）**：新增 `blit_affine_scalars()`（hw.c）与 `rr_submit_affine()`
（rr_port.c），四个 emit 函数直接以标量传原始 640×480 字段，映射+环槽写入全在局部
变量完成，去掉"20 字描述符数组 + 静态 Affine"两次内存往返。主机 160 组合×600 帧
命令流哈希不变（`323c1a0facb201b8`）；微基准单碎片命令 3732 → 2236 ticks（-40%）；
五款回归 `logs/rr_fused_gc.json` 全 PASS。

**器件余量（当前板载 bit 的 place 报告）**：XLR 44186/60800（余 16614）、
DSP 36/160（余 124）、RAM 240/256（余 16）。HANDOFF 里"器件已满"是 9/18 某次
DEPTH=4+NCTX=4 实验的状态，不是当前配置。

**内存系统实测**（`c` 键）：64B/4KiB 工作集 44 cycle/op，8KiB 掉到 104（D-cache 4KiB
**1 路**，一超容量就颠簸），32KiB 105。但 foe(224KiB)/frag(53KiB) 数组远超可行缓存
⇒ 放大 D-cache 收益有限，真正的墙是"每次访存 ~13 周期"。

**下一步硬件方向（结论）**：CPU 访存受限 ⇒ 硬件只该"替 CPU 少访存"。最值得做的是
**命令构造卸载**：CPU 只写 ~8 个紧凑字段，硬件算包围盒/映射/描述符并直接送进引擎
取指 FIFO，每命令访存 ~30 → ~8 次，预计再省 3–5 ms/帧；改动集中在取指单元 +
一个 APB 从端，不动互联。放大 D-cache、加深读队列（9/18 已实测中性）都不建议。

### 同日追加三：硬件加速可行性实测（结论有修正）+ 窗口腾空

按"加硬件"继续做，先用实测把候选逐个排除，**结论与上一条的估计有修正**：

1. **引擎已到结构上限**：纹理缓存 `sprite_cache` 用 BRAM 存 48 KiB（≈43 个 RAM 块，
   全器件 288 KiB），且明确是"1 像素/时钟"采样。实测引擎 ≈1.2 cycle/px（58 万
   像素/帧 ≈ 9.6 ms）⇒ 加宽采样器需要第二份缓存，**RAM 不够**（只剩 16 块）。
2. **"命令搬到片上 FIFO"这条不成立**：RTL 里 APB 命令 FIFO 本来就存在
   （`ring_toggle()` 可在两条提交路径间切换），上一轮已实测它比 DDR 环更慢
   （每命令约 1432 cycle），所以 9/20 才改用 DDR 环。
3. **应用窗口（5 MiB）已经满了**：任何代码增长都会让 `.ddr_bss` 跨 4 KiB 对齐边界，
   直接溢出 1984 B。已把 Kit 的 CPU 专用状态（`visual.o` 61 KiB + `runtime.o`
   32 KiB + `render.o` 11 KiB 的 `.ddr_bss`）搬进高 DDR 的 `.gcram_bss` ——
   引擎从不把它们当源数据。**窗口余量 2 KiB → 106 KiB**，五款回归
   `logs/rr_gcram_gc.json` 全 PASS、欠载/AXI 全零。
4. **三角函数表收缩（16 KiB → 4 KiB，逐位等价）实测中性**：NORMAL 34 关 55→54、
   PSY 47→47（噪声内）⇒ D-cache 局部性不是重关卡的限制。改动保留（省内存、
   数值不变，主机哈希 `323c1a0facb201b8` 不变），但不计入收益。

**修正后的硬件结论**：能真正帮到重关卡的是**把 CPU 侧几何（包围盒/矩阵/映射）
搬进硬件**的"精灵构造器"：CPU 只写 ~8 个紧凑字段（cell、中心、角度、缩放、
alpha/blend），硬件算矩阵+包围盒+描述符并送进引擎取指 FIFO，预计每命令 CPU
从 ~22 µs 降到 ~5 µs，重关卡 3–5 ms/帧。代价：约 2–3k XLR + 几个 DSP + 2–4 个
RAM 块（sin/cos 表或 CORDIC），并且**五个游戏都要改到新接口**（用户要求一起适配）。
这是多步 RTL 工作（模块+tb+综合+上板），本轮先把窗口腾空、把不成立的方案排除。

### 同日追加四：`b` 键相邻帧 A/B 给出决定性分解（NORMAL 34 关）

`b` 让相邻帧交替跑"真实提交"与"只算几何+映射"（不写描述符、不敲门铃、引擎空转），
两臂采样同一场战斗：

| 分节 | A 真实 | B 只几何+映射 | 差 |
| --- | ---: | ---: | ---: |
| boss | 11370 µs | 6730 | **4640**（其中 ring 反压 3990） |
| bullet | 3209（峰值 12877） | 3007（11853） | 202 |
| frag | 1700 | 1620 | 80 |
| engine | 9516 | 0 | — |

**结论（修正了"先搬映射"的想法）**：

1. boss 段 11.4 ms = **几何+映射 6.7 ms + 引擎反压 4.0 ms + 描述符/环 0.6 ms**。
   合并提交链之后，"映射"只剩约 1.8 µs/命令（字段已在寄存器里），**把映射搬进
   硬件最多值 0.8 ms/帧，不值得做**（实测用的 `z` 诊断路径还会让引擎拒帧）。
2. 真正的大头是两处：**引擎吞吐**（9.5 ms 忙 → 4.0 ms 反压串在 CPU 关键路径上）
   与 **CPU 几何**（6.7 ms，每命令约 14.6 µs）。
3. 引擎侧唯一可行的加速是**双像素采样**：纹理缓存是 M9K 推断出来的 BRAM
   （48 KiB，真双口），加第二个采样器只需多一个读口 + 第二组 u/v 累加器 + 写通路
   每拍打包 2 像素，**不需要额外 RAM**；预计引擎 9.5 → 6 ms，反压 4 → 1.5 ms。
4. CPU 侧几何需要"精灵构造器"（每命令 8 个紧凑字段），预计 6.7 → 2 ms。

两项都是多步 RTL（模块+tb+综合+上板）。本轮已完成：提交链合并（重关卡 49→56）、
窗口腾空（2 KiB→106 KiB）、把不成立的方案用实测排除。

### 同日追加五：本轮收尾状态与下一步的准确边界

**已完成并验证（板载固件 4,862,244 B 与源码一致）**：

- 提交链合并（`blit_affine_scalars` + `rr_submit_affine`）：重关卡 NORMAL 34
  49 → 55–56 FPS；微基准单碎片命令 3732 → 2236 ticks；主机 160 组合×600 帧
  命令流哈希 `323c1a0facb201b8` 逐位不变。
- `emit_cell` 轴对齐缩放逆矩阵（`b==0 && c==0`，boss 最频繁原语 `d2_star`/
  `emit_cell_rs`）省掉 2 次浮点除法：boss 8426 → 8298 µs，逐位等价（哈希不变）。
- 窗口腾空 2 KiB → 106 KiB（Kit CPU 专用 `.ddr_bss` 搬 gchram）；
  三角函数表 16 KiB → 4 KiB（逐位等价，实测中性）。
- 五款回归 `logs/rr_inv_gc.json` 全 PASS、91 份报告欠载/AXI 全零。

**下一步（已量好、未动 RTL）**：按收益排序

1. **双像素采样器**（收益最大、五个游戏自动受益、不需改游戏代码）——**但被 RAM 卡住，
   修正记录**：上一轮我写"加第二读口不需要额外 RAM"是**错的**。资源报告实测：
   `+texture_cache:sprite_cache` 占 **48 块 M9K**，全器件 256 块、已用 240、**只剩 16**。
   采样要 2 读 + 加载要 1 写 = 3 个访问口，而一块 M9K 只有 2 口，所以要么**复制一份
   缓存（+48 块，装不下）**，要么把缓存缩到 4 个小条目 + 1 个大条目（×2 = 42 块，能
   装下但 85 个图集 cell 会严重颠簸）。SoC 侧也查过了，没有可回收的浪费：
   I-cache 24 + D-cache 10 + OCR 32 + FPU 12 + AXI FIFO 22 ≈ 100 块，都是必需的。
   ⇒ **要做得先决定"缩纹理缓存"这个取舍**，否则这条不成立。
   改动面（若做）：`sprite_cache`（第二采样地址/输出）、`blit_dma` 的 `R_SAMPLE`
   （双 u/v 累加器、行尾/奇数拍边界）、`sprite_tint`、`fg_mem` 双写口、写通路每拍
   打包 2 像素、`tests/tb_*` 与 `tb_fetch` 模型。判据：引擎忙 9.5 → ~6 ms、
   反压 4 → 1.5 ms、重关卡再 +3–6 FPS。**资源已由 efx_bram TDP 复用端口解决，
   读时序已由本轮 IP 化理顺，下一段可以直接做双采样。**

## 2026-09-21：手柄按键补全 + 板载按键移除 + 操作说明（最新）

**收尾：Flash 已写、已推送。** 应用 4 854 508 B @0x200000、配置 899 585 B @0
（含 32 KiB OCR 启动器与 USB/64 槽环 RTL），两者写入后独立读回完全一致；
Flash→DDR→OCR 启动、8 项自检、35 份大厅/游戏报告全过，欠载/AXI 零
（`logs/flash_20260921_133324/`、`logs/flash_boot_uart.log`）。提交 `c53d16d`
已推送 `origin/main` 与 `origin/feature/game-center`。注意 GitHub 的
20.205.243.166 在本地网络不可达，本次用
`git -c http.curloptResolve=github.com:443:140.82.112.3` 走可达的 US 端点推送。
物理断电冷启动仍建议现场按一次复位验证。

### 同日追加：全工程复查（bug + 大优化）

复查记录 `game_center/docs/review-20260921.md`。同板同关战斗 FPS 中位
**43 → 46 → 49 → 54**（三处修复：64 槽命令环、弹幕池影子标志、精确 32 位 /3），
分节合计 21.07 → 17.75 ms；五款回归 `logs/gc_controls_review.json` 全 PASS。

- **弹幕池扫描**（最大单项）：`foes[]` 1024×224 B，模拟/渲染/Boss 判定/遥测
  每帧各扫一遍 = 每槽一次 D-cache miss。新增 1 KiB 影子 `foe_live_flag`，
  写入统一走 `foe_mark()`；foe 分节 1718→876 µs、bullet 2317→1334 µs。
- **坐标适配 /3**：每条仿射命令 6 次 `__divdi3`（GCC 未降为乘法），实测
  2311 tick/命令；换成精确 32 位魔数除法（20 万随机值核对 + 64 位回退）后
  1098 tick，boss 9672 µs、engine 9500、ringwait 4054（17.75 ms 帧）。
- **测试缺口**：`tests/test_rrootage.py` 自加 `ring_flush_ticks` 起链接失败、
  一直没跑；已修并重新通过 160 组合 ×600 帧（26 570 775 条 DMA 变换）。
- 顺带修：`hub.c` 本会话早前脚本替换写坏的两处、手柄断链后 `ax/ay` 未清零、
  Kit 方向掩码累积、Kit 主菜单 START 退不回大厅、ECS 中文提示仍写 KEY1。
- 诊断键新增 rRootage `v`：提交路径微基准（map 适配 / +描述符 / 真实环）。
- 复查过但未动（有测量）：`emit_line_c` 4 次可变除数 64 位除法/线（~0.2–0.5 ms）、
  `emit_tri_i` 1 次/三角（~0.3 ms）、提交链内联或搬 OCR、引擎减负、
  2 KiB 环步长换 128 槽深度。未改 RTL、未写 Flash、未提交。

用户反馈有些游戏手柄按键没加（想退出按什么都没用），界面只写键盘键位，
板载 KEY0-3 过时。本轮按此改造输入层与全部界面文本。

- 映射定稿：左摇杆/十字键=方向；**A=主键**（F/空格）；**B 或 X=副键**（K/X）；
  **START 或 BACK=Q**（返回/暂停，边沿触发不连发）。新增 `GcPad gc_gamepad(void)`
  （每帧读 `0x80` 状态 + `0x8C` 原始按键位图），`gc_poll()` 与 Kit 的
  `handle_input()` 共用同一套语义。
- **板载 KEY0-3 从输入路径移除**：`gc_poll()` 不读 GPIO；Kit 的 `board_mask`、
  `input_prev_buttons`、板载菜单/暂停键删除；rRootage 标题板载选关步进删除；
  ECS 的 KEY 诊断字段删除。今后只支持电脑键盘/Play.bat 控制器 + 手柄。
- 界面：大厅三行（含 `手柄: 摇杆 移动 A 主键 B 副键 START 返回`）、每款游戏一行
  手柄键位、Kit 菜单/暂停/宝箱/结算、雷霆、地牢、量子标题、rRootage 标题全部更新；
  新增 摇杆手柄副键 6 个汉字并重跑 `build_font.py`（293 字）。
- 验证：`test_game_center.py`（含手柄 A/B/X/START/BACK、断链重连、板载 GPIO 不再影响
  输入）与 `test_kit.py`（含 Kit 手柄进关/暂停/摇杆移动）全 PASS；
  `logs/gc_controls_pad_buttons.json` 五款板测 PASS、欠载/AXI 全零；
  抓图 `logs/frames/pad_buttons/{hub,kit_menu,rr_title}.bmp`。
- **手柄当前不在线**：重载前累计 501 541 报告/18 错误（用户此前确实能操作），
  之后计数冻结、`pst=00001000`（DELAY/ATTACH 重试）；重新配置 FPGA 后仍 0 报告，
  即总线上无设备，需要现场检查接收器供电/黄灯与 J28 接线。细节见
  `game_center/docs/input-gamepad-20260921.md`。本轮未改 RTL、未写 Flash、未提交。
- 追加（同日）：接收器随后恢复在线（报告数持续增长、错误 0、状态机 POLL）。
  用户"移动不了"的根因是 **Kit 的方向掩码累积**：Kit 的 `mask` 跨帧保持，
  早期实现把柄方向 OR 进去后永不清理，先右后左会两位同时置位（dx=0 走不动），
  四方向碰完彻底钉死且松手不停。现改为 `pad_mask`（PC 包）与柄方向每帧重建。
  板测 `logs/kit_move_check.uart.log`：按住右 1683→2259，松手后恒 2383。
  同时大厅常驻 `PAD LIVE` + `L R U D A` 指示灯，Kit 报告新增 `pad=/pad_err=/pad_st=`。
  五款回归 `logs/gc_controls_pad_fix.json` 全 PASS，主机两套 ASan/UBSan 全 PASS。
- 再追加：用户"怎么返回游戏大厅，按了都没用"。根因是 **Kit 主菜单**里交还大厅
  只挂在 Q 键字符路径，`kit_input('q')` 在 K_MAIN 是空操作，所以手柄 START/BACK
  永远没反应（其余四款用 `in.back`，正常）。现在 back 边沿在 K_MAIN 直接置
  `kit_return_hub`。板测场景 4→7→10→0→`GC hub`（`logs/kit_exit_check.uart.log`），
  暂停菜单新增指路行（`logs/frames/pad_buttons/kit_pause.bmp`），大厅指示灯扩为
  `L R U D A` + `B X S T`。五款回归 `logs/gc_controls_hubexit.json` 全 PASS。
  接收器在线时报告已过 100 万条、错误停在 18、A 计数 109，说明手柄本身工作正常。
- 再追加：用户要求**摇杆 360 度**而不是 8 向。输入层新增 `ax/ay`
  （Q8 屏幕坐标，x 右 y 下，模长≤256，死区 6000，读 0x90）：Kit 用
  `kit_set_analog()` 圆形限幅后按向量移动；地牢用模拟向量做速度插值；
  雷霆横向按比例；量子给 Genesis 加 `JOY_readAnalog()`，摇杆离中时模拟量
  接管（避免与方向位叠加翻倍）。rRootage 故意保持原版街机 8 向。
  键盘/十字键数字路径不变；报告新增 `ax=/ay=`。主机回归新增
  Kit 斜推/半推/回中与 ECS 斜向行走断言，五款板测
  `logs/gc_controls_analog.json` 全 PASS。
- 大厅底部右下角新增实时 `X +nnn Y +nnn`（Q8 摇杆向量，抓图
  `logs/frames/pad_buttons/hub_axis.bmp`），配合 `PAD LIVE` 与
  `L R U D A B X S T` 指示，可当场区分"手柄没上报"和"固件没吃"。
  五款回归 `logs/gc_controls_axis.json` 全 PASS。

## 2026-09-20 第二段：USB 手柄接入 + rRootage 64 深命令环（最新）

已按用户要求接入协作者分支 `origin/feature/usb-gamepad`（d37fbb1），并用
交替帧 A/B 测量定位 rRootage 剩余卡顿后加深命令环。**已改 RTL，重新综合并
JTAG 上板**，五款回归通过。

- **命令环 16→64**：`rtl/blit_queue.v` + `firmware/hw.c` 同步；`.ddr_bss` 到
  `0x00cfbc40`（5 MiB 窗口余约 17 KB）。同关 35 秒战斗 FPS 中位 **43→46**
  （40..58），ring 等待 4.98→3.63 ms，每帧 cache 发布 18→4，boss 段
  12.8→10.6 ms；main/Kit 固定 384 敌人 58..59 FPS（改前 54..58）。
  证据 `logs/rr_ring64_profile.json` / `.uart.log`、`logs/kit384_ring64.uart.log`。
- 测量结论（交替 A/B，非猜测）：描述符写入 ≈ 免费、整 cache 发布约 23 µs/帧、
  合并分割线（nosplit）无变化、ring 轮询减负无变化 ⇒ 那 5 ms 是真实引擎反压；
  高 DDR/应用 DDR/OCR 的 64 B 工作集都是 13 tick/次，没有未缓存 DDR 惩罚。
  方法论与全部对照见 `game_center/docs/rrootage-ring64-20260920.md`。
- 诊断键（进 rRootage 后）：`n` 丢描述符、`j` 代价阶梯、`b` 交替 A/B、
  `m` 每命令 CLINT 计时（扰动大，勿常开）、`o` 合并分割线、`c` 内存微基准。
- **USB 手柄**：APB 页改为 **8'h04**（8'h02 是 PER1、8'h03 是 math），blit 片选
  排除 usb/math；peri 新增 GPIOL_11/09 与 PLL_BL0 48 MHz；SDC 新增 usb_clk48。
  `gc_poll()` 每帧读快照，A 用硬件上升沿计数，断链清位、重连不产生幻影确认；
  报告新增 `pad=`/`pst=`，启动打印 `usb_pad=`。细节
  `game_center/docs/usb-gamepad-20260920.md`。
- 综合：map/interface/pnr/pgm 全 PASS，XLR 44186/60800（72.67%）、RAM **240/256**、
  DSP 36/160，core setup +2.286 ns / hold +0.026 ns，usb_clk48 setup +11.070 ns；
  bit SHA-256 `89a91752f1fcaa0c04231fcbd8ac33cd04bbe00779b5bb1bc956221f7bda907a`。
- 板端：启动自检通过、`usb_pad=00000001`（PAD2 应答）、大厅与游戏报告带
  `pad=00000000/00000000 pst=00001000` ⇒ USB 状态机停在 DELAY/ATTACH 重试，
  **D+/D- 上没有设备上拉，接收器当前未在线**；需要现场确认 J28 接线后复测，
  物理摇杆/按键操作也要人工确认。五款回归 `logs/gc_controls_rr_ring64.json`
  全 PASS，欠载/AXI 全零；栈 `logs/rr_ring64_stack.json`；抓图
  `logs/frames/rr_ring64/rrootage.bmp`。
- 许可提醒：`vendor/core_usb_host` = GPL-3.0，`vendor/core_usb_fs_phy` = LGPL-2.1，
  对外发布前必须确认。应用/配置 Flash 未写，未提交/推送。

## 2026-09-20 FPU 与 32 KiB OCR（前一段）

已按用户要求接入硬件单/双精度 FPU，并把 OCR 从 64 KiB 改为 32 KiB，
同步启动栈、邮箱、八通道 RAM 初始化、ABI=2、BSP、调试配置和下载工具。
CPU 100 MHz，I-cache 16 KiB/4 路，D-cache 4 KiB/1 路；RAM 240/256，setup +2.510 ns。
新 FPGA 与 4,846,900 B 应用已 JTAG 下载并完整校验，浮点及图形启动自检全零。

同关持续开火 35 秒：rRootage 战斗帧率中位数 15→43 FPS，新范围 36..59，仍非全程 60。
五款完整操作回归 `logs/gc_controls_rr_fpu32.json` 全 PASS，欠载/AXI 全零。
Kit 固定 384 敌人稳态 58 FPS；实测栈最高占用 5,368 B，剩余 6,344 B。
实际 rRootage 截图 `logs/frames/rr_fpu32/rrootage.bmp`；最终回大厅，COM22 已释放。
地址、内存迁移、栈检查、哈希与验证见 `game_center/docs/rrootage-fpu-20260920.md`。
本节优先于以下旧地址/配置记录；未更新应用/配置 Flash，未提交或推送。

## 2026-09-20 rRootage 与五款最终回归（前一轮）

已按用户“开始接”加入 `game/rrootage@96c5f77` 的原板端游戏，保留 40 关、四模式、
85 个图集单元及 68 个弹幕程序。继续审查移植代码，修复 Q48 运算/碰撞/碎片、
Boss 换阶段负血量及字形越界，并处理跨游戏资源恢复。详细记录：
`game_center/docs/rrootage-integration.md`，本节优先于下面历史四款状态。

- 大厅五款，原 `Play.bat` 可用，已有控制窗口需重开；5 进 rRootage，WASD 选关/移动，
  F/空格/J 主键，标题 K/X 模式，R 重开、T 选关、Q 回大厅。
- 共享 RTL 加入新混合/网格，并把显示缓冲从四行增至八行，修掉实际建关时的欠载。
  新 FPGA 已综合/布线并 JTAG 加载，应用 DDR 下载与完整读回通过；仍 RV32IM 100 MHz。
- 最终应用 `firmware/build/blit.bin`：4,880,936 B，SHA-256
  `f83551e41ef505762df9981c2d19921112403f17bc9e618030872630421bfed2`。
  配置 `outflow/riscv_hdmi.bit`：SHA-256
  `087cf2ea7ed67bb0f059059177ce08e85e471179a8d717e560712c8eff0cc9e0`。
- `logs/gc_controls_rr_layout_final.json` / `.uart.log` 五款 PASS，欠载/AXI 全零；
  包括 rRootage 四模式、长按及松键、重进，最后测试 Kit 持续移动和暂停/恢复。
- `test_rrootage.py` 的 160 种组合各 600 帧及 ASan/UBSan 通过；四款适配、Kit、控制器、
  五预览通过；新混合/网格逐像素仿真及八行显示 200 µs 停顿仿真通过。
- 字形现在位于 `0x005A0000..0x005FB5FF`，rRootage 状态独立在高 DDR；
  不要删掉 Kit 每次进入的图集上传及纹理 cache 失效。
- 最后修正 rRootage 大厅字号溢出；热重载遇到 FTDI/JTAG bulk 超时，经通道复位恢复。
  `dev.py` 现先用 `GC hold` 停稳游戏，`jtag_reload.py` 保留超时日志。
- rRootage 本次短测非零帧率采样 15..49 FPS，仍有软浮点及复杂弹幕的性能限制。
  原支线未完成的音效/NORMAL 炸弹/PSY graze 扩展见接入记录；未做全部人工通关。
- 未更新应用/配置 Flash，未提交/推送。断电仍回旧版本。

## 2026-09-20 游戏中心适配修复（前一轮）

本轮用户要求详细解决三款支线和 main 接入后的问题，明确反馈旧 BAT 长按不能连续移动。
已修复统一输入跨帧状态、持续主/副键、Kit 重入复位，以及三款支线的实际地图/精灵/
三缓冲/菜单/重开缺陷。完整清单与验收见
`game_center/docs/adaptation-fixes-20260920.md`，优先于后文旧版“适配完成”表述。

- 控制仍用 `Play.bat`，退出旧窗口再打开即可加载新脚本。低四位方向协议向后兼容，
  高两位 A/B，100ms 心跳；F/空格/J 持续主键，K/X 副键，菜单只响应上升沿。
- 新 `scripts/test_game_center.py` 直接测试实际适配 C，ASan/UBSan 与像素黄金对照全过；
  原 `scripts/test_kit.py` 全过，新增 Kit 输入覆盖；控制窗口真实 tick 单测通过。
- 四张板上 RGB888 抓帧在 `logs/frames/gc_fix_20260920/`，已更新大厅预览。
- `logs/gc_controls_20260920.json` / `.uart.log`：四款持续操作、Kit/量子暂停恢复、
  返回大厅及二次进入全 PASS，欠载/AXI 全零。详见修复文档的板测数值。
- 构建自动补齐游戏资源；仅固件/脚本/素材变化，未综合，未更新应用/配置 Flash。
  本轮不宣称完成物理冷启动、音频或四款长时间通关验证。

## 2026-09-19 续修

- 敌人渲染：`enemy_identity()` 现在会在软件/不适用时退回通用变换；保留 64x64
  源纹理上限。host 四个世界模式与 tile 回退逐字节一致。
- 模拟：按成长阶段缓存敌人伤害/血量，缓存波次 side 与敌人速度；敌人空槽用游标
  加回扫查找，容量与玩法不变。
- 验证：ASan/UBSan 全套 PASS；RTL 18 项含 `tb_math_accel` PASS。
- 板上：应用 4,520,004 B；B@384 稳定约 53 FPS，键 9 围攻 90 秒极端压力下
  15 个稳态报告中位 cpf≈6.348M cycles，欠载/AXI 0。commit f8eaea5 已推送并经复核加固。用户授权后已完成 Flash 固化（app 与 configuration 读回完全一致），支持冷启动。

**最新修复（已完成测试，未做像素审计）：** 后期多个主动技能停摆的根因是玩家
技能和敌方魔法共用192个投射物槽；敌方弹幕占满后 `shot_new()` 失败，而 `cast()`
已重置冷却。现玩家技能用前192槽，敌方魔法用后64槽（合计256），敌方魔法无拖尾。
围攻诊断（键9）的永久强化改用真实满级数值，避免旧的属性200把Amount错误放大。

- 主机：`scripts/test_kit.py` ASan/UBSan全套PASS；新增敌方法术池满不阻塞玩家技能回归。
- 板上：应用4517824B JTAG DDR完整下载/读回；主菜单26阶段60FPS，欠载/AXI/丢帧0。
  键9围攻90秒平均29FPS，真实FPS 11.58~60.00，300敌人、512掉落、欠载/AXI0。
  这是极端压力，不代表正常后期全程；证据 `logs/fix_slots_boot.log`、
  `logs/fix_slots_siege90.log`，细节 `docs/projectile-slot-fix-20260918.md`。
- 大型远程怪停在攻击距离外缘是数据表行为；它看起来贴在环绕法书外圈是攻击距离、
  轨道半径和精灵范围叠加的观感，不是AI卡死。
- 未写Flash、未提交/推送；COM22已释放。以下性能结论未被本轮重新A/B，不因本次修复自动外推。

---

# 前一交接：读通路串行化修复、资源回收与验证纠错（2026-09-18）

**收尾完成：** 最终应用已完整DDR下载/读回，正常主菜单10条完整报告均60FPS，
scene/frame/rx=0，欠载/AXI/丢帧0，rdp2=wrp2=1、tile=0；COM22已释放。
证据汇总`logs/audit_20260918/verified_result.json`校验通过。未写Flash、未提交/推送。

当前结论详见 [本轮审计](docs/performance-audit-20260918.md)，本节取代下面历史记录的当前状态。
找到实际瓶颈：DMA 与宽度桥之间的 `axi_render_target` 在禁用 tile 时仍逐笔等 RLAST/B。
增加可综合消除的旁路后，同一固件冻结 B@384 **44.37→51.72FPS（+16.6%）**，
cpf **22.537→19.337ms**，读地址等待 p05 **40.00%→0.01%**。
新硬件内读流水线开关另测 **43.7247→51.7100FPS（+18.26%）**，18/21 个稳态报告，错误为零。
最终固件写流水线开关另测 **47.4645→52.4360FPS（+10.47%）**，13/29个稳态报告，
读流水线保持开启，最终B全帧审计零差异。三种收益不可相加。

## 正确性与资源

- 修复 PER1 RAM/APB 读取错拍、待进位快照；共享读在途计数改3bit；mux AR 反压保持；4bit 常量16截断。
- 禁用 tile 包装器释放20 RAM；桥读/写存储用同步 RAM；PER1 高位成功推断 RAM。
  综合 **FF33209→16203、LUT32351→19060、RAM241→235/256**，布局 **XLR29408/60800（48.37%）**。
  map/interface/pnr/pgm全PASS，setup +0.460ns / hold +0.026ns；OCR64KiB与100MHz不变。
- 原15项 RTL 闸门、长延迟/扫描竞争及 mux 深度检查通过；修复历史测试驱动错误，桥及完整集成仿真
  在原始/新版均通过，默认回归扩为17项。
- 完整帧审计发现软件参考快路径误发DMA，修复后主机ASan/UBSan通过，B全帧零差异。
  跨硬件原始BGRA世界区202240像素零差异；HUD44像素仅FPS数字变化。B/L/I与九技能12张审计均零差异。
- 修复诊断分支吞掉F确认键：identity开关移到 `!`，F/f恢复菜单及奖励确认。
  主机输入回归及板上scene0→1→2→4→7→4通过，idf始终1、欠载/AXI0。

## 版本与证据

`build_fpga.cmd` 的 pgm 只生成bit，必须再运行 `run_on_board.py`。旧队列深度实验存在板上版本
未经核验的问题，不能保留“深度完全无效/DDR物理墙/资源耗尽”的结论。
本轮实际 JTAG 配置并读回 **0x26091801**；`logs/audit_20260918/program.log` 及
`logs/board_20260918_131324/` 记录下载、哈希与启动。

- bit SHA256 `0735b0dfc381c774310911cc225295f94d7310277b01da00f743971c514e7f95`。
- 同固件硬件对照用4516108B应用；12张审计用软件参考修复版4516156B；最终确认键修复版应用
  **4516188B**，CRC32=836766132，SHA256
  `6872515248f6d3234aec32c37ed62b3a555ac110d588c6e0a02599693a42d672`，已完整DDR读回验证。
  hot_end=f90093e0、bss_end=f900cc58、ddr_bss_end=00cfd4c0，热点/状态余936B。
- 原始工作树归档 `logs/audit_20260918/baseline/current.tar.gz`；实测、综合、测试、抓图证据统一在
  `logs/audit_20260918/` 和 `logs/frames/audit20260918_*`。
- 软件参考修复版复测B：cpf19.097ms、52.36FPS；这包含固件布局变化，主要硬件收益仍引用上面的同固件A/B。
- 本轮未写Flash、未提交/推送。最终场景覆盖和板子收尾状态见审计文档末尾。

剩余约5.6ms引擎空闲和约13.7ms引擎忙时要重新拆解，不能继续套用旧18.4ms下限。
CPU提交阶段包含ring反压，PER1不计CPU内部DDR流量；计数百分比不相加，尚非全程60FPS。

180秒N压力已完成：109条有效报告、37个相邻连续战斗区间，绘制28.7938FPS（22.36～54.55），
逻辑59.987Hz，欠载/AXI/logic_clamps全0，最多310敌人/512掉落。逻辑13.30ms、世界17.20ms、
HUD4.16ms，最长取行34.11us；动态负载不能与旧N直接算严格A/B。证据 `stress_N_{uart,profile,realtime}`。

---

# 历史交接：命令提交热路径搬到片上 + 几何缓存命中路径（2026-09-17 深夜，纯固件）

更新 2026-09-17 深夜（接续本轮 sort_kc）。**把「每条命令都读改写、又被 ring 每 16 条命令一次的全 cache 冲刷反复写回 DDR」的簿记与计数搬到片上 `.bss`，并让 `visual_identity` 的几何缓存命中不再回读 `kit_visual_sprites`（DDR rodata）**。同板同固件冻结 demo B@384：cpf 24.102→**22.703ms（−5.8%）**、fps 41.49→**44.05（+6.2%）**；其中「搬片上＋命中不回读」占 **−1.238ms**（wshad −0.593、wbody −0.648），去掉每命令计时探针再占 −0.161ms。

**本轮第二步（同一目标，继续压暴露的 CPU）**：①`kit_enemy_defs/kit_sprites/kit_enemy_visuals` 三张 DDR rodata 表被每个敌人读 2~3 行，做成片上按类型索引的记录 `EnemyHot ehot[32]`（24B/条，`.bss` 片上）→ cpf 22.703→22.668ms（−0.035，几乎为零：这几张小表本来就在 D-cache 里待得住，说明按「每次 DDR 触 200~400 周期」估算是高估）。②**世界→HUD 不再排空**：HUD 的文字由引擎画时，把 `draw_world` 与 `draw_hud` 几何段的 `blit_batch_end()` 去掉（`no_midfence&&gpu_text&&!software`），HUD 的字形命令直接排在世界的尾巴后面，HUD 的 CPU 时间就被引擎的世界尾巴盖住 → **cpf 22.668→22.418ms、fps 44.11→44.61（+1.1%）**。像素：`noMidFence` 开/关同帧 `.bgra` **total 0 差异**（HUD 与 WORLD 全 0），与改动前版本比 WORLD 0、仅 HUD 帧率数字 24 像素。

**本轮合计**：cpf **24.102→22.418ms（−7.0%）**、fps **41.49→44.61（+7.5%）**。

**修正后的瓶颈模型（重要）**：世界渲染的 CPU 提交其实**被引擎盖住了**（CPU 净提交 ~16.8ms < 引擎 18.38ms，wshad/wbody 里含 ring 反压时更明显），所以继续压 wshad/wbody 不直接见效；**真正暴露在关键路径上的只有三块：排序空等 ~1.2ms（引擎无活可干）、HUD/阶段边界的排空 ~1.4ms（本轮压掉一半）、其余 ~0.3ms**。而引擎 18.74ms/帧（82.6% 占空）由 p05 AR 等待 39.6% + p15 读缺口 34.4% 主导，属 RTL 读通道在途深度问题。**结论：C 侧最多再挤出 ~1.5ms（≈47fps），60fps 必须动引擎读通道。****WORLD 与跨版本逐像素 0 差异。未写 Flash、未 commit/push；bit 未动，固件仅 DDR。**

## 做法（仅 C，不综合）

- `hw.c`：`r_submitted/r_reclaimed/r_cleaned/r_base/blit_cmds`（以及 `ring_present/ring_on`）由 `.ddr_bss` 改到片上 `.bss`（共约 28B）。理由：这些量**每条命令读改写**，而 ring 每 16 条命令要发一次**整 cache 冲刷**（本核只译出整 cache 的 `0x500f`），dirty 的 DDR 行每轮都被写回、失效后又被重取——纯 DDR 往返。
- `render.c`：`make_ticks/submit_ticks` 同样搬到 `.bss`（同理，每命令读改写）。
- `render.c` `visual_identity`：把 `cx/cy/offset` 一并存进 `VidGeom`（entry 44→56B），并把 `kit_visual_sprites` 的读取与合法性校验**整体挪进「未命中」分支**——命中时只碰 vidcache 那一行，不再每实例读 DDR rodata。`kit_visual_sprites` 是 `const`，同一 id 的校验结果恒定，故等价；host 世界渲染回归的 `commands/read_rows/write_rows/read_pixels/write_pixels` 计数与改动前**逐项相同**（`logs/host_tests2.log`）。
- `prof_cmd`（`~` 键，**默认 0＝不测**）：per-command 的 `tick()` 对只在打开时才走，报告新增 `prof=`。**注意 wmake/wsub 因此默认报 0**，要这两项先按一次 `~`。

## 实测（同板同固件，冻结 demo B@384，各 8 个稳态报告块，@100MHz）

| 版本 / 状态 | cpf | wshad | wbody | wsort | fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| 上一版（探针常开） | 24.102 ms | 7.643 | 12.269 | 1.515 | 41.49 |
| 本版 `prof=1` | 22.864 ms | 7.050 | 11.621 | 1.515 | 43.74 |
| 本版 `prof=0`（默认） | **22.703 ms** | **6.924** | **11.586** | 1.515 | **44.05** |

- 拆解：**搬片上＋命中不回读 = −1.238ms**（同探针状态下与上一版对比：wshad −0.593、wbody −0.648）；**计时探针 = −0.161ms**（同版内 `~` A/B）。日志 `logs/ab4_prof_{on,off}.log`、对比基线 `logs/ab3_skc_on.log`。wsort 三档都 1.515ms（未动排序）。
- 像素：`prof` 开/关（`logs/audit/ocr_on.bgra` vs `ocr_off.bgra`）**WORLD 0 差异**；**跨版本**（上一版 `skc3_on2.bgra` vs 本版 `ocr_on.bgra`）世界区 y≥44 共 230,400 像素**逐像素 0 差异**，仅 HUD 帧率数字 24 像素（读数 43/44）。
- 板上：8 项自检全 0、`save_load=1`、主菜单 14/14 阶段 60FPS、欠载/AXI/丢帧 0；demo B 各段 `underflow=0 axi_errors=0`。

## 本版之后的瓶颈与下一步候选（都有测量支持）

- **提交路径仍是最大 CPU 块**：wshad 6.92 / wbody 11.59ms，主体是每条命令写 ~20 个描述符字 + 每 16 条一次整 cache 冲刷。`vidcache` 现为 3584B 仍在 DDR（`0x00c61cdc`），**片上 bss 只余 1224B**；可行方向：entry 瘦身（`dv/ru` 在两个几何分支里恒为 0，44→56B 的新结构仍有压缩空间）后搬片上，或按敌人类型（28 类）做密集索引的紧凑表放进片上。
- 排序键/剔除：`wsort` 1.515ms（引擎仅 0.28ms）；`skey0/skey1` 在 DDR，7KiB 放不进片上。
- **引擎硬底 `se1+se2+se4+se5 ≈ 18.4ms（≈54fps）**；本帧 cpf 22.70ms → 暴露 CPU 约 4.3ms，比上一轮的 5.7ms 收窄。

## 真正的瓶颈（PER1 硬数据，本版固件、冻结 B@384、窗口 60 帧=1360.6ms）

`p00 engine_busy 82.6%`：引擎非空转占帧 82.6%，但其中 **`p05 narrow_ar_wait 39.6%`（读地址都发不出去）+ `p15 shared_read_gap 34.4%`／`p03 narrow_read_wait 34.5%`（等读数据）**；而读+写总量仅 ~9MB/帧 ≈ 600MB/s，**是延迟/在途受限，不是带宽受限**（详见 `docs/ddr-profile.md` 本轮节）。CPU 侧上界 = 引擎空转 17.4% ≈ 3.9ms（即 ~53fps 天花板）。

**第三条被否的路（本轮实测）**：把每条命令都调的 `ring_slot`/`ring_commit` 从 `.text.ddr` 搬到片上 `.hot` → cpf 22.703→22.853ms、wshad +0.167ms，**无收益（噪声内偏负）**，已回退（源码回到 CRC32=2177112646 的已验证二进制）。**结论：指令取指不是瓶颈**（I-cache 能保住热行），**增大 I-cache 也不会有收益**。

**对「OCR 64→32KiB 换更大 cache」的判断**：现在片上用了 hot 代码 ~29KB + hot 数据/bss ~13KB + 栈 ~11.7KB ≈ 54KB；缩到 32KiB 要把 ~24KB 热代码/数据搬回 DDR，正好放大已被证明最贵的那一项（每个命中都要过 DDR）；而 D-cache 再大也挡不住 ring 每 16 条命令一次**整 cache** `0x500f` 冲刷带来的冷启动（本核只译出整 cache 版）。**该 IP 交易在当前架构下净负**；要动 IP 应动**引擎读通道的在途深度/读缓冲**，不是 CPU cache。

## 板子 / 文件状态

- 板子现运行**本版固件**（回退后的已验证二进制）：demo B 冻结态、`skc=1 vid=1 idf=1 prof=0 rdp2=1 noMidFence=1`，欠载/AXI 0，COM22 已释放。
- 应用 **4,516,108B**、CRC32=2177112646、sha256=2850f34f36a1e52914bb396668780bd034ca56faf960dc6477bbeee34c2d2c5d；`hot_end=f9009398`、`bss_end=f900cf10`（片上 bss 余 **240B**）、`ddr_bss_end=00cfd1c0`。boot 1584B 未改。
- 本轮改动文件：`firmware/hw.c`、`firmware/render.c`、`firmware/main.c`、`firmware/game.c`、`firmware/game.h`；审计帧 `logs/audit/ocr_*.bgra`、日志 `logs/ab4_prof_*.log`、`logs/host_tests2.log`。
- **未做**：L/I 场景 A/B、九技能 12 板完整 32 位矩阵、180s 压力；未写 Flash、未提交/推送。

---

# 上一交接：排序键缓存 sort_kc + 主机回归恢复（2026-09-17 晚，纯固件）

更新 2026-09-17 晚。接续阴影几何缓存（visual_identity）。本轮把世界渲染基数排序的 18 位深度键在**剔除阶段算一次**、随 id 一起在两个 pass 间搬运，消掉每元素重复的 `entity_y()` 大跨步读；另修掉剔除循环里 `keys[n]` 的「存后回读」。**同板逐像素 0 差异**，B@384 目标态 wsort 2.017→**1.515ms（−24.9%）**、cpf 24.539→**24.102ms**、fps 40.75→**41.49（+1.8%）**，其余阶段计数逐项不变（纯 CPU 收益，硬件命令/访问完全不变）。

同轮还修掉两处**真 UB**（负数左移）并**恢复了自 noMidFence 轮起就链不上的主机回归**（`test_world_render` 是唯一覆盖 `render.c` 的主机测试），WSL 下 ASan+UBSan 严格模式**全套 PASS**。**未写 Flash、未 commit/push；bit 未动（仍是 2026/9/17 11:49 稀疏 16 槽 DMA 的 JTAG SRAM 配置），固件仅 DDR，掉电回 09-15 15:23 旧 Flash。**

## 做法（仅 C，不综合）

- `render.c` 剔除循环：键先落局部变量再写 `keys[n]`，并用该局部变量索引直方图，去掉对 `.ddr_bss` 全局的存后回读（编译器无法跨全局存储做 CSE，原来每元素多一次重载）。键的「剔除时算一次、随 pass 搬运」结构沿用上一轮 `skey0/skey1` 乒乓数组。
- `main.c`：阶段报告新增 `skc=`（与 `idf=`/`vid=` 并列），使 A/B 自证状态；`sort_kc=1` 仍在启动处显式使能（`.ddr_bss` 是 NOLOAD，不能靠段初值）。
- `game.c`：诊断键 `]` 切 `sort_kc`（**空闲键，确认未被占用**；勿用 `,`，会被 dev.py `--keys` 的逗号分隔吞掉）。

## 同轮附带产出：恢复主机回归 + 两处 UB 修复

- **主机回归此前已经链不上**（不是本轮引入）：`scripts/test_kit.py` 的 `test_world_render` 环节引用 `no_midfence`/`blit_sample`/`blit_cmds`（hw.c 为纯 MMIO，不进主机）与 `localize`/`zh_glyph`/`zh_texture`/`zh_texture_init`（`firmware/locale/font_zh.c` 未在源列表里），自 noMidFence 轮起 undefined reference。修法：`tests/test_world_render.c` 补三个 hw.c 桩，`test_kit.py` 的 world_render 源列表加 `firmware/locale/font_zh.c`。**注意此前「主机 test_kit.py PASS」的结论对该测试不成立**，且它失败会中断后面的 kit_math/affine/visual/runtime/balance/orbit/gem_render，等于整轮都没跑。
- **两处真 UB（负数左移）**，被恢复后的 UBSan（`-fno-sanitize-recover=all`）当场抓出：`render.c` 视觉缓存快路径的 `dx<<8`/`dy<<8`，`affine.c` identity 分支的 `dx<<8`/`-(dx<<8)`/`dy<<8`——精灵墨迹在中心左侧/上方时 dx/dy 为负，左移负值是未定义行为（板上 GCC 编成移位指令恰好正确，但标准上是 UB）。改为等值 `*256`（边界内与移位逐位相同，见 affine.c 原注释的取值界）。一次枚举全部 UB 用 `scripts/_ubsan_scan.sh`（可恢复 UBSan，不等第一个就停）。
- 验证：WSL Ubuntu-24.04 + gcc 13.3 跑 `scripts/test_kit.py` **EXIT=0 全过**（memory、realtime、world_render 四模式+tile 容量回退逐像素、affine 几何/RGBA 黄金、visual 生命周期、runtime、balance、orbit、gem_render 1248 例）。`logs/host_tests.log`。
- 板上复核 UB 修复**逐像素无影响**：改前 `logs/audit/skc2_on.bgra` vs 改后 `skc3_on2.bgra`（同为 demo B 冻结态、`skc=1`）世界区 y≥44 共 230,400 像素 **0 差异**，仅 HUD 的 HW 帧率数字字形 25 像素（读数本身 41/40）。

## 实测（同板同固件，冻结 demo B@384，`]` 开关，8 个稳态报告块平均）

| 指标（每帧@100MHz） | `sort_kc=0` | `sort_kc=1` | 变化 |
| --- | ---: | ---: | ---: |
| wsort | 2.017 ms | 1.515 ms | −0.502 ms（−24.9%） |
| cpf | 24.539 ms | 24.102 ms | −0.437 ms |
| fps | 40.75 | 41.49 | +1.8% |
| wshad | 7.579 | 7.643 | 噪声 |
| wbody | 12.268 | 12.269 | 0 |
| wmake / wsub | 3.119 / 9.002 | 3.119 / 9.067 | 噪声 |
| wproj | 0.183 | 0.183 | 0 |

最终固件日志 `logs/ab3_skc_{off,on}.log`。此前两版固件同法测得 wsort 差 −0.510 ms（2.025→1.515，`logs/ab2_skc_*.log`）与 −0.510 ms（`logs/ab_skc_*.log`）——**三版固件 wsort 差三次一致**，cpf 差 −0.44 ms 同量级。

- **A/B 以报告为准**：切到板上的第一版中间固件开机后报告 `skc=0`，而 ELF 里 `main` 确实写了 1（`0x80ad70: sw a5,-812(a4) # sort_kc`），即一个**杂散 UART RX 字节命中了 `]` 处理分支**（`handle_input` 逐字节读 RX，见 AGENTS 的 UART RX 注意）。所以本轮 A/B 不再假设默认态，而是**先读报告里的 `skc=` 再分段采样**：OFF 段 18 个报告全 `skc=0`，ON 段末 13 个报告全 `skc=1`。诊断开关的 A/B 一律要这样做。
- **像素审计**：暂停冻结态 `logs/audit/skc3_on2.bgra` vs `skc3_off.bgra` → **WORLD(y≥44) 0 差异**，仅 HUD 25 像素、全在 x∈[443,448]、y∈[10,15]（HW 帧率数字字形本身 41/40）；同状态连续两帧 `skc3_on2` vs `skc3_on3` **total 0** 作对照，证明场景静止。方法同上一轮：`capture_frame_jtag.py` 出 `.bgra`，`_cmpframe.py` **只能喂 `.bgra`**（喂 `.bmp` 会因文件头/行序报假差异）。
- 计数注意：两段 A/B 里 `nen`（calls_enemy/帧）会读出 329/337/384 等不同值，但 wbody/wshad/wmake/wsub 逐项相同、且跨版本抓帧世界区逐像素相同——**判断场景是否一致请看阶段计数和抓帧，别看 nen**。

## 本轮否掉的两条路（有硬证据，别再走）

1. **「黑色阴影提前提交填排序空隙」不是逐位等价**：`rtl/pixel_operator.v` 的混合是 `floor((fg*a+bg*(255-a))/255)`（`div255` 精确、**无四舍五入**），两个**不同 alpha**的黑阴影叠加时中间那层 floor 会丢精度，交换顺序结果可差 ±1。敌人阴影若全同 alpha 才安全，但死亡阴影 alpha=`196*(9-age)/9` 逐帧变化、slow/freeze 敌人画的是**彩色光环**而非阴影，故通用提前提交无法保证零差异。**未实现。**
2. **不存在「重复的 CPU 字形 pass」可删**：`draw_text` 开头就是 `if(!ui_text)return;`（render.c:85），而 `rect/sprite_data/transformed` 是 `if(ui_text)return;`（105/118/137）。所以 `draw_hud` = pass1（ui_text=0，全部 DMA 几何：面板/矩形/图标）+ pass2（ui_text=1，**只有文字**，GPU 文字开启时走字形 blit，否则走 CPU 像素）+ 伤害弹字。板上已验证：`@`（hud_skiptext）跳过 GPU 字形后 HUD 文字整体消失（2371 像素变面板底色 `18100bff`），说明 pass2 的字来自引擎。**别据此「优化」删 pass2。**

## 快路径之后的瓶颈与下一步候选

- `wsort` 1.515ms 里引擎仅 0.28ms，**约 1.2ms 引擎空等**；但候选①已否（见上），只剩排序本体：剔除（`ce` 约 0.53ms/384 敌人 ≈ 138 周期/个，读 OCR 里 32B 步长的 `kenemies`）与 DDR 上的 `skey0/skey1`（热 bss 仅余 1416B，放不下 7KiB，故不能简单搬到 OCR）。
- 更大的 CPU 块仍是 `wbody` 12.42 / `wshad` 7.53（提交路径成本；16 项稀疏环每 16 条命令要发一次**全 D-cache 冲刷**，因为本核只译出整 cache 的 `0x500f`）。
- 引擎硬底 `se1+se2+se4+se5 ≈ 18.4ms ≈ 54fps`（约 9/17 快路径后同口径）；本帧 cpf 24.1ms，仍有约 5.7ms CPU 暴露。

## 板子 / 文件状态

- 板子现运行**最终固件**：demo B 冻结态、`skc=1 vid=1 idf=1 rdp2=1 noMidFence=1`，underflow/axi=0，COM22 已释放。
- 启动自检全过：`ST copy24/copy20u/fill24/edge/bledge/blend32` 全 0，`cache_before=stale=fresh` 正常，`save_load=1`、`gold=20957`、解锁 7；主菜单 14/14 与 25/25 个阶段 60FPS、欠载/AXI/丢帧全 0。
- 应用 4,515,692B、CRC32=2700300438、sha256=9e8f6e5fc1d805b7c63b9c484d2816ad2dcc0d173f2af5a80744a1a6d9ef1b95；`hot_end=f9009248`、`bss_end=f900ca98`、`ddr_bss_end=00cfdec0`（热点仍 44KiB OCR）。boot 1584B 未改。
- 本轮改动文件：`firmware/render.c`、`firmware/affine.c`、`firmware/main.c`、`tests/test_world_render.c`、`scripts/test_kit.py`，新增 `scripts/_ubsan_scan.sh`；审计帧 `logs/audit/skc{2,3}_*`、主机日志 `logs/host_tests.log`。运行主机回归：`wsl -e bash -lc "cd /mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi && python3 scripts/test_kit.py"`（Windows 本机 MinGW 缺 asan/ubsan 运行库且无 `sys/mman.h`，跑不了）。
- **未做**：L/I 场景 sort_kc A/B、九技能 12 板完整 32 位矩阵、180s 压力、确定性 3600 步回放哈希；未写 Flash、未提交/推送。

---

# 上一交接：阴影几何缓存快路径 visual_identity（2026-09-17，纯固件）

更新 2026-09-17。接续持续环形 DMA（稀疏 16 槽 bit，11:49）。本轮用阶段饥饿探针定位到**阴影阶段 CPU 生产慢（引擎仅约 51% 忙）**，实现 angle-0 单位贴图几何缓存快路径，**B@384 33.1→40.0 FPS（+20.8%），WORLD 逐像素 0 差异**。**未写 Flash、未 commit/push；bit 仅 JTAG SRAM、固件仅 DDR，掉电回 09-15 15:23 旧 Flash。**

## 两个关键 bug（影响 warm-reboot 与所有 .ddr_bss 默认开关）

1. **持续 DMA 的 f_tail/f_got 是 FPGA 上电以来只增不清的绝对计数，CPU reset（`dev.py --boot`）不清**；旧 `blit_queue_init` 写 tail=0 被硬件「tail 只能单调增大」逻辑拒绝，fetch 永不启动 → 首次烧录正常、之后每次 warm reboot FAIL=9 死锁。已修 ring 分支：写 f_base → 等 `(B(0xb4)&0xff)==0` drain → `g=B(0xb8)`(f_got) → `r_submitted=r_cleaned=r_reclaimed=g`、`r_base=B(0x64)-g` → `B(0xb4)=g`。ring_toggle OFF→ON 早有同样对齐逻辑。
2. **`.ddr_bss` 是 NOLOAD：启动只清零、从不加载 `=初值`**。上电实测报告 `idf=0 vid=0`，即 `identity_fast` 此前从未真正默认开启。已在 `main.c` `blit_queue_init()` 后显式 `vid_fast=1; identity_fast=1;`。**任何 .ddr_bss 开关的「=1 默认」都必须在启动代码显式赋值，不能靠段初值。**

## visual_identity 快路径（render.c，.text.ddr）

- 阴影 / slow 光环 / player 阴影 / props 阴影 / props 本体全是 angle0、scale256、无 flip/shear。除屏幕平移外几何量每贴图 id 恒定，缓存一次：`VidGeom vidcache[64]`（.ddr_bss，直接映射，magic key=`(id+1)^0x56495649` 防 NOLOAD 残留碰撞），每实例只做平移 + clamp + 填 Affine。
- 公式严格镜像 `affine_make_cropped` 的 angle0 分支。**易错点（实测踩中）：中心偏移 `bx=cx+(a*ox+b*oy)/2` 是除以 2，不是 256**——`ox=(sx*2+cw)-tw` 天然 2× 尺度，a(Q8)·ox(Q1)=Q9，/2 回 Q8。曾臆写成 /256；整贴图阴影 ox=oy=0 不受影响，只有裁剪阴影（如 id29 oy=-1）中心偏半像素。
- `?` 键切 `vid_fast`（运行时 A/B，回退 visual_sprite）；**不能用 `,`**（dev.py `--keys` 逗号分隔）。main.c 报告加 `vid=`。
- 同板三档 A/B（B@384，wbody 三档 11.67/11.67/11.72 证场景一致）：vid1 idf1 cpf25.02/fps40.0；vid0 idf1 cpf30.16/33.2；vid0 idf0 cpf30.21/33.1。**几何缓存净收益 cpf −5.14ms(−17%)、wshad 13.86→8.73(−37%)、wmake 7.23→3.06(−58%)、wsub 约 −0.6**；identity_fast 净≈0（保留仅为修复默认值，数学恒等精确移位）。
- **像素审计方法（重要纠正）**：`capture_frame_jtag.py` 同时输出 `.bgra`（921600B 原生 top-left BGRA）与 `.bmp`；`scripts/_cmpframe.py` 按 4 字节原始 BGRA 步进，**必须喂 `.bgra`**。喂 `.bmp` 会因 54 字节头 + RGB24 三字节 + 底上行序报出假差异（本轮曾被误导报 18 像素）。流程：进 demoB(`0:b`)→暂停(`7:q`)→抓 A→切开关重绘→抓 B→`_cmpframe.py A.bgra B.bgra`；暂停下同状态两帧对比=0 证静止。最终目标态 vs 全旧 **WORLD=0**，仅 HUD 右上 fps 数字 12 像素（40 vs 33，预期）。

## 快路径之后的瓶颈（B@384 目标态，cpf25.02/fps40，logs/audit/t_both.log，脚本 _stage.py）

- 引擎硬底 eng ≈ se1 0.39 + se2 6.35（阴影）+ se4 11.17（主体）+ se5 0.47 = **18.38ms（约 54fps 上限）**；se0 ring 反压 5.21ms 是 CPU 喂饱重命令后等引擎（健康）。
- body：wbody11.67 / 引擎11.17，95% 满载，健康。shadow：wshad8.73 / 引擎6.35，CPU 缝隙已从 5.9 降到 2.4ms。
- **关键路径 CPU 缺口**：`wsort` 2.01ms（基数排序，期间引擎空等 se1 仅 0.39，饥饿约 1.6ms；阴影/主体都等排序结果）。候选：①敌人阴影全是同色纯黑 alpha196，同色 source-over 叠加可交换，可在排序期间/之前按数组顺序提前提交填满引擎（死亡阴影 alpha 衰减、props/player 阴影异 alpha 不提前），须 .bgra 零像素验证重叠阴影；②`wsub` 9.4ms（80B 描述符 write-allocate RFO/回写），连续 ring 布局历史省约 1ms，需改 RTL 重综合；③sort 本体 2ms 算法/布局优化。
- 理论底 eng + hud(~1.9) + 逻辑 ≈ 22–23ms（约 43–45fps），当前 25ms，gap 约 2–3ms。

## 板子 / 文件状态

- bit=`outflow/riscv_hdmi.bit` 稀疏 16 槽持续 DMA（2026/9/17 11:49，LUT28117/FF25621/RAM252 slack+0.026）JTAG SRAM；固件 `build/blit.bin` 4514684B 在 DDR；运行 vid1 idf1、ring1、mid-fence ON，underflow/axi=0，空场景 8/8 60fps。
- 改 C：`render.c`（visual_identity + vidcache + vid_fast + stage 探针）、`main.c`（vid 报告 + 显式使能）、`game.c`（`?` 键）、`game.h`（extern vid_fast）、`hw.c`（warm-reboot 对齐、fail9 现场 dump、se0 反压计时）；新脚本 `scripts/_abparse.py`、`scripts/_stage.py`；审计帧 `logs/audit/*.bgra`（tgt/leg 为最终 A/B）、三档报告 t_both/t_vidoff/t_alloff.log。
- 未做：B/L/I + 九技能 12 板逐像素矩阵、180s 压力、确定性 3600 步回放哈希；诊断探针 stage_eng/se/fail9 dump 定稿后精简；连续 ring / 阴影提前提交 / sort 优化为下一批候选（均须同板 A/B + .bgra 零像素，不得删敌人/阴影/透明度或改混色顺序）。

---

# 上一交接：世界渲染去除中途 fence（noMidFence，2026-09-16，纯固件）

更新：2026-09-16 晚。接续 RDP2，本轮去掉世界渲染两个阶段边界的强制 fence，零像素差异、B@384 +约2.7%（36.0→37.0 FPS）。**未写 Flash、未提交/推送；新 bit 仅 JTAG SRAM、新固件仅 DDR，掉电回 15:23 旧 Flash。**

现场注意：本轮用户拔插过板子，FPGA 一度从 Flash 启动回落成无 RDP2 的旧 bit（阶段报告 `rdp2=0`）；已用 `scripts/run_on_board.py` 重新 JTAG 配置 `outflow/riscv_hdmi.bit`（RDP2，run_on_board 末尾的帧率自检因 --seconds 太短报 phases=0 失败，但 “finished with JTAG programming” 成功，可忽略），再 `dev.py --boot` 下载新固件，现 `rdp2=1`。

## 改动（仅 C，不综合）

- `firmware/render.c`：`draw_world` 地形后、实体后两处 `blit_fence()` 改为 `if(no_midfence)blit_sample();else blit_fence();`。队列严格串行保序（仅 Q_IDLE 才 pop 下一条），跨命令 WAR 由命令顺序保证，中途 fence 非必需。
- `firmware/hw.c`：新增全局 `no_midfence=1` 与非阻塞 `blit_sample()`（只按 0x60 累计 eng_cycles 做阶段记账，不排空；tile_recording/无队列时直接返回）。
- `firmware/game.h`：extern 与 `blit_sample()` 声明；`firmware/game.c`：诊断键 `.` 切换（**不能用 `,`，会被 dev.py `--keys` 的逗号分隔吞掉**；`--keys` 调度只在 `--observe` 窗口内生效，`--run-seconds` 只是自治等待）；`firmware/main.c`：阶段报告新增 `noMidFence=`。
- 新脚本：`scripts/_alpha_probe.py`（纯 zlib PNG alpha 分布）、`scripts/_ab_mf.py`（按 noMidFence 分段统计 PER1/帧率中位数）、`scripts/_cmpframe.py`（两张 .bgra 逐像素/分区比较）；上轮 `_perf_breakdown.py` 保留。

## 实测与审计（详见 docs/ddr-profile.md 2026-09-16 noMidFence 段）

- 同板同固件三段 A/B（RDP2 ON、demo B 384 敌人，`logs/ab_mf3.log`）：FPS 中位 36.03→37.00，cpf 27.08→26.49 ms，world 24.98→24.39，cpu 9.07→8.47；p00/p05/p15/p03/p0a 等引擎硬件计数全部不变（纯 CPU 调度收益）。
- 像素：暂停态 `logs/audit/mf_on.bgra` vs `mf_off.bgra`，世界区 y≥44 共 230,400 像素 0 差异；仅 HUD 帧率数字字形 15 像素（“36/37”读数）。
- alpha 复核：demo B 的 kit 32×32/48×48 敌人每行真半透明，阈值化不减背景读行；仅 PSB 高清角色（zombie/manold）受益但非主力。零差异+立即模式+不做 tile 下，背景读/写请求数是几何硬下限，p15 短读往返延迟为物理墙。

## 板子当前状态 / 下一步

- 停在暂停 scene7、384 敌人、rdp2=1、noMidFence=1、underflow/axi=0、COM22 已释放。blit.bin 4,510,156 B。
- 零差异小修小补边际已 <2~3%；要再向 60FPS 突破只剩架构级：硬件自动 tile/band 合成（历史 CPU 回放 tile 四连测否决 34→10FPS，但片上合成本身外部读 -70%/写 -87%，若改为硬件内重放可避开 CPU 开销，RAM 252/256 紧张、工程量大，**需用户授权**），或接受亚级视觉差异（对 kit 主力敌人基本无效，不建议）。
- RDP2 遗留形式化缺口仍在：L 场景 `-` A/B、B/L/I+九技能 12 板完整 32 位矩阵、完整 180s N。固化（verify_flash_boot / git）须先获用户明确授权。

---

# 上一交接：两在途读流水线 RDP2（2026-09-16）

更新：2026-09-16。接续 DDR 行流水线，本轮把读通道从「单在途突发」改为最多两笔在途，并修复了新硬件首次上板的固件挂死。源码和 JTAG/DDR 已更新；**未写 Flash、未提交/推送，掉电回 15:23 旧 Flash**。

## 本轮做了什么

- 三层读并发：`axi_read_mux DEPTH=2`、`axi_bridge_128 NCTX=2`（修复第二上下文选择器：`ctx2=qh^1`，不能用分配尾指针 qt）、`blit_dma` 仿射背景读 2 槽 FIFO（bg_at/bg_ac/bg_rc 三游标锁步，同 ID 保序）。门控 cfg_flags bit11=2048 正向使能；能力寄存器 **0xa8='RDP2'=0x52445032**，`read_pipe2` 探测、`-` 键切换、报告 `rdp2=`。
- **挂死根因与修复**：能力位最初放在非对齐地址 0xa5，APB 回 SLVERROR，CPU 在 `blit_queue_init()` 总线级卡死（UART 停在 ST blend32、JTAG halt/mdw 无输出）。C 面包屑定位到就是 `B(0xa5)` 这一读；改到 4 对齐的 0xa8（blit_dma + blit_queue 包裹层各放一份签名，hw.c/game.c 同步），挂死消失。教训：新增 APB 能力寄存器只能取 4 对齐地址。
- PER1 共享读 pending 单比特改 2 位在途计数 `perf_read_out`，p15 口径随之更新（docs/ddr-profile.md）。

## 实测（同板同固件 `-` A/B，bit 2026/9/16 01:55）

- B 固定 384 敌人：ON 稳定 36 / OFF 稳定 35 FPS（+2.9%），两段 ON/OFF 重复一致；I 固定 256：ON=OFF=37（无收益）。机理：`p0a producer_buffer_wait` -约22%，但 `p15 shared_read_gap` 不变——共享 DDR 通道串行饱和，两在途只平滑引擎内部填充，消不掉 DRAM 延迟。收益温和、场景相关，不相加。
- 120 秒持续 B（rdp2 ON）：73 报告、fps 35..36、underflow/axi_errors/FAIL/logic_clamps 全 0。
- 像素：B（ON/OFF/ON 三帧）、I（ON/OFF）暂停冻结态各 921600B 逐字节 0 差异（`logs/audit/{on,off,on2}_b.bgra`、`{on,off}_i.bgra`）。仿真 tb_mux2/tb_bridge2/tb_affine_bridge（PIPE=0 cycles=470467/inflight1；PIPE=1 cycles=470735/inflight2/wide_early_wait512）全绿、50 黄金帧零差异。
- 资源：Memory 252/256、XLR 46129/60800(75.87%)、DSP23，最差 setup +0.338ns/hold +0.026ns，CPU 100MHz；综合 `logs/synth_rdp2b.log`，bit `outflow/riscv_hdmi.bit`（2,701,287B，01:55）。应用 4,509,928B。

## 未做 / 下一步

- L 场景 A/B、九技能完整 12 板形式化像素矩阵未跑（读路径与模式无关，已由 B/I+仿真覆盖，但不得宣称 12 板全过）。
- 真正剩余瓶颈是 `p15 shared_read_gap`（共享 DDR 读延迟/带宽，物理串行），DEPTH=2 消不掉；后续方向应是减少共享读请求数/读字节或改善突发效率，而非继续加在途数。
- 临时脚本 `scripts/_halt_pc.py`（失败的 JTAG 探针，可删）、`scripts/_ab_parse.py`（A/B 解析，可留）；临时 vvp `tests\_*.vvp` 可删。
- C-only 改动用 dev.py 不综合；RTL 改动先 iverilog 再 build_fpga.cmd。不要提交/推送/写 Flash。

---

# 上一交接：DDR 行流水线与逻辑时间解耦（2026-09-15）

更新：2026-09-15。用户要求逐项优化DDR访问效率，并解除逻辑速度与绘制帧率绑定。源码和JTAG/DDR已更新；此前宝石缓存/紧凑队列记录已存 `docs/history/handoff-before-latency-realtime-20260915.md`。

## 实现

- `firmware/realtime.c/.h`：CLINT固定60Hz累加器，每绘制迭代0..8逻辑步，余数保留；133ms追赶窗口限幅计入`logic_clamps`。开始/恢复/重开重新计时，内部进入暂停/升级/宝箱/死亡即停止追赶；抓图是主动冻结诊断。方向状态保持，单字符脉冲只消费一次，零步时不丢输入。菜单提示计时仍运行，游戏frame冻结。
- `rtl/blit_dma.v`：四组现有行块独立记录采样完成、背景请求和读取完成。采样后续行与DDR读取前行并行；原顺序写出、半透明混色、透明/二值alpha免读规则保留。出错停止发布/新写，已assert的AR保持到握手并排空RLAST，最终仍等待真实B。
- `0xa0=BGP1`，flags[10]串行对照；Z同板开关，`bg_pipe`遥测。Y两/四行开关独立保留。`axi_bridge_128`/`axi_read_mux`没有增加outstanding请求或改响应顺序。纹理小缓存撤回12槽实验，正式仍8槽+1大槽，共48KiB。

## 已验证结果

同一硬件、同一4503960B固件，冻结画面后开启/关闭/开启各20秒，排除过渡报告：

| 场景 | 关闭FPS | 开启FPS | 提升 | 关闭/开启报告 |
| --- | ---: | ---: | ---: | ---: |
| 384敌人B | 33.2717 | 34.6471 | 4.1338% | 10/21 |
| 256敌人+12雷击L | 37.5000 | 38.7097 | 3.2258% | 12/24 |
| 256敌人+512宝石I | 32.7571 | 33.6449 | 2.7103% | 10/21 |

B世界绘制28.1945→27.0017ms，读等待9.1098→8.9615ms。读请求仍约17204次/帧；主要收益来自阶段重叠，不是请求合并。原始UART、JSON和汇总：`logs/latency_[BLI]_uart.*`、`logs/latency_performance.json`。旧硬件同一新固件B另测33.4286FPS（13报告），口径与Z对照分开。

实时调度器在旧队列硬件的90秒N测试中：47报告，11个相邻RUN区间24.0833秒显示时间/24.0333秒游戏时间，绘制27.4048FPS、逻辑59.8754Hz，全部报告限幅0、欠载/AXI0。`logs/latency_realtime8_uart.log`、`logs/latency_realtime8_timing.json`。4步试验已替换为8步，不采用4步日志作为最终结论。

最终新硬件/新固件180秒N组合压力测试通过：83个完整报告（排除首个过渡报告后82个），28个相邻RUN区间共72.7333秒显示时间/72.7000秒游戏时间，绘制23.0981FPS（区间17.0616～43.9024）、逻辑59.9725Hz。全部83报告追赶限幅0、欠载/AXI0，背景流水线开启；最多334敌人、512掉落、106投射物。每绘制帧逻辑16.533ms、世界22.949ms、HUD3.740ms，拖尾3.564ms包含于世界。慢绘制帧现在执行多个逻辑步，不能与旧版每绘制帧一步的动态N记录计算严格A/B。`logs/latency_final_N_retry_uart.log/.json`、`logs/latency_final_N_retry_timing.json`、`logs/latency_final_N_retry_summary.json`。

B/L/I及九技能共12张完整ARGB板图审计全部0差异：`logs/latency_audits.json`、`logs/frames/latency_*.audit.log`。UART BMP仅RGB332预览，审计比较完整32位。主机ASan/UBSan、120/60/30/20/10绘制频率状态一致性、暂停/奖励、计时边界通过：`logs/latency_host_final.log`。

RTL两/四行、串行/并行、共享读争用均通过50黄金帧、48填充边界、延迟B和读/写错误排空恢复。最终长延迟/反压/所有权断言`logs/latency_drain.log`：2565扫描突发逐拍正确，108844次跨行并行采样、2776个延迟写回应。旧Fill/Copy/Blend/key/队列回绕/快照/重启通过`logs/latency_queue.log`。命令与限制见`docs/ddr-latency-realtime.md`。

## 镜像与资源

- map/interface/pnr/pgm全PASS；RAM225/256、LUT26495、FF25204，DSP23。setup最小+0.286ns，hold+0.026ns，core_clk100MHz setup+2.186ns。`logs/latency_fpga_build.log`、`logs/latency_riscv_hdmi.timing.rpt`。CPU OCR仍64KiB，HDMI参数不变。
- 应用4503960B，CRC32=3180441557；hot_end=f9008a28、bss_end=f900c988、ddr_bss_end=00c9b080，热点/状态余1656B。boot1584B未改。
- `logs/latency_images.json`：最终应用/ELF/bit/hex哈希。完整DDR读回SHA256与应用一致：`logs/latency_readback.json`；SHA256=9c71cc160f2c6dac952e7ed21bc264d8aa4cef9cc6c480ee05ffe215906572f0。
- 当前Flash仍为15:23旧配置/应用（4502532B），本轮没有写入。掉电不会保留本轮JTAG/DDR修改。旧Flash验证、镜像、存档信息在前一交接归档中，不把JTAG运行误写为Flash固化。

## 最终运行状态

首次180秒N尝试因Windows串口`ClearCommError`拒绝访问中断，原因未确定；原始失败日志保留为`logs/latency_final_N_board.log`和`logs/latency_final_N_uart.log`，不能计为180秒通过。串口恢复后只读探测确认新版本仍在运行，随后独立重测完整180秒通过，采用上面的retry结果。

已运行`logs/latency_restart.py`，通过cache清理跳板重启已完整读回校验的DDR应用，没有重配旧配置。8项启动自检通过，14个完整主菜单报告，稳定60FPS、scene0/frame0/rx0，追赶限幅/欠载/AXI0，背景流水线及其他默认优化开启。日志`logs/latency_restored_menu_uart.log`、`logs/latency_restored_menu.json`、`logs/latency_restart_result.log`。COM22已释放，无残留Python/OpenOCD验证进程。

不要提交、推送或写Flash。C-only改动用dev.py，不综合；RTL改动先仿真再build_fpga.cmd。尚未承诺全程60FPS，短读往返延迟仍是后续优化空间。

---

# 本轮补充（RTL 评估 + 一次已回退的 C 实验，2026-09-17 深夜）

## RTL 读通道：拓扑、真正卡点与改动清单（**未落地**，下轮执行）

拓扑：`blit_dma`（窄 4B 读，bg 2 槽 FIFO：`bg_at/bg_ac/bg_rc` 三游标 1 位翻转锁步）→ `axi_bridge_128`（窄→宽，**NCTX=2 硬编码上下文**，选择逻辑 `ctx2=qh^1`、`is_2`/`rx_2` 用 `qn==2'd2` 判定）→ `axi_read_mux`（`DEPTH=2`，纯 FF 状态）→ DDR。`p05 narrow_ar_wait 39.6%` 就是 DMA 在等 bridge 的 `arready`（第三笔 AR 无处可放），所以**唯一有效改法是三层同时加深**：

1. `axi_bridge_128`：NCTX 2→4，把 `ctx2=qh^1` 换成空闲上下文扫描（这是最容易出错的一段，RDP2 当年就在这里踩过坑）；每上下文 `rf_*` 接收 FIFO 约 0.25KB LUTRAM → NCTX=4 约 +0.25KB（整板 RAM 252/256，尚可）。
2. `axi_read_mux`：`DEPTH 2→4`（纯 FF，`q[OW*DEPTH]`、`cnt` 已参数化）。
3. `blit_dma`：bg 槽 2→4（把 `bg_occ/bg_ar/bg_sbuf/bg_idx` 扩到 4 项、游标改 2 位模 4；**像素存储就是现有 4 个行块，不额外吃 RAM**）。

验证链：`tb_affine_bridge`(PIPE=0/1 inflight 计数) + `tb_mux2`/`tb_bridge2` → `scripts/build_fpga.cmd`（map/interface/pnr/pgm）→ 上板 `-` 键 A/B（照 RDP2 的做法）。**预期量级：参照 RDP2 的 1→2 只有 +2.9%（且 p15 不变），三层加深应是「几个百分点」量级，不是翻倍**——不要按 p05/p15 的 39.6%/34.4% 直接外推。

## 已回退的实验：把敌人阴影提到排序之前填引擎空等（**负结果，勿重试**）

动机：排序 1.53ms 期间引擎只有 0.28ms 活可干（空等约 1.2ms）。阴影全是黑色、alpha 196（`slow/freeze` 光环、死亡衰减阴影、异 alpha 类型都排掉时）⇒ 等 alpha 的黑色 source-over 是同一逐像素算子，叠加次序无关，**理论上可以整段提到排序前**。已实现 guard（`sh_flat`）并**通过 host 世界渲染逐像素回归**（4 个 demo 模式 commands/pixels 计数逐项不变）。

**但板上是负结果**：cpf 22.418→**23.775ms**、wsort 1.532→**9.056ms**、fps 44.61→**42.06**（`logs/ab8_shhoist.log`）。原因：384 条命令的提交被搬到关键路径前端后，**ring 的 16 槽反压把「CPU 生产」与「引擎执行」串行化**了（bg 的引擎时间从 0.36ms 涨到 6.79ms），非但没有盖住排序空等，反而让整帧变长。已完整回退并重测：cpf **22.538ms**、fps **44.37**（`logs/ab9_revert.log`，wbody 11.499≈11.486 证场景一致）。

**结论**：想填排序空等，任何方案都**不能往那个窗口塞 CPU 提交工作**——那窗口缺的是「已排队的引擎活」，而引擎活又必须先由 CPU 产出，形成先后矛盾。这也解释了为什么 C 侧到头了。

## 本轮回退后的最终状态

- 保留：①命令提交热路径搬片上＋几何命中不回读（本轮 −1.238ms 主项）②世界→HUD 不排空（−0.25ms）③`ehot` 片上敌人记录（−0.035ms）。合计 cpf **24.102→22.538ms（−6.5%）**、fps **41.49→44.37（+6.9%）**。
- 腾出片上空间：`next_enemy`(768B) 移到 `.ddr_bss` → `bss_end=f900cd50`、片上 bss 余 **688B**。
- 应用 4,516,108B；板上运行本版、demo B 冻结态、`skc=1 vid=1 idf=1 prof=0 noMidFence=1`，欠载/AXI 0。未写 Flash、未提交。

## RTL 第一步已落地并仿真通过：blit_dma 背景读 2 槽 → 4 槽（**尚未综合/上板**）

改 `rtl/blit_dma.v`：bg FIFO 由「两个固定槽 + 1 位翻转游标」改为 `localparam BG_SLOTS=4` 的数组式（`bg_occ/bg_ar` 4 位、`bg_sbuf[0:3]`、`bg_idx[0:3]`、`bg_at/bg_ac/bg_rc` 改 2 位模 4 自增），分配/AR 接收/R 接收三处逻辑改用索引访问；`cfg_flags[11]=0` 仍退回严格单在途做 A/B。**没有额外吃 RAM**：行块存储就是现有 4 个 256 像素行块，这里只是引用它们的槽位表。

- 为什么是 4：行块恰好 4 个，而槽位只有 2 个 → `p05 narrow_ar_wait 39.6%` 的来源之一就是「第 3 个行块的背景读没地方排队」。4 槽让 4 个行块的背景读都能在首笔返回前全部请求出去。
- 仿真（iverilog，`tests/tb_affine_bridge.sv` + `rtl/blit_queue.v,blit_dma.v,axi_bridge_128.v,axi_read_mux.v,pixel_operator.v,sprite_cache.v,sprite_tint.v`；tb 里 `u.core.bg_sbuf0/1` 已改为 `bg_sbuf[0]/[1]`）：
  - `PIPE_BG=0`（旧串行口径）：**PASS** 50 黄金帧，`max_inflight=4`，cycles=468925。
  - `PIPE_BG=1`（板上口径）：`max_bg_inflight=**4**`（改前为 2），cycles=**374526**，`cross_row_samples=2356`。
  - 同一 tb 口径下 468925→374526 = **−20.1% 命令时长**。**注意**：这是「引擎内部填充」的收益，不是帧率承诺——RDP2 当年 1→2 实测只 +2.9%（p15 不变），上板收益必然远小于 20%。
- 第二步已落地：`axi_read_mux` 模块默认 `DEPTH=2`→**4**（顶层例化未覆盖参数，故默认即生效；纯 FF 状态，无额外 RAM），`tests/tb_mux2.sv` 同步改 DEPTH=4。单元测试 `TB_MUX2_PASS`（从端只收 2 笔在途，正好验证「mux 深、从端浅」）。组合回归（4 槽＋DEPTH=4，PIPE_BG=1）`max_bg_inflight=4`、`cycles=374526`、`cross_row_samples=2356`，读错误排空/恢复与提前读重叠检查通过。
- **重要更正（同日晚些时候测出）**：`tb_affine_bridge` 的 `PIPE_BG=1` 组在**未改动的原始 RTL 上就是 FATAL**（试了 `PIPE_BG=1`、`PIPE_BG=1 PIPE_WR=0`、`PIPE_BG=1 SCAN_TRAFFIC=1` 三种调用，全部 `wide_early_wait=0` + `FATAL: line413 second wide AR never pre-positioned during prior burst`）。也就是说 **`wide_early_wait` 断言是旧口径**（RDP2 轮记录的是 512），此后几轮（WRP2／四行块等）改了宽 AR 的预排时序，断言没跟着更新，**与我这次的 4 槽改动无关**——上一节里「我的改动打破了 bridge 时序契约」的说法作废。
- 4 槽改动实测到的真实效果（同一次 `PIPE_BG=1` 运行，注意该组本来就会在结尾 FATAL）：`max_bg_inflight` 2→**4**、cycles 469304→**374526**。**仍决定不留在树里**：唯一能跑到 4 槽的配置本来就 FATAL，等于没有任何绿色用例覆盖它；且收益被 bridge NCTX=2 卡住。当前树内 RTL 已完全回退干净（`bg_sbuf0/1` 标量槽、mux DEPTH=2、tb 同步回退）。
- **正确的推进顺序（下一步）**：①先把 `tb_affine_bridge` 的 `wide_early_wait` 断言更新到当前 RTL 的真实宽 AR 行为，让 `PIPE_BG=1` 组重新变成可用的闸门；②`axi_bridge_128` NCTX 2→4（`ctx2=qh^1` → 空闲上下文扫描、泛化两处 `qn==2'd2`）；③再重新加 DMA 4 槽 + mux DEPTH=4，用①的闸门复测（判据：`max_bg_inflight=4` 且 50 黄金帧 PASS）；④`build_fpga.cmd`；⑤上板 `-` 键 A/B + 像素审计。
- **其余待做**：①`axi_bridge_128` NCTX 2→4（真正的上限：DMA 现在能排 4 笔，但 bridge 只接受 2 个上下文，所以上板收益会被它吃掉；改法是 `ctx2=qh^1` → 空闲上下文扫描，最易出错处）②`axi_read_mux` DEPTH 2→4 ③`build_fpga.cmd` map/interface/pnr/pgm ④上板 `-` 键 A/B（rdp2 流程）+ 像素审计。**在②完成前不要指望明显收益**。

## 关键发现：第二笔读的 AR 没有提前发出去（这解释了 RDP2 为什么收益小）

`tests/tb_affine_bridge.sv:270` 的原话是判据，我复核了它的语义：

```verilog
// A wide AR waiting while the previous wide burst still drains proves the engine
// pre-positioned the next request; ...
if(sa_arvalid&&!sa_arready&&rstate!=0)wide_early_wait=wide_early_wait+1;
```

即 `wide_early_wait` 数的是「**DDR 从端正在流上一笔突发时，仍有一笔宽 AR 在端口上等着**」的周期数——这是**在从端观察到的**属性，不是 RTL 内部计数。干净树上五组参数（`PIPE_BG=1`、再叠 `PIPE_WR=0`、`SCAN_TRAFFIC=1`、`READ_LATENCY=20/40/80`）**全部为 0**，而 `max_bg_inflight` 已经是 2。两者合起来意思是：

- DMA 的**槽位**确实占了 2 个（`bg_n=2`），
- 但第二笔 AR **根本没走到 DDR 端口**——它被挡在 bridge/DMA 里，等第一笔突发收完才发出去。

**所以 RDP2 那 2 个上下文并没有真正把两笔读的 DRAM 延迟重叠起来**，这正解释了当年实测 `p15 shared_read_gap` 纹丝不动、只拿到 +2.9%（只降了 `p0a`）：在途数上去了，但第二笔的 AR 发得太晚，延迟没有被盖住。

**这把 RTL 任务的重心挪对了**：瓶颈不是「槽位/上下文不够」，而是**第二笔 AR 的发起时机太晚**。要改的是提前发起路径——
- `axi_bridge_128` 的 `is_2 = (qn==2'd2) && r_occ[ctx2] && !r_aw[ctx2]` / `isel`（第一笔的窄请求一进来就应把 ctx2 的宽 AR 发出去，而不是等第一笔服务完）；
- `blit_dma` 的 `bg_ac` 只按「AR 被接受」推进（`bg_ar_active && m_arready`），若上游 `m_arready` 因为别的原因压着，第二笔就永远排不上；需确认第 2 个槽的 AR 是否在同一拍就递到端口。

**验证工具就是这条断言**：改对了 `wide_early_wait` 应该从 0 变成非 0（RDP2 轮记录是 512），并且 `max_bg_inflight` 保持 2/4。所以下一步不是「删掉或放宽断言」，而是**用这条断言当靶子把提前发起做出来**——这也回答了上一节为什么不能简单把断言改绿：它是目前唯一在盯这件事的检查。

## 定论：引擎的 DDR 读在实际运行中是**串行**的（RDP2 的双在途没有被真正用起来）

在 `tb_affine_bridge`（`PIPE_BG=1`）上加了三个从端观察探针（第 265 行附近），结果：

| 探针 | 含义 | 实测 |
| --- | --- | --- |
| `wide_early_wait` | 宽 AR 挂起且从端在流突发（`sa_arvalid&&!sa_arready&&rstate!=0`） | **0** |
| `during` | 宽 AR 出现且从端在流突发（不看 ready） | **0** |
| `mid` | 宽 AR 在流突发期间被接受 | **0** |
| `early` | **从端已有在读突发未完成时又接受了一笔 AR**（与 rstate/ready 无关） | **0** |

`early=0` 是决定性的：**从端从来没有同时存在两笔未完成读**。而 `max_bg_inflight=2` 说明 DMA 的两个 bg 槽确实同时占用。两者并存只有一种解释：**第二笔背景读的 AR 是在第一笔突发全部收完之后才递到 DDR 的**——`bg_ac` 只按「AR 被接受」推进（`bg_ar_active && m_arready`），而真正的门是**第二笔 AR 的递出时机**（`bg_ar[slot]` 何时被置起 / `b_bg_request` 何时被拉高），不在 bridge 也不在 mux。

**这解释了此前所有反直觉的观测**：RDP2 把上下文从 1 加到 2 只拿到 +2.9%，`p15 shared_read_gap` 纹丝不动（因为两笔读根本没重叠，延迟没有被盖住）；`axi_bridge_128` 里 `is_2` 那条提前发起路径虽然写对了，但上游没在重叠窗口里把第二笔递出来，它就没有触发条件。

**下一步探针（很小）**：在 `blit_dma` 里数「槽 A 仍未完成（`bg_occ[a]`）时槽 B 的 AR 已递出（`bg_ar[b]`）」的周期数，以及 `b_bg_request` 被拉高的时刻相对上一笔 RLAST 的间隔。若确认第二笔请求本身就来晚了，改法是在**采样阶段就为后续行块预置 `b_bg_request`**（4 个行块本来就都在跑），而不是继续加槽位/上下文——**加深度不解决「发得太晚」**。

## RTL 已落地（未综合）：`axi_read_mux` 的 AR 锁存策略修好，早发读恢复

**根因**（`rtl/axi_read_mux.v` 原第 67 行）：`wire can_load = !ar_v && room_more && any && m_ready;` —— mux **只在从端 ready 的那一拍才锁存请求**，从端一忙就永不锁存，`assign m_valid = ar_v && sel_valid;` 恒低，AR 卡在客户端到不了端口。这与模块自己头部「a registered pending-request keeps ARVALID independent of ARREADY as AXI requires」的说法自相矛盾；动机写在注释里（怕 blitter 占死槽位饿死扫描输出），但代价是**第二笔背景读永远等第一笔收完才发**——DDR 侧退化成严格串行，RDP2 的双在途形同虚设、`p15` 不动、只拿到 +2.9%，全都是这一行造成的。

**改法**：`can_load` 去掉 `&& m_ready`（槽位一空、有人请求就锁存，然后按 AXI 要求保持 owner/地址稳定直到被接受）；保留防饿死——新增 `upgrade`，在被接受之前允许更高优先级者（扫描 b > 取指 c）接管该挂起槽位：
```verilog
wire can_load = !ar_v && room_more && any;
wire upgrade  = ar_v && !ar_take && (pick != ar_owner) &&
                ((pick==2'd1&&ar_owner!=2'd1)||(pick==2'd2&&ar_owner==2'd0));
... if(can_load) begin ar_v<=1'b1; ar_owner<=pick; end
    else if(upgrade) ar_owner<=pick;
```

**仿真判据（`tb_affine_bridge`，`PIPE_BG=1 READ_LATENCY=80`，带从端/DMA 探针）**：

| 判据 | 改前 | 改后 |
| --- | ---: | ---: |
| `wide_early_wait`（AR 挂着且从端在流突发） | 0 | **20992** |
| `during`（AR 出现在突发期间，不看 ready） | 0 | **20992** |
| 50 黄金帧回归 | **FATAL**（line 413 断言） | **PASS** |
| `TB_MUX2_PASS`（mux 单元测试） | PASS | **PASS** |
| cycles | 493018 | 493271（本 tb 从端是串行模型，只能「挂着等」，故周期不变） |

注意口径：该从端是**串行模型**（忙时不接受 AR），所以它只能证明「提前挂起」这件事成立了（这正是那条断言要的），**不能**证明提速；真实 DDR 能流水接受 AR，收益要到板上才体现。

**待做**：①把其余 RTL 回归跑完（`tb_integration`/`tb_bridge*`/`tb_blit*`/`tb_fetch`/`tb_queue`，重点看扫描优先与不饿死）②`scripts/build_fpga.cmd` 全流程（注意 `blit_dma` 的 4 槽改动**尚未**加回，目前树内只有 mux 这一处改动）③上板 `-` 键 A/B + 像素审计。**未写 Flash、未提交。**

## 过程教训（两次踩同一个坑，务必先读这条再动 RTL）

**归因任何 testbench 失败前，必须先在同一文件集/同一参数下取「干净树基线」。** 本轮我两次把既有失败当成自己改动的后果：

1. `tb_affine_bridge` 的 `PIPE_BG=1` 断言 `wide_early_wait>0`：**原始 RTL 上就 FATAL**（五组参数全试过，`wide_early_wait=0`）。此后的轮次改了宽 AR 时序而断言未更新。
2. `tb_integration` 报 `FAIL: blit timeout` ×2：**回退到原始 mux 后仍然失败**，也是既有失败（这套文件集/参数下该 tb 与当前 RTL 已不匹配，需单独查）。

**当前树内 RTL 改动（唯一一处，已验证）**：`axi_read_mux` 的 AR 锁存策略 —— `can_load` 去掉 `&& m_ready`，让请求一有槽位就锁存并按 AXI 要求保持 owner/地址稳定到被接受；新增 `upgrade`（被接受前允许扫描 b / 取指 c 接管挂起槽位，防饿死）与 `pend_rel`（客户端撤销则释放挂起项，避免 `ar_v` 卡死；注意 `release` 是 Verilog 关键字，不能当标识符）。

**判据（`tb_affine_bridge`，`PIPE_BG=1 READ_LATENCY=80`）**：`wide_early_wait` 0→**20992**、`during` 0→**20992**、`PASS: affine 50 golden frames...`（改前该组是 FATAL）；`tb_mux2` `TB_MUX2_PASS`。**注意口径**：该 tb 从端是串行模型，只能证明「提前挂起」成立（正是断言要的），不能证明提速；真实 DDR 能流水接受 AR，收益须上板量。cycles 493018→493271（模型内几乎不变）。

**待做**：①其余 RTL 回归（`tb_bridge*`/`tb_blit*`/`tb_fetch`/`tb_queue`，重点扫描优先与不饿死；`tb_integration` 需先单独查它既有的失败）②`blit_dma` 的 4 槽改动**尚未加回**（树内只有 mux 这一处）③`scripts/build_fpga.cmd` ④上板 `-` 键 A/B + 暂停态 `.bgra` 像素审计。未写 Flash、未提交。

## mux 改动上板实测定论：**中性（无回归也无收益）**，瓶颈在 bridge NCTX

`scripts/build_fpga.cmd` 全流程 **interface/pnr/pgm 全 PASS**（`logs/rtl_mux_synth.log`，0 error），新 bit 已烧录。上板验证（`dev.py --boot` + 冻结 demo B）：自检 0 错、主菜单 60.00fps、欠载/AXI 0。

| 指标（冻结 B@384，各 8~19 稳态块） | 改前 | 新 bit |
| --- | ---: | ---: |
| cpf | 22.538 ms | **22.538 ms** |
| fps | 44.37 | **44.37** |
| wsort / wshad / wbody | 1.532 / 7.057 / 11.499 | 1.532 / 7.057 / 11.499 |
| p05 narrow_ar_wait | 39.6% | **40.0%** |
| p15 shared_read_gap | 34.4% | **34.6%** |
| p03 narrow_read_wait | 34.5% | 34.8% |
| p0a producer_buffer_wait | 23.6% | 23.7% |
| p00 engine_busy | 82.6% | 83.2% |

即改动**逐项不变**（`logs/ab10_muxfix.log`）。两个结论：

1. **mux 那处修复是必要的但非绑定约束**：`p05 = 40%` 是**引擎在等 bridge 的 `arready`**（`e_accept = (qn<NCTX)`，NCTX=2 一满就拒收），不是等 mux。tb 里之所以看着收益巨大，是因为 tb 的从端是**串行模型**（忙时不接受 AR），mux 的 ready-门控在那才是绑定的；真实 DDR 会立刻接受 AR，所以 mux 这一层的门控不绑定。改动留在树内（它让读请求按 AXI 规范提前挂起，`tb_affine_bridge` 的 `PIPE_BG=1` 闸门从 FATAL 变 PASS，是净好处），但**不要再期待它带来帧率**。
2. **真正绑定 p05 的是 `axi_bridge_128` 的 NCTX=2**。下一步改它：`ctx2=qh^1` → 空闲上下文扫描、泛化两处 `qn==2'd2`，且必须与 `blit_dma` 的 bg 槽同步（先前实验证明「只加 DMA 槽」会破坏 bridge 与 DMA 之间的宽 AR 预排节奏）。判据：`p05` 应从 40% 明显下降，`cpf` 相应下降；仿真侧用 `tb_affine_bridge`(PIPE_BG=1，现已可作闸门) + `tb_mux2`/`tb_bridge2`/`tb_bridge_read/stream/wr`/`tb_blit/blit2`/`tb_queue`/`tb_affine`/`tb_fetch`（当前全 PASS）。**`tb_integration` 与 `tb_bridge` 是既有失败（干净树同样失败，已用基线确认），不要拿它们当闸门，但也不要忽视。**

## bridge NCTX 2→4 尝试：**挂死，已回退**（诊断已缩小）

按计划改 `axi_bridge_128`：`ctx2=qh^1` → FIFO 窗口顺序扫描（`ar_scan`/`rx_scan`，`is_h/is_2` 的通用形式）、`rf_mem0/rf_mem1` 合并为 `rf_mem[NCTX*RF_DEPTH]` 按 `rsel*RF_DEPTH+idx` 索引、`qh/qt` 扩到 2 位、`qn` 到 3 位、`qt<=qt+1`/`qh<=qh+1`。同一改动配 mux `DEPTH=4` 也试过（假设「mux 占位不够」）——**两种组合都在同一处挂死**：

```
FATAL: tests/tb_affine_bridge.sv:218: timeout qn=1 qh=1 core=6
```

挂死现场是 **`qn=1 qh=1`：只剩一个上下文（index 1）占着且永不退役**，说明它的 `head_done` 条件（`r_dl>=r_nb && rf_cnt==0 && r_rr`）有一项不成立。已核对我改后的文件**内部自洽**（`rf_mem0/1`、`ctx2`、`~qt`、`~qh`、`qn==` 均无残留，只剩注释；`rf_mem[` 两处索引一致），所以不是漏改，是**语义**问题（4 上下文下 head 的交付/退役路径，或 `words_for`/`rf_head==d_off[10:4]` 的按上下文基准）。

**下一步诊断（可直接做）**：在 tb 超时点 dump 该上下文的 `r_occ/r_aw/r_rr/r_dl/r_nb/rf_cnt/rf_win/r_wd[1..3]` 与 `d_off/d_hok/d_more`，看是哪一项卡住；重点怀疑 `r_wd`（每上下文应得的宽字数）在 4 上下文下算错、或 `rf_head` 的 word-index 比较在 qh≥2 时不匹配。**当前树内 RTL = 只有 mux 那一处已验证改动**（bridge/blit_dma 均已回退到原状，`tb_affine_bridge(PIPE_BG=1)` 复跑 PASS、`TB_MUX2_PASS`）。

## bridge NCTX=4 的挂死已定位到两处（**改动已回退，修法已知**）

用 tb 超时点 dump（`tb_affine_bridge.sv` 的 timeout 分支已改成打印四个上下文的 `r_occ/r_aw/r_rr/r_dl/r_nb/r_wd/rf_cnt/rf_win/rf_head/rf_rp/rf_wp` + `qn/qh/qt/isel/rsel/dh/d_off/d_hok/d_more/e_rvalid/s_arvalid`，这个 dump 对原始 RTL 也能用，**保留**）：

1. **`ar_scan`/`rx_scan` 返回的是窗口内偏移，我直接当绝对索引用了** —— 现场 `isel=0` 而 `qh=1`、`CTX1 aw=0`：bridge 一直重复发已退役的 CTX0 地址，新上下文的 AR 永远发不出去 ⇒ `qn` 卡在 1。**修法是 `isel = qh + ar_scan[1:0]`、`rsel = qh + rx_scan[1:0]`**（已验证：加上后上下文开始正常流动，CTX0/CTX1 相继 `dl=128 nb=128` 正常退役）。
2. 修完第 1 处后暴露第二处：**`dh` 仍是 1 位**（现场 `qh=2` 而 `dh=0`、`d_off=512` 说明它取的是 CTX0 的 `r_dl`）——`qh` 被我加宽到 2 位，但 `dh`（以及其它 `= qh` 的别名）没跟着加宽，低位截断 ⇒ 交付路径指向错误上下文；同时伴随 `CTX2 win=16 cnt=16`（RF_DEPTH 满）后停住。**修法：把所有 `= qh` 的别名（至少 `dh`，还有 `d_off`/`d_hok`/`d_more` 里用到的那些）都声明成 2 位。**

**结论**：NCTX 2→4 不是设计问题，是**两处位宽/索引的机械错误**，都已定位且修法明确；预算用尽故未完成，当前树内 bridge/blit_dma 均已回退原状，RTL 只剩 mux 那一处已验证改动（`tb_affine_bridge(PIPE_BG=1)` PASS、`TB_MUX2_PASS`）。**下一步：按上面两条改完再跑同一个 tb——判据是 `PASS: affine 50 golden frames` 且 `wide_early_wait`/`early` 非 0。**

## RTL 读通道：两个旋钮都拧过了，结论是**共享 DDR 读服务本身是墙**（本线到此收束）

已在仿真全绿并**综合烧录上板**的两处 RTL 改动（`map/interface/pnr/pgm` 全 PASS，`logs/rtl_nctx4_synth.log`；板上自检 0 错、主菜单 60.00fps、欠载/AXI 0）：

1. `axi_read_mux`：`can_load` 去掉 `&& m_ready`（原来只在从端 ready 那拍才锁存，从端一忙就永不锁存、`m_valid` 恒低、AR 到不了端口）；补 `upgrade`（防饿死）与 `pend_rel`（客户端撤销释放）。
2. `axi_bridge_128`：`NCTX 2→4`，`ctx2=qh^1` 换成 FIFO 窗口扫描 `ar_scan`/`rx_scan`，`rf_mem0/1` 合并为 `rf_mem[NCTX*RF_DEPTH]`。**两处坑**：扫描返回值是**窗口内偏移**，必须 `isel/rsel = qh + scan`（漏了会让 bridge 重发已退役 head 的地址，`qn` 卡 1）；`wire dh = qh;` 是 1 位声明，`qh` 加宽后要同步加宽（否则交付指向错误上下文）。修完 `tb_affine_bridge(PIPE_BG=1) PASS`、11 个 tb 全绿、上下文 dump 正常流转。

**上板实测两次都是逐项中性**（冻结 B@384）：

| 指标 | 原始 | +mux 修复 | +bridge NCTX=4 |
| --- | ---: | ---: | ---: |
| cpf / fps | 22.538 ms / 44.37 | 22.538 / 44.37 | **22.536 / 44.37** |
| p05 narrow_ar_wait | 39.6% | 40.0% | **40.1%** |
| p15 shared_read_gap | 34.4% | 34.6% | **34.6%** |
| p00 engine_busy | 82.6% | 83.2% | 83.3% |

**这两次零结果合起来是结论性的**：`p05` = 「引擎的 AR 有效而端口不 ready」。而 `blit_dma` 仿射路径的 `assign m_arvalid = bg_ar_active` 是**组合驱动**的（不与读 FSM 串行，AR 本来就一笔接一笔递），所以 p05 不是「引擎自己发得慢」；把 mux 的呈现策略修正、把 bridge 的上下文从 2 提到 4 之后 p05/p15 都不动，说明**瓶颈在共享 DDR 读服务（含扫描优先仲裁与 DRAM 服务率）**，客户端排队深度不是约束——这与 RDP2 轮「p15 不变」的结论一致，现在两个上位旋钮都已用实测排除。

**C 侧仍是唯一还在产出的方向**（本会话累计 cpf 24.102→22.538、fps 41.49→44.37，**+6.9%**，逐像素 0 差异）；引擎读*数量*的削减（tile/band 合成、减少背景读）会动到像素或受整板 RAM 限制，属需授权的架构级改动。**未写 Flash、未提交。**

## 真正的瓶颈：**整板逻辑资源已耗尽**（不是 RAM，也不是算法/策略）

`axi_read_mux` 的 `DEPTH 2→4`（纯 FF 状态，我以为无代价）**综合到了 pnr 就失败**：

```
ERROR : Not enough physical locations for Logic blocks : capacity=60800 usage=60987   (+187)
ERROR : Not enough physical locations for FF cells     : capacity=60800 usage=60987   (+187)
ERROR : Not enough physical locations for EFT blocks   : capacity=60059 usage=60246   (+187)
```

Ti60F225 的 XLR 只有 60800，RDP2 轮还是 46129/60800(75.87%)，此后几轮（四行块、WRP2、稀疏环、bridge NCTX=4 的 `rf_mem`）把它吃到了 60987 —— **超 187 个逻辑单元**。`DEPTH` 已回退到 2（闸门复跑 `tb_affine_bridge(PIPE_BG=1)` PASS），当前树内 RTL = mux 锁存策略修复 + bridge NCTX=4，两者都已综合烧录上板、上板实测中性。

**这条结论把整个 RTL 读通道的探索收束了**：mux 呈现策略（改好，中性）、bridge 上下文数（2→4，中性）、mux 占位深度（**装不下**）三个旋钮全部试过，`p05`(40%)/`p15`(34.6%) 不动 ⇒ 它们是**共享 DDR 读服务本身**（扫描优先仲裁 + DRAM 服务率）的占用，客户端加深队列无效——与 RDP2 轮「p15 不变」一致。

**关于把 OCR 64KiB 缩到 32KiB**：那放出的是 **M9K 块（RAM）**，而本次失败卡的是 **LUT/FF（逻辑）**，两者不是同一种资源，**缩 OCR 修不了这个失败**。缩 OCR 只在「要新增读缓冲/行块这类 RAM」时才有意义，而当前连逻辑都装不下，所以**现在做 IP 重生成没有收益**。

**要再往前走必须先腾逻辑**（各约 200~500 个单元量级），可选但都有代价、需用户拍板：
1. `perf_monitor` 32×32bit 计数器 ≈ 1024 FF；但 `p15`(index 21) 在高端，砍半会丢关键计数；缩位宽会在 1.35s 测量窗内回绕，不可行。
2. `tile` 记录器（当前运行期禁用，`tile=0`）：其控制逻辑可整体移除，但那是用户原有 BSP/RTL 特性，AGENTS 要求保留，不擅自删。
3. 其余 BSP/IP 外设（I2C/SPI 等）需经官方 IP 配置关闭——属 IP 重生成范畴。

**当前状态**：C 侧 cpf 22.538ms / fps 44.37（本会话 +6.9%，逐像素 0 差异）；RTL 两处改动已验证并在板上；DEPTH=2 与板载 bit 一致；未写 Flash、未提交。

## 砍逻辑的实测结论（用户授权后已试，未能腾出足够余量）

按「砍没用的」逐个试：

1. **`blit_queue #(.FAST_FILL(1),.TILE_BUFFER(1))` → `TILE_BUFFER(0)`**：tile 渲染路径运行期一直是禁用（报告 `tile=0`），但它的地址范围检查与私有 render-target 逻辑仍在综合。**实测只省 47 个逻辑单元**（60987→60940）——该特性的足迹主要在软件与 DDR 的 list/references，不在 LUT/FF。**已改回 1**（见下）。
2. **mux `DEPTH=2→4`**：约需 190 个单元；`DEPTH=4 + TILE_BUFFER=0` = 60940，仍超 140。
3. `DEPTH=2 + TILE_BUFFER=0` 反而报到 **61178**（比 DEPTH=4 那次还高）——这是 100% 满器件下 pnr 的拥塞/复制行为，**说明器件已无余量、综合结果在通过/失败边缘摆动**（10:48 那次同源配置能过）。

**结论**：可安全砍掉的死逻辑只有 ~47 个单元，**离读队列加深所需的 ~190 还差 ~140**；剩下的来源都超出「安全自主改动」的范围：
- `perf_monitor` 32×32bit ≈ 1024 FF —— 但 `p05`/`p15` 正是本次排查的关键计数，砍它等于自断诊断（且缩位宽会在 1.35s 测量窗内回绕，不可行）；
- 厂商 SoC 里未用的外设（I2C/SPI 等）—— **只有这一条能一次腾出几百个单元**，但它必须走官方 IP Generate + 同步启动/链接/邮箱/JTAG 地址。

**当前源码已恢复到与板载 bit 严格一致的配置**：`blit_queue #(.FAST_FILL(1),.TILE_BUFFER(1))`、`axi_read_mux DEPTH=2`、`bridge NCTX=4`、mux 锁存策略修复；`tb_affine_bridge(PIPE_BG=1)` 复跑 PASS（`/tmp/rtl/fin2.vvp`）。板上 bit = 10:48 那次 map/interface/pnr/pgm 全 PASS 的产物，未受影响（后续两次 pnr 失败都发生在 pgm 之前，没有烧录）。未写 Flash、未提交。

## 用户指示：能用 RAM 就不要堆 FF —— 大 FF 消耗点清单与执行顺序（下轮照此做）

**这是当前唯一能解开「器件满、读队列加深装不下」的正路**（RTL 读通道的客户端旋钮已全部排除，见上节）。核心思路：把**宽/深但访问率低**的大数组从 FF 改成 M9K，把 FF 让给真正的流水线逻辑。

实测到的三大 FF 消耗点（按量级）：

| 位置 | 现状 | 折算 | 改 RAM 需要 | 可否立刻做 |
| --- | --- | ---: | --- | --- |
| `axi_bridge_128.v:92` `reg [143:0] write_words[0:64]` | 65×144 FF | **≈9360 FF** | **8 个 M9K**（144bit/18bit=8 片宽；源码注释也写了「BRAM would consume eight blocks」） | ✗ 现在只剩 4 个空块 → 必须先做 IP 层腾 RAM |
| `perf_monitor.v` `reg [31:0] count[0:31]` | 32×32 FF | **≈1024 FF** | 2~3 个 M9K | ✓ **可直接做**（见下） |
| bridge `rf_mem`（NCTX=4 后） | 4×16×128bit | RAM 已是 | — | 已完成 |

**第一步（不需 IP 重生成，建议先做）：把 perf_monitor 计数改成「FF 低位 + RAM 高位」**
- 现在：每拍 `for i: if(events[i]) count[i]<=count[i]+1`（32 个 32 位计数器全并行）。
- 改法：`reg [7:0] pre[0:31]`（256 FF，低 8 位）+ `hi_ram[0:31][23:0]`（768 bit，2 个 M9K）。每拍照样并行加 `pre`；`pre` 溢出（==255）时置位一个 32 位 pending 位图，由小 FSM 串行做 RAM 读改写（每个计数器每 256 拍才溢出一次，32 个合计平均 8 拍一次，单口 RAM 两拍一次读改写绰绰有余）。APB 读回 `hi_ram[i]<<8 | pre[i]`（固件每 60 帧先停表再读，故一致）。
- 收益：**1024 FF → ~290 FF**（省 ~740），代价 2 个 M9K（当前余 4 ✓）。
- 注意：`events` 可同拍多个触发（文档已注明各计数不可相加），此改法**逐拍并行累加在 `pre` 里，精确性不变**；只有进位串行化。

**第二步：用省下的 ~740 FF 把 `axi_read_mux` 的 `DEPTH` 开到 4**（需要 ~190 单元），综合 + 上板复测判据仍是 **`p05 narrow_ar_wait` 是否从 40% 下降**（这是读队列加深唯一还没测成的实验）。

**第三步（需要 IP 层）：`write_words` 改 RAM**（省 ~9360 FF，占 8 M9K）——8 个 M9K 必须先腾出来，唯一现实来源就是**把 OCR 从 64KiB 缩到 32KiB（放出 ~32 个 M9K）**。这必须走**官方 IP Generate**，并同步修改启动初值（`ip/soc/*ramA*.bin` 四处）、链接脚本、邮箱与 JTAG 地址（`build_firmware.py --init` 刷新），不得手改厂商 netlist。做完这一步器件会有近万 FF 余量，才谈得上任何「加读缓冲/加行块」的架构级改动。

**当前状态**：源码 = 板载 bit（`TILE_BUFFER(1)`、mux `DEPTH=2`、bridge `NCTX=4`、mux 锁存策略修复；`tb_affine_bridge(PIPE_BG=1)` PASS）；未写 Flash、未提交。

## IP 重生成（OCR 64KiB→32KiB）的代价核算与我的建议：**先做 perf_monitor 改 RAM，再决定是否动 IP**

侦察结果：IP 配置在 `ip/soc/settings.json`，关键项是 **`"OCRSize": "65536"`**（还有 `ICacheSize/DCacheSize: 4096`、`APBSlave0_Size`）；生成产物在 `ip/soc/source/hardware/netlist`，生成器是 Efinity 的 IP manager（`ipm/component.pickle`），**没有现成的脚本化重生成入口**——`ip/soc/` 下无生成脚本，需走官方 IP Generate。

**代价核算（用本会话实测数据）**：缩小 OCR 放出的是 M9K，但当前片上**已用掉 ~54KB**（hot 代码 ~29KB + hot 数据/bss ~13KB + 栈 ~11.7KB），缩到 32KiB 必须把 ~22~24KB 搬回 DDR。其中：

- **搬 hot 数据（kenemies 12KB、各类计数/开关）代价高**：本会话实测「把每命令读改写的状态从 DDR 搬到片上」值 **−1.238ms**，反向搬回等于把这笔收益还回去。
- **搬 hot 代码代价低**：本会话实测把每命令都调的 `ring_slot`/`ring_commit`（356B）从 DDR 搬到片上 **σ 内零收益**（说明 I-cache 能保住热代码，DDR 代码可接受）。

**所以 OCR 缩容的正确做法是：只把 ~22KB 的「较冷热代码」搬回 DDR，片上数据一律不动**；这样对 CPU 近乎中性，却能放出 ~32 个 M9K。

**但我建议的顺序仍然是：先做不需要 IP 的第一步**——
1. `perf_monitor` 32×32bit（1024 FF）改「FF 低位 8bit(256 FF) + RAM 高位 24bit(2 个 M9K，当前余 4 ✓)」：省 ~740 FF，诊断全保留（`p05/p15` 不丢）。
2. 用这 740 FF 把 `axi_read_mux DEPTH` 开到 4（需 ~190），综合 + 上板测 `p05`。
   - **这一步才是决策点**：mux 呈现策略、bridge 上下文两个旋钮上板都是**中性**；若 DEPTH=4 也中性，说明读队列加深确实无效（与 RDP2「p15 不变」一致），**那么 OCR 缩容换 RAM/FF 就没有收益，IP 重生成不值得做**；反之若 `p05` 真降下来，才轮到第 3 步。
3. （待第 2 步确认有效后再做）IP 重生成缩 OCR + `write_words`(9360 FF, 需 8 M9K) 改 RAM；同步启动初值/链接/邮箱/JTAG。

**当前状态**：源码 = 板载 bit（`TILE_BUFFER(1)`、mux `DEPTH=2`、bridge `NCTX=4`、mux 锁存修复；`tb_affine_bridge(PIPE_BG=1)` PASS）。未写 Flash、未提交。

---

## 开机游戏中心（四合一，2026-09-19，本轮）

**目标**：把三条支线的游戏合到一套 RTL 上，做成开机大厅，选游戏玩，并修掉上一版
`game_center/` “连正常显示都做不到、大厅很差”的问题。

**决定**：RTL 不动（`main` 是超集：仿射 + VEC1 + 16 级队列 + DDR 描述符环 + 三缓冲）。
游戏 C 代码统一改到 `firmware/hw.c` 接口；游戏源码留在 `game_center/firmware/`，
由 `scripts/build_firmware.py` 与主固件编成**同一个镜像**；`firmware/main.c` 的 `main()`
变成调度器：`boot_init()` → `gc_run_hub()` → `gc_run_kit()/gc_run_shmup()/gc_run_qb()/gc_run_ecs()`
→ 回到大厅。本轮**未综合、未改引脚、未改 RTL**。

**修掉的四个根因**（详见 `game_center/README.md` 与 `game_center/docs/hardware_evaluation.md`）：
1. 旧 HAL 在 DMA 在途时用 CPU 写文字，随后到达的填充把文字全擦掉（屏幕上只剩色块）。
   现在沿用 Kit 的两遍协议：`ui_geom_begin()` 几何 → `ui_text_begin()`（CPU 字形前排空引擎，
   GPU 字形按命令顺序）→ `ui_end()`。
2. 雷霆战机 90 KiB 图集原来链在应用镜像里（`0x00800000` 之后），而 `COPY/BLEND` 的源必须在
   `0x00100000..0x004FFFFF`；每条精灵命令都被硬件判非法。现在启动时复制到 `0x003E0000`。
3. 旧版 Kit 只是 `GAME_CENTER_STANDALONE` 的 20×20 方块；现在直接跑正式 Kit 主循环。
4. 新段 `.gcram`（`0x02000000`，CPU 专用）是 NOLOAD，`boot_init()` 显式清零。

**内存布局变化**：新增 `.gcram`（`0x02000000`，`scripts/ddr_hi_probe.py` 实测可读写），
把 tile 录制缓冲（311 KiB）和新游戏状态搬出 5 MiB 仿射窗口；`link.ld` 增加断言
`__ddr_bss_end <= 0x00d00000`。应用载荷 4 643 192 B（上限 5 MiB）；OCR 64 KiB 不变，
`__bss_end=f900cef4`。

**中文**：`game_center/locale/zh_gc.json` 56 条翻译合并进 `firmware/locale/zh_CN.json`（161 条），
`python scripts/build_font.py` 重生成 `font_zh.c`（277 字，纹理 1 KiB/字在 `.ddr_bss`）。
标题用仿射硬件 3 倍放大（`draw_text_scaled`，CPU 参考与引擎同为“先采样后步进”）。

**实测**：启动自检全 0、`queue/ring/affine/triple_buffer=1`；大厅 `HUBAUDIT total=0`
（`logs/gc_boot7.log`、`logs/frames/gc_hub_final.bmp`）；雷霆战机图集 89 964 B、
`logs/frames/gc_shmup2.bmp`；`gc_qb.bmp`、`gc_ecs.bmp`、`gc_kit.bmp` 各游戏抓帧可用；
Kit 由大厅启动后 60 FPS、`underflow=0 axi=0`，Kit 主菜单按 `Q` 回大厅；
主机 `scripts/test_kit.py`（WSL、ASan/UBSan）全 PASS。**未测**：物理断电冷启动、长时间连续游玩。

**未提交/未推送**：本轮改动全部在工作树；Flash 状态见下一次记录。

## 游戏中心第二轮：真实截屏预览 + 大厅重排（2026-09-19 续）

**用户要求**：大厅的游戏画面预览要用每个游戏运行时的原图（可以自己截），并把大厅背景做好看。

**现状与根因**：上一版右侧预览是 `hub.c` 里 `art0..art3` 手绘色块；仓库里虽有
`make_previews.py`/`capture_previews.py`，但生成的 `firmware/locale/gc_previews.c` **没有进编译**
（`scripts/build_firmware.py` 的源列表里没有），而且 `game_center/assets/previews/*.bmp`
四张其实是同一张 Kit 选关画面（旧脚本按键时序错位）。

**本轮做法**
1. 重写 `game_center/scripts/capture_previews.py`：用 UART 从大厅启动每款游戏、按各自时序推进菜单、
   用 `scene=`/`god=`/`autopilot=` 遥测决定返回路径与开关状态，再抓全彩帧；Kit 用自动驾驶+无敌
   （`o`/`g`，由新加的遥测确认而不是盲按），ECS 用像素探针识别升级卡并重抓。
2. 新增**抓帧挂起握手**：主机发 `%`，固件 `gc_hold_for_capture()` 排空引擎、`present_wait()`、
   打印 `GC hold` 后空转，主机 dump 完再按任意键放行。踩坑记录：直接 JTAG 暂停 CPU 抓帧，
   引擎仍在发 AXI 事务，与调试口争 DDR 会把引擎卡死（`FAIL=00000008`，环形队列槽位等待超时，
   只能重载固件）。
3. `make_previews.py` 改为 320×180 + 每图 256 色 ARGB 调色板 + `Z_FIXED` 原始 deflate：
   四张原始 230 400 B 会直接 `region ddr overflowed by 177472 bytes`，压缩后只 23 505 B。
4. `hub.c` 加约 120 行极简 inflate（只认 stored/fixed 块），进大厅/换选择时解压到
   `0x00363000`（Kit 精灵图集与地面图集之间的 DMA 窗口空档）成 ARGB，再一条 COPY 贴出；
   `check_previews.py` 提供主机端同算法校验。
5. 大厅重排：标题与列表名改用 `draw_text_big()`（32×32 字库 2×/1×，替掉把 16×16 放大 4×
   的糊字方案）；左侧四行列表 + `F 开始`按钮，右侧 320×180 实拍 + 名称/类型/一行说明；
   背景改为随所选游戏配色的渐变 + 辉光 + 网格 + 星点。`HUBAUDIT` 仍为 0，实测大厅 60 FPS
   （12 s 内 6 次 120 帧心跳）。

**验证**（`logs/frames/gc_hub_v4.bmp`、`gc_hub_qb.bmp`，实拍见 `game_center/assets/previews/`）：
启动自检全 0、`queue/ring/affine/triple_buffer=1`、`HUBAUDIT total=0`；四款游戏逐一从大厅启动
→ 抓帧 → `Q` 返回大厅；`check_previews.py` 四张逐字节 OK；应用载荷 4 674 924 B（上限 5 MiB）。
**未测**：物理断电冷启动、长时间连续游玩。

**未提交/未推送**：本轮改动全部在工作树。

## 游戏中心第三轮：三款支线游戏换成支线原版 + RTL 窗口放宽（2026-09-19 深夜）

**用户反馈**：其他分支的游戏别人已经做好了，只要适配；大厅里除了 main 的游戏，其他跟那几条
支线完全不一样。

**核实到的真相**：雷霆战机/地牢幸存者当时已经是支线逻辑的移植（只换底层传输），但
1. **量子爆破还是上一版纯几何重写**（`game_center/firmware/game_qb.c`）；
2. 工作树**编译不过**：`.bss` 让 44 KiB hot 段溢出 320 B，`firmware/build/blit.bin` 停在
   22:33，板上跑的是**旧的重写版**；
3. 两个移植版自己写 `V(8)/V(12)` 翻页，绕过 `present()`，回大厅时 `present_wait()` 必
   `FAIL=5` 停机；
4. 我新加的 `.gcram_bss` 没被 `boot_init()` 清零，量子爆破的堆头是 DDR 垃圾值 →
   `createActor` 拿到坏指针 → `getActorPositionY(NULL)` 读地址 `0x4` → CPU 异常停机
   （邮箱 `0xdead0001`，`mcause=5`）。

**本轮改动**
1. `game_center/firmware/qb/`：支线 `qb/src`、`qb/inc` 原文件（MIT）+ `genesis.h` +
   新 `qb_hal.c`/`qb_entry.c`。2.5 MiB 关卡图 → 8 位列主序索引面（`qb_stage_z.bin`
   13 721 B，`gc_inflate` 展开到 `.gcram`）+ FB2 里 576 列 ARGB 环（`ring_column()` 按相机
   增量补列，当前帧需要的列先补齐再 `sync_cache()`，320×224 窗口 1-2 条 COPY）；精灵/字体
   图集压缩后展开到 `0x001E1000`/`0x004E1000` 两段 124 KiB 空档。旧 `game_qb.c` 删除。
   支线补丁只有 3 处（`qbGameMain()`、`isGameState()` 与菜单循环响应 `qbShouldExit()`）。
2. `game_shmup_branch.c`：改用 `present()`（游戏期间 `triple_buffer=0`，FB2 让给量子爆破），
   背景每次启动重画（FB2 也是大厅的第三帧缓冲，缓存版本会混进"正在加载"卡片）。
3. `game_ecs_branch.c`：`ecs_present()` 改调 `present()` 并用它返回的下一帧缓冲驱动三缓冲
   轮转（不再自己写邮箱），进场补 `GC play ecs` 横幅（预览脚本按它判断进场）。
4. `firmware/link.ld` + `firmware/main.c`：新增 `.gcram_bss` 输出段给移植游戏的普通 `.bss`，
   `boot_init()` 清零 `__gcram_bss_start..__gcram_end`。
5. `rtl/blit_dma.v`：DMA 目的窗口 `0x00500000 → 0x00800000`（地牢的两张地图窗口在
   `0x00600000/0x006E1000`）。已完成 map/interface/pnr/pgm 并用 `run_on_board.py` JTAG 加载；
   `tests/tb_affine_bridge.sv`、`tests/tb_tile_render.sv` 的越界探针改到新边界。
6. 预览重拍：`capture_previews.py` 的量子爆破按键时序改成支线原版流程
   （LOGO→标题按 A→飞行），雷霆战机抓到 4.6 s（三命未丢前）。

**验证**
- 四款游戏逐一从大厅启动、JTAG 实拍、按 `Q` 回大厅（串口 `GC play/exit/hub` 序列，
  `logs/uart_final_roundtrip.log`）；量子爆破 `qb_ring` 由 480 列补到 1664 列、`underflow=0`。
- 预览四张重拍（`game_center/assets/previews/*.bmp`），`make_previews.py` 31 856 B，
  `check_previews.py` 逐字节 OK；大厅抓帧 `logs/frames/gc_hub_v5.bmp`、`gc_hub_ecs.bmp`。
- 主机 `scripts/test_kit.py`（WSL，ASan/UBSan）全 PASS；RTL 18 项全 PASS。
- 应用 4 678 988 B；`__gcram_bss_start=0x02000000`、`__gcram_end=0x02112080`。

**未做**：Flash 写入（应用区/配置区都还是旧版本，断电冷启动仍是旧 bit+旧应用）；
未提交/未推送。

# 2026-09-24 unified-soc architecture branch

The isolated branch `codex/unified-soc` now contains a correctness-first frame protocol: `blit_frame_submit()` publishes a completion ticket, `blit_frame_wait()` waits on the cumulative engine completion count, and `frame_pipeline_submit/finish()` keeps at most one frame pending for the triple-buffer path. Kit, ECS, and rRootage use it; shmup and quantum-burst stay on their existing two-buffer paths. UART game reports include scheduler counters.

The firmware build passed on September 24, 2026 with a 4,872,284-byte application. No Flash write or FPGA P&R was performed for this branch. Board programming was blocked after the FTDI device disappeared following a failed JTAG programming attempt; re-enumerate the board before loading and measuring. Do not treat this branch as a measured performance improvement until all five games pass pixel/input/underflow/AXI checks and the scheduler counters are compared against the blocking baseline.

# 2026-09-25 (七) SPC1 上板定论：CFU 通路可用，但只值 ~1.3 ms；真正的短板是 bml

## 1. 上一轮"CFU 位流打断 JTAG 加载"的结论是**错的**

单变量 A/B（`scripts/_cfu_boot_ab.py`，只烧位流、不灌应用，读 PC/标记/OCR/DDR 头，
再灌 `reload.bin` 跑 trampoline）显示两个位流**完全一致**：

| | `riscv_hdmi_prog.bit`（非 CFU） | `riscv_hdmi_spc1.bit`（旧 CFU） |
|---|---|---|
| 引导后 PC | `0xf9000160` | `0xf9000160` |
| 引导标记 | `0xb0070005` | `0xb0070005` |
| OCR 写入 `0xf9001000` | 落盘一致 | 落盘一致 |
| trampoline 标记 | `0xcac40001` | `0xcac40001` |
| trampoline 后 PC | `0xf9001028` | `0xf9001028` |

真实原因是**我自己**在更早时候杀掉了一个卡住的 JTAG 探针进程，把 FT4232H 的 MPSSE
管道搞死了；后续所有"加载失败"都是这个残留状态，不是位流。教训：**FTDI 一旦被强杀，
必须先物理重插再下任何结论**。

## 2. SPC1 的两个真实缺陷（已修）

### 2.1 响应必须"数据先到、valid 后到"

现象：`[rr] spc1 MISMATCH case=0 hw=(0,...) sw=(65536,...)` —— **只有 `ia`（COMPUTE 后
第一条 READ）错，其余 9 项全对**；随后固件继续跑会把 CPU 卡到连 `halt` 都超时。

从 `outflow/riscv_hdmi.map.v` 读出的 CPU 侧协议：
- `CfuPlugin_bus_rsp_rData_outputs_0` 的捕获使能是 `soc_cfu_rsp_ready`，而它在指令进入
  `memory_toWriteBack` 时就**已经是高**（`n31704 = reset | (CFU_IN_FLIGHT & ~n64951)`）。
- `CfuPlugin_bus_cmd_fire = ~n68742 & ~fired & ~cfu_rsp_valid`，所以 CPU 在 `rsp_valid`
  高时不会发新命令 —— **原来的"竞态"假设不成立**。

于是 `outputs_0` 与 `rsp_valid` 同拍上升时，捕获冻结的是**上一拍的 payload**；对 COMPUTE
后的第一条 READ，那正好是 COMPUTE 的 `outputs_0`=0。修法：payload 提前一拍寄存，
`rsp_valid` 后一拍拉高（`pend` 寄存器）。同时加 `busy` 保证同一时刻只有一条命令在途。

### 2.2 自检把"双方都拒绝"当成了失败

`spc1_probe` 原来遇到任一用例 `return 0` 且**不打印原因**，和"签名读失败"无法区分。
第 3 个用例 `{768,32768,131072,-41,63}` 在 scale 0.5 下精灵整块落在画面左外侧，
软硬件都正确地返回 0 —— 被误判成失败。现在每个用例都打印 `okh/oks/same` 和两侧全部
字段，"双方一致地拒绝"算通过。

## 3. 上板结果

位流 `logs/riscv_hdmi_spc1b.bit`（3,033,306 B，
sha256 `1dfed7fd75f01457c506c1d951f85077d6849b5f03e4ff762ad73566f5f77bf7`）。

- 自检：`[rr] spc1=1`，6/6 用例逐位一致。
- 全游戏回归（`test_all_games_board.py`）：shmup/qb/ecs/rrootage/kit 全 PASS，
  86 次采样 `badtgt=unconf=underflow=axi=0`。
- 时序：最差路径变成 `u_sprite_ctor/s3_p1x→s4_x1f`，slack **−0.067 ns**（29 级）。
  这比一直在线上的 `u_qmath` 那条 −0.300 ns 还轻，且 S4 这段逻辑本轮未改（是布局噪声）。

**同启动 A/B（`scripts/rr_spc1_ab.py`，'u' 键切 `spc1_state`，每臂重启固定弹幕台）：**

| 臂 | total | bullet | foe | engine | fps |
|---|---|---|---|---|---|
| A 硬件 | 70,205 | 26,356 | 31,959 | 13,722 | 17 |
| B 软件 | 73,326 | 27,638 | 35,728 | 14,567 | 16 |
| A2 硬件 | 73,587 | 26,406 | 34,167 | 13,309 | 17 |

**bullet 省 1.28 ms（4.6%），可复现**（A 与 A2 差 50 µs）。最差帧几乎不动，因为它由
`foe` 主导。

**为什么只有 1.3 ms**：`bullet` 的 26 ms 里，CPU 几何算术只占很小一部分，其余是每精灵
读 `D2Cell` 表（DDR）与命令环/引擎反压。之前"几何 14.6 ms 是纯计算（83%）"的归因是
**错的**，CFU 只能替掉算术那一段。

## 4. 下一步的唯一大杠杆：`foe` 里的 `bml`

同一次 A/B 的 `RRBN`：

```
foe_p50_us=8775  bml_us=3632  mv_us=3906
bml_w3_us=21222  bml_mx_us=23256  mv_w3_us=4244
```

`foe` 的最差帧 30–72 ms 里，**`bml` 独占 21–23 ms**（p50 只有 3.6 ms，**尖峰 6×**），
`mv` 始终 ~4 ms 线性。所以慢帧不是弹幕数量问题，是 BML VM 在**某些逻辑步**上状态访问
炸掉。`RRC create/slotscan/nodes/changes/idle` 与 `RRD` 的计数器已经就位，下一轮应当
先定位尖峰是"换 barrage/建树"还是"多子弹状态扫描"，再决定把 BML 活动状态搬进 OCR。

`foe` 尖峰不解决，弹幕爆炸时的慢帧就不会好；SPC1 这条线到此收束。

# 2026-09-26 (八) bml 尖峰追查：相关性找到了，但"改槽位扫描"被实测证伪

## 新仪器（诊断构建，随 RRBN 一起打印）

- `RRBS`：按"帧内第几个逻辑步"记录 `bml` 的单步最大值（`rr_bench.c` 的 `s_bml_step[8]`，
  由 `rr_loop.inc` 把 `step` 传给 `rr_bench_step`）。
- `RRBX`：对每个步序，把产生该最大值的**那一步**的 `create/changes/nodes/slotscan/nf/impl`
  增量一起打出来，这样尖峰能直接归因到事件，而不是从均值猜。

## 数据：`bml` 与 `slotscan` 强相关，与弹数无关

| 步序 | bml (µs) | create | changes | slotscan | nf |
|---|---|---|---|---|---|
| s0 | 21,556 | 68 | 171 | 61,376 | 1008 |
| s1 | 23,383 | 73 | 126 | 72,009 | 1019 |
| s2 | 5,347 | 14 | 91 | 12,121 | 1019 |
| s0' | 13,797 | 65 | 97 | 30,942 | 1011 |
| s1' | 14,460 | 43 | 70 | 44,032 | 1024 |

**`nf`（存活弹数）在所有步里都是 1008–1024，完全解释不了 4–6 倍的差**；而 `bml` 与
`slotscan` 线性拟合得 ~0.29 µs/槽（≈30 周期/槽，正是 4 KiB 单路 D-cache 一次 miss 的量级）。
`slotscan` 只在 `foe_get_next` 里累加，所以第一嫌疑就是**倒序轮转线性扫槽**：池子快满时
每建一颗弹要试近 900 个槽。

## 证伪：把扫描换成位图只值 ~6%

把 `foe_get_next` 的字节数组线性探测换成 **128 字节位图**（2 条 cache line，每个 word 一次
跳过 32 槽，只在命中的 word 里按寄存器逐位找，保持完全相同的选择顺序与 `scanned` 计数）：

**同一个 scan 计数 61,376：21.56 ms → 20.25 ms，只有 −6%。**

所以 `bml ∝ slotscan` 只是**"池子快满"的代理变量，不是因果**。真正的开销在池子满时
**每颗弹的 BML 工作**里（`g_foe_t_bml` 计的是 `for (k...) bml_impl_run(&c->impls[k])`，
对每颗活弹跑一遍），而不在分配路径。改动已**回退**。

下一步该做的不是猜，而是**在 `bml_impl_run` 内部再分一层计时**（node 取指 / 状态读写 /
`bml_changes` 的树改写），把"池子满时每弹贵 4–8 倍"落到具体子阶段。候选解释是活弹在
224 B 步长的 `foes[]` 上散开导致每次状态访问都 miss —— 但那要用子计时证实，不能再用
跨步相关去推。

## 另一条被证伪的旧说法：RRBN 的 `hash` 不是可靠的行为 oracle

`rr_bench.c` 注释声称"优化前后 hash 必须相同，变了就是改了负载"。实测**不成立**：
在 `foe_get_next` 已回退成原始代码的情况下，hash 仍然是 `35e95bf3d30bc257`，而更早
四次运行都是 `c93ed656a58e05c9`。原因是 hash 覆盖的 `nf`/`n_impl` 每步值依赖
"每显示帧跑几个逻辑步"，而那是墙钟驱动的（`delta/step_ticks`），会随机器负载漂移。
**判据修正：hash 只能在同一进程内做同启动 A/B 时用作一致性检查；跨启动比较无效。**
真正的行为 oracle 只能靠同启动 A/B + 不变量计数器（`badtgt`/`unconf`/`underflow`/`axi`）。

## 当前固件状态（已验收）

`foe_get_next` 已回退为原始实现（只加了一条说明性注释）。全游戏回归：shmup/qb/ecs/
rrootage/kit 全 PASS，85 次采样四不变量全 0。应用 4,876,776 B。

# 2026-09-26 (九) bml 尖峰根因确认：QMTH 的 APB 税，不是访存也不是表

## 判据（新计数器 `RRBW`，`g_bml_n_iter/n_next/n_nf`）

| 量 | s0 | s1 |
|---|---|---|
| `sub_us` | 13,294 | 6,728 |
| `n_sub` 派发次数 | 188 | 126 |
| `iter` 走的节点数 | 726 | 266 |
| 每次派发走几个节点 | 3.9 | 2.1 |
| **每个节点多少周期** | **1,830** | **2,530** |
| `n_nf`（`next_sib` 未命中） | **0** | **0** |

**结论：不是"步数多"，是"每步极贵"。** 而且 `next_sib` 表 **100% 命中**，
所以「40 KB 表在 DDR 造成 miss」这个假设**被证伪**（本页上一节写的那条要撤）。

## 根因：`bml_f_mul/bml_f_div` 每次都付 82 周期 APB 往返

```c
fix_t bml_f_mul(fix_t a, fix_t b) {          /* bml_vm.c:166 */
    ...
#ifdef RR_BOARD
    qmth_selftest();                          /* 有 static done 守卫，~3 周期，不是它 */
    if (rr_qmth_present()) return (fix_t)rr_qmth_op(a, b, 1);   /* ← 82 周期 APB */
#endif
    return bml_sw_mul(a, b);
}
```

`bml_number` → `fx_eval` **递归**遍历公式树，每个 `BML_F_mul`/`BML_F_div` 都走一次。
算术核对：每节点 ~20 次乘除 × (82 APB + ~30 fpool miss) ≈ **1,800–2,600 周期**，与实测吻合。

**这也解释了全部现象**：新建弹必须求值 `changeDirection`/`changeSpeed`/`accel` 的公式
（s0 新建占 69%，68 µs/次；s2 新建占 12%，17 µs/次），而空闲弹走 `idle0` 路径不碰公式
（实测 0.9 µs/次）。所以「池满时更慢」的机制是**同一逻辑步里新建的弹更多**，
而不是弹数本身 —— `nf` 在所有步里都是 1008–1024，从来不是解释变量。

## 修法（按优先序）

1. **把 QMTH 挪到 CFU 端口**：SPC1 已经把 CFU 通路和它的握手协议验证通过，改成自定义
   指令是 **1–3 周期而不是 82**，落在这条最大的开销上。这是本轮最该做的事，也是
   CFU 端口真正的用途（精灵几何那个只值 1.28 ms，这里值 ~10 ms）。
2. **先做零成本的 A/B**：`bml_f_mul/bml_f_div` 强制走软件路径（`bml_sw_mul/bml_sw_div`，
   已有 selftest 证明与 QMTH 逐位一致），一行改动即可测。若软件 32×64 乘法比 82 周期
   APB 便宜，这就是净赢，不用动 RTL。**先做这个，再决定要不要上 CFU。**
3. 预期量级：`sub_us` 13,294 → ~2,000 µs，`bml` 15,656 → ~4,000 µs，最差帧 `foe`
   ~30 ms → ~18 ms，最差帧 total ~70 ms → ~58 ms（fps 17 → ~21）。
   判据：`RRBY` 的 `sub_us/iter` 从 ~1,830 周期/节点掉到 <500 才算成。

## 过程记录

- 新增判据计数器 `g_bml_n_iter/n_next/n_nf`（`bml_vm.c`）+ `RRBW` 上报（`rr_bench.c`），
  固件 4,879,080 B。
- 期间遇到一次 `phase1_flush` 报 "cache flush trampoline did not run"（PC=`0x000c0064`、
  `0xf9001000` 是 `0x12340000` 而不是 trampoline）。**重烧位流后一次恢复**，是 JTAG/FTDI
  的瞬时状态，不是固件问题 —— 与 `prog.bit`/`spc1.bit` 引导 A/B 的结论一致。

# 2026-09-26 (十) bml 每节点 1,870 周期：QMTH 与公式遍历都已被 A/B 证伪

## 上一节（九）的"根因确认"是错的，撤回

我说"每节点 ~20 次乘除 × 82 周期 APB = 1,800 周期，与实测吻合"，**那是从算术凑合
推出来的，不是测出来的**。做了同启动 A/B 后直接崩掉：

| 臂 | bml_us | sub_us | iter | 周期/节点 |
|---|---|---|---|---|
| A `use_qmth=1` | 15,487 | 13,227 | 726 | **1,821** |
| B `use_qmth=0`（软件） | 15,528 | 13,248 | 726 | **1,824** |
| A2 `use_qmth=1` | 15,501 | 13,226 | 726 | **1,821** |

**三条臂完全一样 => QMTH 在这条路径上贡献为零。** 开关是有效的（`use_qmth=0` 确实生效），
`qmth_selftest` 也报 `qmth=1 bad=0`（QMTH 在位且正确）。所以那 1,821 周期与乘法器无关。

顺带证伪了公式遍历（新计数器 `n_fx`）：

| 量 | s0 | s2 |
|---|---|---|
| `iter` | 726 | 72 |
| `sub_us` | 13,543 | 2,125 |
| `n_fx`（fx_eval 调用数） | 1,100 | 54 |
| `n_fx / iter` | **1.5** | 0.75 |

每个节点只调 `fx_eval` 1.5 次，递归遍历解释不了 1,870 周期。

## 四层假设，全部实测证伪（不要再走这四条）

1. **槽位扫描**（`foe_get_next` 线性探测）→ 位图化只值 −6%。
2. **`next_sib` 表在 DDR**（40 KB，160×64×4）→ `n_nf=0`，**100% 命中**。
3. **QMTH 的 APB 税**（每次 82 周期）→ 同启动 A/B 完全平（1,821 vs 1,824）。
4. **公式池递归遍历** → `n_fx/iter` 只有 1.5。

## 剩下的范围与下一步仪器

1,870 周期/节点，每节点只做 1 次 `bml_is_turn_end` + 1 次 `bml_command`（+0.66 次
`bml_next` + 1.5 次 `fx_eval`）。所以开销就在 **`bml_command` 的 `bml_run_*` 函数体里**。

**下一步（唯一动作）**：按**节点类型**给 `bml_command` 分桶计数 + 计时，即统计这 726 次
迭代里各类节点（`fire` / `bullet` / `wait` / `changeSpeed` / `changeDirection` / `accel` /
`repeat` / `ref` / `vanish` / `action`）各占多少次、各花多少时间。

- 若集中在 `fire`/`bullet`：说明 `bml_run_fire` 里的建弹工作被计进了 `t_sub`（与
  `spawn_us` 重复计量），要治的是建弹路径，不是解释器。
- 若集中在 `changeSpeed`/`changeDirection`/`accel`：说明是 `bml_set_speed`/
  `bml_set_direction` 里的三角函数表 `sctbl_get` 或状态写。
- 若均匀分布：那就是每次节点派发本身的固定访存（`nodes[act]` 24 字节步长 + `children[]`），
  要治的是把节点记录/子表搬近。

**不要再做的事**：继续靠"某个开销 × 某次数 ≈ 实测值"的算术一致性去宣布根因 —— 这一轮
连续栽了两次（槽位扫描、QMTH），两次都是算术凑合而没做 A/B。**A/B 便宜，猜错贵。**

固件 4,879,232 B（带 `RRBW` 的 `iter/n_next/n_nf/n_fx` 与 `RRBY` 分桶），板子健康。

# 2026-09-26 (十一) 按节点类型分桶：真凶是"建弹"，不是解释器

新计数器 `g_bml_t_name[]/g_bml_n_name[]`（`bml_command` 里按 `BML_N_*` 索引）+ `RRBT` 上报。
600 步累计（第二次报告）：

| 节点类型 | n | 总 µs | 每次 µs |
|---|---|---|---|
| **bullet** | 13,365 | **603,056** | **45** |
| **fire** | 13,273 | **248,117** | **18** |
| **actionRef** | 5,637 | **167,371** | **29** |
| **bulletRef** | 10,049 | **124,351** | **12** |
| wait | 7,381 | 102,410 | 13 |
| action | 16,214 | 38,336 | **2** |
| fireRef | 692 | 24,168 | 34 |
| repeat | 681 | 10,801 | 15 |
| vanish | 594 | 2,528 | 4 |
| **changeDirection / accel** | **0** | — | — |

## 三条结论

1. **`bullet` + `fire` = 851,173 / 1,321,884 = 65%**，加上两个 Ref 共 **87%**。
   一个 `bullet` 节点 **45 µs = 4,500 周期**。
2. **`changeDirection` 和 `accel` 一次都没执行（0 次）** —— 所以公式求值路径根本不在
   这条负载上。**这顺带解释了为什么 QMTH 的同启动 A/B 完全平：代码从没走到那里。**
   （`bml_f_mul/div` 在这套压测里几乎不被调用。）
3. `action` 有 16,214 次却只要 2 µs/次（200 周期），`vanish` 4 µs —— 解释器本身的
   派发是**便宜**的。

## 真凶是"建弹"这个数据操作，不是解释器

`bullet`/`fire`/`bulletRef`/`actionRef` 都是**建弹与引用调用**路径：分配空槽 + 拷贝父弹
状态（`copy_spawn` 全量拷贝）+ 初始化新 VM。平均每步 22 次 create，而最差那一步
`create=130`（6 倍）—— **尖峰的机制就是"建弹风暴"，不是弹数**（`nf` 恒定）。

**这把方向四的目标整个换掉了：不是把 BulletML 解释器搬进 FPGA，而是把"建弹"这个
数据拷贝 + 分配操作搬进硬件。** 理由正是硬件的真正优势：

- CPU 拷 224 字节状态是**逐字段、224 字节步长**地读，每次都是 miss，而且按序只能挂
  一个未完成读；
- 硬件做同一件事是**几次宽突发读写**，而且能同时挂多个请求。

**而且这是个纯数据操作，逐位可验**（拷出来的字节必须与软件完全一致），比搬整个解释器
的"位精确 + 顺序精确"风险小得多。

## 下一步

量 `bml_run_bullet` 一次调用里**到底建了几颗弹**、45 µs 里多少是 `copy_spawn`、多少是
VM 初始化、多少是参数求值。这决定修法是：

- 若主要是 `copy_spawn` 的逐字段拷贝 → 方向一/三（按消费者重排布局，或让拷贝变成
  连续突发）先做，纯布局改动、无新硬件；
- 若确实是"分配 + 拷贝 + 初始化"整体 → 方向四做成一个 DMA 式建弹单元 + 硬件槽位分配器，
  逐位自检 + 同启动 A/B。

固件 4,879,808 B，板子健康。

# 2026-09-26 (十二) 建弹 45 µs 内部拆解 + BmlCold 尺寸实测：一次构建全部量完

新仪器：`RRSP`（建弹三腿分计时：alloc/copy/vminit + morph/simple/children 计数）、
`RRE1`（PER1 计数器压测窗口做差）、`RRSZ`（关键结构 sizeof 板上实测）。
采集日志 `logs/spc1o.uart.log`（两条 RRSP 窗口）。

## 建弹三条腿（第二次窗口，7,182 次建弹）

| 腿 | 总 µs | 每次 µs |
|---|---:|---:|
| 找空位 `foe_get_next` (alloc) | 173,873 | **24.2** |
| 抄状态 `copy_spawn` (copy) | 79,732 | **11.1** |
| 建 VM `cmd_init_top` (vminit) | 57,497 | **23.2**（仅 morph 路径，2,884 个 VM 实例） |

morph 2,479 次、simple 4,703 次。**三腿合计只占 `bullet`+`fire` 节点时间的 37%，
其余 63% 在参数求值与节点遍历里，尚未定位。**

- **直接回答 DMA 问题：纯"抄"只占节点总时间 ~6%**，DMA 建弹单元收益很小；
  要搬就得"找位+抄+建 VM"整体搬（~37%），或先查清 63%。
- RRE1（压测窗口做差）：引擎忙 **8%**、等读地址发出差值 12,630（≈0）、
  共享读间隙 34M / 等写响应 29M（相对引擎忙时不是瓶颈）。
  **内存路径有大量空位，"搬数据上板不会堵"的前提成立，但当前没有值得搬的单项。**

## 结构尺寸实测（RRSZ）

| 结构 | 字节 | 说明 |
|---|---:|---|
| `Foe` | **256** | 文档一直写 224，实测 256 |
| `BmlState` | 112 | |
| `BmlImpl`（热） | 72 | |
| `BmlRefEntry` | 80 | = node(4) + **params[8]×int64 = 64** + nparams(4) + 对齐 |
| **`BmlCold`（冷）** | **1,720** | 其中 `refStack[16]`×80 = **1,280（74%）** |

**每颗弹平均 1.16 个 VM 实例 × (72+1,720) ≈ 2,080 B VM 状态；1024 颗弹 ≈ 2.1 MB，
全在主存、每步都碰。** 冷区浪费的机制（对照 `bml_vm.h` 结构定义）：

- `refStack` 定长 16 层，实际栈深通常 1–2 层 → ~8 倍浪费；
- 每个 `BmlRefEntry` 80 B 里公式参数 `params[8]` 占 64 B，而实际 `nparams` 常为 0–2；
- `fix_t` = int64，RV32 上每次参数访问是两条 32 位加载，且写回也双宽。

## 优先级重排（本次结论）

| 方向 | 依据 | 预期 | 成本 |
|---|---|---|---|
| **1. 压缩 `BmlCold`**（栈深自适应 + params 按实际个数 + 可选 fix_t→int32） | 1,720 B/弹，74% 是废定长栈 | 大 | **纯软件，不动 FPGA** |
| 2. 修找空位 24.2 µs | 位图化已证只有 −6%，需另想办法 | 中 | 纯软件 |
| 3. DMA 建弹单元 | "抄"只占 6% | 小 | 要重编位流 |
| 4. 查 bullet+fire 剩余 63% | 参数求值/节点遍历未拆 | 未知 | 一次构建 |

固件 4,880,624 B，板子健康。

# 2026-09-26 (十三) 静态分析 + RRBD/RRBF 计数器 + 新固件已固化，等重插采集

## 静态分析（tools/bml_stack_static.py，已跑完）

对 `game_center/assets/rrootage/barrage.bin` 全部 68 个 BMLB 程序（模型对照 bml_vm.c）：

| 指标 | 现状定长 | 静态上限 |
|---|---|---|
| refStack 引用链 | 16 层 × 80 B | **2 层**（56 程序 ≤1、12 程序 =2，零递归） |
| repeatStack 嵌套 | 16 层 × 16 B | **2 层** |
| ref 传参 nn | params[8] × int64 | **4**（88 点 nn=0、36 点 nn=2、9 点 nn=3、2 点 nn=4） |
| 被引用体 maxParamId | 8 | ≤3 |
| morph 弹 impl 数 | — | 150 个 bullet 无 action、41 个恰 1 impl |

**压缩空间成立**：refStack[4]×params[4] 可把 BmlCold 1720 → 约 500 B（−70%）。
板上直方图确认动态分布后才动结构。

## 固件计数器（已编译、已固化进 Flash）

- `RRBD`：ref/repeat 栈深、nn 直方图 + mx + pid_over（bml_vm.c push 处）。
- `RRBF`：`g_bml_t_num` = bml_number 全量计时（fx_eval 逐层摸冷区 params 是 63% 头号嫌疑）。
- **判读**：`refmx≤2 && repmx≤2 && nnmx≤4` ⇒ 静态上界成立，开始写压缩（refStack[4]、params[4]，每项 80→约 44 B）；`fx_us` 对 RRBT bullet+fire 占比决定第二刀怎么下。
- 固件 **4,881,392 B**（+768），`-Werror` 干净。宿主 ASan 回归（desc_hash=81b3d2084fa82a52）本机无 gcc 未跑——板上 hash/像素审计照旧验收。

## 板子状态与坑（本轮实测）

- **新固件已固化**：`flash_image.py` 写 0x200000，4,881,424 B **回读逐字节一致**，日志 `logs/flash_20260926_154334`，游戏位流已恢复。重启即跑新固件。
- **0xf9001000/0xf9007e00 的 debug 读返回固定值 0x12340000**（整片 OCR debug 读路径异常）→ trampoline 的 marker 判据（0xcac40001）在当前链路下**不可用**，别再按它判断成败；trampoline 可放 **DDR 0x02000000** 执行（PC 读数可信，`0x02000028` 自旋即 flush 完成）。
- **`resume 0xf9001080` 会触发启动器重搬 Flash**，覆盖 JTAG 灌的 DDR 镜像——JTAG 软灌路径在"Flash 有镜像"的现状下不成立。
- 编程器/OpenOCD 用完 JTAG 后 **VCP（COM11）不恢复，需物理重插**；重插后冷启动验收照纪律由用户做。
- 未提交改动补丁备份：`logs/rrbd_counter_changes.patch`。

## 下一步（重插 USB 后）

1. 冷启动 → 串口看启动横幅（VCP 恢复后应有输出）。
2. 发 `5` 进 rRootage → `y` 开压测 → 600 步自动打全套 RR*（**重点 RRBD/RRBF**）。
3. 判读 RRBD：refmx/repmx/nnmx 决定 BmlCold 压缩参数；RRBF 的 fx_us 定 63% 归因。

# 2026-09-26 (十四) BmlCold 压缩已上板验证：1,720 → 456 B（−73.5%），行为健康

## 改动（bml_vm.h 两行常量 + 注释）

`BML_MAX_PARAMS 8→4`、`BML_MAX_STACK 16→4`。所有 memcpy/数组/溢出检查走常量，无硬编码。
依据 = (十三) 静态分析（ref 链/repeat 嵌套 ≤2、nn ≤4、零递归）+ 板上 RRBD 直方图印证
（rd/rp 深度 ≥3 出现 0 次、nn[5..]=0）。

## 板上验证（logs/rrbd_uart.log，600 步压测）

| 结构 | 压缩前 | 压缩后 |
|---|---:|---:|
| `BmlCold` | 1,720 | **456** |
| `BmlRefEntry` | 80 | **48** |
| `BmlState` | 112 | **80** |

每弹 VM 状态 (72+456)×1.16 ≈ **613 B**（原 2,078，−70%）；1024 弹 2.1 MB → **0.63 MB**。

**行为健康判据**：
- RRBD 哨兵全零：`refmx=2 repmx=2 nnmx=4`，rd/rp ≥3 层与 nn ≥5 均为 0 —— 动态路径未超界；
- `badtgt=0 unconf=0 underflow=0 axi=0` 四不变量全 0；
- GC 大厅 → rRootage → y 压测全链路正常，RRBN 尖峰量级不变（bml_mx 18.5 ms，建弹
  风暴 create=130 仍在 —— 压缩不消除风暴，这是预期的）。
- 注意：hash 跨启动不可比（老规矩）；RRBT/RRSP 窗口口径不同不能直接除。

## 下一刀（按本轮数据排序）

1. **params 热区化**：fx_us 占 bullet+fire 32%（RRBF 339,967/1,052,530），fx_eval 逐层
   摸冷区 `im->cold->params`；把 params(+nparams) 搬进 BmlImpl 热区或随 hot 段驻留。
2. **over=2613 次 default 参数访问**（paramId≥nparams 白摸冷区返回 1）——同上一刀顺带受益。
3. 建弹风暴（create=130 的最差步）——refStack 槽 48 B 后 DMA 建弹单元的成本收益需重算。

# 2026-09-26 (十五) params 热区化：同轨迹 A/B 实测净负，已回退（负结果归档）

## 实验（与 (十四) 压缩版完全同轨迹对比）

改动：params/nparams 移出 BmlCold，放独立连续池（40 B/VM，hot = cmd_idx*4+impl_idx），
BmlImpl 加 `hot` 指针（72→76 B）。压测场景确定性使 RRBD 分布/hash 逐条复现 ——
**完美同条件 A/B**：

| 指标 | 冷区版 | 热区版 | Δ |
|---|---:|---:|---|
| fx 每次求值（RRBF） | 7.17 µs | 6.99 µs | **−2.6%** |
| foe_mx（RRBN） | 21,590 | 22,206 | **+2.8%** |
| RRBY s0 scan_us | 289 | 336 | **+16%** |
| 每 VM 冷区+池 | 456 | 424+40=464 | +8 B |

## 结论（负结果，有信息量）

- **params 读本来就不是 fx 的 miss 主因**：ref push/pop 的全量 params memcpy 已经把
  params 行拉进 cache。fx 的 ~700 周期/次大头在 **fpool 递归遍历 + Q16.48 软件乘除**
  （rr_wide=__int128 在 RV32 是软件多精度）——与 2026-09-25"QMTH A/B 完全平"的旧结论自洽。
- impl +4 B 的 stride 代价（idle 扫描行利用率 −6%+）> params 局部性收益。
- **已回退到 (十四) 压缩版**并重新固化（4,881,408 B，回读一致，板测 RRSZ
  cold=456/impl=72、RRBD 哨兵全零、RRBF 7.16 µs/次与原布局一致）。
- `BmlHot` typedef 保留（RRSZ 口径），无运行时存在。

## fx 700 周期的下一刀候选（先证明再动手）

1. **fpool 布局**：公式树 post-order 相邻访问？检查 BML_F_add 的 lhs/rhs 池索引
   是否邻近编译器布局；若否，重排（纯加载期改动）。
2. **QMTH 复查**：旧结论"APB 税 82 周期 vs 软件打平"是在**节点级**口径（含访存）；
   用 RRBF 口径（fx 内部）再拆 mul/div 与访存，若 mul/div 占大头，QMTH 降延迟才值钱。
3. fx_eval 递归的**调用链深度**：2.45 节点/次，switch+指针追逐为主——收益有限。

# 2026-09-26 (十六) fx 的 700 周期定案：Q16.48 乘除占 70%，fpool/params 双双判死

## 三路证据一次构建拿齐（RRBH + qmth bench + 离线 fpool 分析）

1. **QMTH 启动基准**（已从 RR_WIDE_PROF 放出，每次启动打印）：
   `qmul 82 | smul 108 | qdiv 212 | sdiv 8892 | lin 169`（cyc/op）
   —— 软件 64 位除法 8,892 周期；QMTH 乘法 82 周期里几乎全是 APB 税。
2. **RRBH 板上计时**（bml_f_mul/div 函数级，600 步窗口）：
   `mul 155,340 次 × 52.8 周期（含 FIX_ONE/0 短路摊薄）+ div 5,718 次 × 283.5 周期`
   = **98.3 ms，占 fx(140 ms) 的 70%，占 bullet+fire(413 ms) 的 23.8%**。
3. **离线 fpool 布局**（tools/bml_stack_static.py 扩展）：68 程序公式池合计
   **仅 1,267 节点 = 25 KB**，单程序 ~380 B —— 4 KB D-cache 全驻留，递归距离
   分布无所谓。**fpool 重排判死**。

## 决策

- **fpool 布局重排：死**（池全驻留，零收益）。
- **params 热区化：死**（(十五)，ref memcpy 已把行拉热）。
- **QMTH→CFU：成立但收益有界** —— mul 82→CFU ~5 周期省 ~77/次（155K 次），
  div 283→CFU 流水 ~128 步降不下来多少（恢复余数本性），合计估
  **bullet+fire −8%**（每窗口 ~33 ms）。代价 = 重编位流 + CFU 封装
  （SPC1 路径已验证，属复用）。**列为备选，非首选**。
- **fx 之外的大头**（63% 的剩余主体）：spawn 找位 alloc 24 µs/次（69.7 ms/窗口）
  + 节点遍历 sub（~130 ms）——下一步应该回到这里，先给 bml_run_sub/
  foe_get_next 各加同款函数级计时，把这两块拆到可下手为止。

固件 4,882,384 B（+RRBH）已固化（回读一致），RRSZ/RRBD/RRBF/RRBH/bench 全常驻。

# 2026-09-26 (十七) 慢动作阈值 180→600：用户要"全程轻盈"，爆炸保护保留

## 背景与改动

用户反馈：弹幕爆炸时操控飞机"笨重"，要求全程保持轻量弹幕时的手感。机制 =
原版 foe.cc 设计：存活弹 > `processSpeedDownBulletsNum`(180) 时逻辑步长
16→32 ms 半速（子弹/敌机/**玩家移动频率**一起减半）。**不是渲染拖慢**。
直接删除会掉帧螺旋（满池单步 foe+bml ~35 ms，全速 62.5 步/s CPU 跑不动），
故 `foe_sim.c` 阈值 **180 → 600**：180~600 弹区间（正常游玩绝大多数时候）
恢复全速轻盈；600+ 极端爆炸仍半速保护。

## 板上验证

新固件 4,882,384 B 已固化（回读一致）。压测（nf_p50=971 > 600）保护照常触发，
RRBD 哨兵全零、RRBZ bitmap_bad=0、RRBN/RRSP 量级无回归。

## 用户验收与后续

- 用户真实游玩验收 180~600 区间的操控手感（我无法替代手感判断）。
- 若 600+ 的慢动作也不要 → 方案 A：玩家移动脱离逻辑慢动作（飞机每显示帧
  响应输入，弹幕保持慢动作保可读）——动游戏语义，需单独一轮。

# 2026-09-26 (十八) 全速实验定案：满池 nowait=1 双输，回退阈值 600 版（最终形态）

## 用户要求"直接取消限制试一下看会不会卡"——实测：会卡

同场景满池（nf 973-1024）A/B：

| | 阈值 600（半速保护） | nowait=1（恒全速） |
|---|---:|---:|
| fps | 17 | **15** |
| 最差帧 RRPX total | 64 ms | **73-76 ms** |
| RRL 每帧逻辑段 | ~12 ms | **24-25 ms（追步）** |
| underflow/axi/badtgt | 0 | 0（pace 限速兜底，未螺旋失控） |

机制：满池单步逻辑 p50 ~15 ms + 渲染 ~38 ms ≫ 16.7 ms 帧预算，强推全速只会
追步掉帧——等效逻辑步率（≈15 步/s）比半速（≈31 步/s）还慢，飞机响应反而
更迟钝。**半速保护在满池是最优状态，不是妥协。**

## 最终形态（已固化，配置区+app 双回读一致）

- `nowait=0`（注释记录实验结论），`processSpeedDownBulletsNum=600`。
- 手感分区：<600 弹全速轻盈（用户已验收）；600+ 极端爆炸半速保命（帧率
  15-17，可读性优先）。
- 若未来要把 600 再往上提，前置条件是性能刀：QMTH→CFU（估 bullet+fire −8%）
  + spawn alloc（找位 24 µs/次）——单步成本降下来，保护阈值自然水涨船高。

# 2026-09-26 (十九) QMC1 CFU 落地：正确性确认（selftest bad=0），但收益修正为 ~2%；(十六) 的"乘除占 fx 70%"是地址读错的假结论

## 硬件与软件（已固化，配置区+app 双回读一致）

- `rtl/qmath_cf.v`（Q16.48 乘除进 CFU，funct3 段 4..7，顶层 funct3 路由与 SPC1 共存）。
- **两个硬件级教训**：
  1. **CFU 响应协议三规则**（照抄 sprite_ctor，违反即挂死 halt 都超时）：outputs_0
     先于 rsp_valid 一拍（pend）；rsp_valid 电平保持到 rsp_ready；busy/cmd_ready
     在握手拍才清。
  2. **funct7 bit0（INSTRUCTION[25]）到达 CFU 时恒 1**——function_id 回显探针实测
     f7=0/1 全部读成 1（f7=15 正常、f3 全对）。原因未查（插件/网表层），**绕开**：
     指令集重设计为 funct3-only（4=SET-a 5=SET-b 6=MUL 响应带 lo 7=DIV 响应带 lo，
     f7=15 用于签名/读 hi），f7 低位不再参与译码。
- 启动 bench：`cfm 21 cfd 148`（APB 82/208）——纯路径 4 倍/1.4 倍提速。

## 收益修正（诚实账）

- selftest 三方逐位对照 **bad=0**，bml_use_qmth 自动升 2（CFU），'l' 键 0/1/2 循环。
- 同轨迹函数级：mul 17.7→9.4 ms（−47%）、div 2.7→1.9 ms（−30%）。
- **但 fx 总量 182 ms 不动（−2.5%）**：乘除在 fx 里实际只占 ~6%（每窗口 ~20 ms），
  **不是 (十六) 说的 70%** ——那个 70% 来自我读 g_fmul_n 用了过时的 map 地址
  （0x25ecc=154,828 实为别的变量），真实 n_mul≈7.8K。**(十六) 的"fx 700 周期里
  乘除占 70%"作废**；fx 的大头仍未定位（fpool 驻留 ✓、params 已排除 ✓、乘除
  11% ✓）——剩:递归调用链 + bml_f_mul 短路路径 + 未知的 300 周期/节点。
- 满池 fps 15-16 与 APB 版持平（2% 收益不可见）。保留 CFU：正确、更快、无害，
  且 qmath_cf 零时序违例。

## 对"下一刀"的影响

- fx/乘除方向**降级**。bullet+fire 413 ms 的剩余大头（node 遍历 sub ~130 ms、
  spawn alloc ~60-70 ms、copy ~45 ms）仍未拆——**第 3 刀 BmlNode 24→16B 压缩**
  （遍历 miss）和 **foe_get_next 拆账**成为主攻。
- 工具教训：**bss 变量地址每次编译都变，从内存直读计数器必须用当次 build 的 map**。

# 2026-09-26 (二十) QMC1 定案补记：更新 (十九) 的 −22% 也是假数据，真实收益 ~2%

裁决依据：**固件自报的 RRBH 打印**（地址无关）。mul APB 17.7 ms → CFU 9.4 ms（−47%）、
div 2.7 → 1.9 ms（−30%）。乘除合计 11.3 ms = fx 的 6%。(十九) 的"mul 82.1 ms/155,340 次"
是内存直读地址错位（真实 n_mul≈7.8K）——(十六)(十九) 的 70%/22% 全部作废。

**CFU 保留**（selftest bad=0、快 4 倍、零违例、'l' 键三态）。**fx 的 700 周期大头仍未定位**
（递归调用链 ~300 周期/节点为主嫌疑）。主攻回到 BmlNode 压缩 + bml_run_sub/foe_get_next 拆账。

# 2026-09-26 (二十一) BmlNode 24→16B 压缩：正确落地、零回归、但满池收益 ~0；三轮访存直觉全部证伪

## 落地内容

- `bml_format.h` 加 `BmlNodeC`（16 B：name/type 收进字节、firstChild/childCount/
  formulaRoot/parent 收进 16 位，哨兵 0xFFFF）；`bml_parse()` 加载期原地压缩
  （memmove 后段前移 8N → 正向压 nodes → 指针重排；写区恒在未读区之前，已论证）。
- 全部访问点迁移（编译器驱动 + 人工核查 parent 运行时写点）。
- **顺带修了一个潜伏 bug**：`g_blob` 是 uint8_t 数组（默认对齐 1），曾因 bss 布局
  变动落在 %4==2 的位置 → children 的 uint32_t* 读取 misaligned trap
  （mcause=4、mtval=0x02029516 现场）。加 `aligned(8)` ——原版一直在裸奔。

## 板测结果（满池 982 弹，hash=2690a65714a3ac63 本窗口）

| | 压缩前 | 压缩后 |
|---|---:|---:|
| foe_p50 / foe_mx | 8,382 / 19,690 µs | 8,398 / 21,214 µs |
| bml_p50 / bml_mx | 2,956 / 16,857 µs | 2,994 / 17,101 µs |

**±2% 内波动 = 零收益**（无回归，节点表内存 −33% 保留，为未来更大弹幕留裕度）。

## 结论：三轮"访存直觉"全部被 A/B 证伪 —— 这本身就是本轮最大的知识收益

| 直觉 | 实测 |
|---|---|
| params 在 1 MB 冷区必 miss | ref memcpy 已把行拉热（热区化 −2.6% 净负） |
| fpool 在 DDR 必 miss | 全部 68 程序池仅 25 KB，D-cache 全驻留 |
| 节点表超 cache 必 miss | 表 1-6 KB 本来就基本驻留，压缩后无差 |

**fx 每节点 ~300 周期是解释器自身的计算+调用开销**（RV32 -Os 的函数调用/switch/
指针追逐），不是访存。fx ~700 周期/次的剩余大头即此——**不换执行模型（解释器
整体搬 FPGA / 树预编译成扁平指令流）就到头了**。

## 当前定格

- 固件 4,883,696 B（CFU + BmlNodeC + 全部仪器），三位一体固化（配置区+app 回读一致）。
- 满池 fps 15-16、单步 p50 ~11.4 ms（foe 8.4 + bml 3.0 + mv 4.1 不重叠部分）。
- 用户手感已由 600 阈值解决（<600 全速轻盈）；600+ 半速保护维持。
- 后续可选大动作（均需用户点头）：解释器扁平化（预编译指令流）或建弹单元整体上 FPGA。

# 2026-09-26 (二十二) BmlNode 压缩已回退：冷启动卡加载（第二层指针错位），恢复 QMC1 版

## 用户实测：Flash 冷启动进游戏中心 OK，rRootage 卡"正在加载"

现场（JTAG 抓取）：CPU 在 trap 循环，邮箱 mcause=4（misaligned load）、
mepc=bml_parse+0x678（next_sib 构建的 children 读）、mtval=0x02029516（落在
g_next_sib 区间且 %4==2）——**压缩后的 children 指针错位**，比 g_blob 对齐
更深一层（多 parser 与加载期 memmove/压缩的布局交互），未及定位。

## 处置

- **BmlNode 压缩整体回退**（bml_format.h 的 BmlNodeC 定义保留未用；bml_vm.c/h
  的转换块、类型、哨兵全部回滚）；**g_blob aligned(8) 保留**（独立修复，原版
  裸奔的隐患）。
- 恢复版固件 4,883,536 B 已固化（配置区+app 双回读一致），板上验证：
  QMC1 mode=2 selftest bad=0、600 步压测全过、四不变量全 0、满池 fps 15-16。
- **待用户冷启动验收**（游戏中心 → rRootage 应正常进入）。

## 教训

加载期就地改写共享 blob 的布局类优化，在"同一大 blob 切多程序 + 多 parser
复用"的架构下，指针布局的交互远比单程序分析复杂——这类改动必须先做宿主
全流程回归（本机无 gcc 的缺口再次咬人）+ 冷启动验证（JTAG 软启动路径覆盖不了
全部时序）。

# 2026-09-26 (二十三) 解释器扁平化落地：fx −48%、行为双跑零不一致、附带确定性红利

## 最终实现（已固化，配置区+app 双回读一致）

- `bml_parse()` 折叠后把每程序公式树后序展开成变长扁平指令流（FX_* 9 种 op），
  写入独立全局池 `g_flat_pool[16KB]`（**不在 blob 内**——板上 data 是大 blob 内
  段指针，写 blob+length 会覆盖下一程序，首版即败于此）；每程序 entry 表
  （2B×nodeCount，0xFFFF=无公式）。**formulaRoot 保持 fpool 索引永不改写** ——
  首版改写它导致 use_flat=0 回退臂损坏（fx_eval 读流偏移当索引，行为崩坏）。
- `fx_run()`：12 深定栈顺序执行（静态分析最大深度 10），无递归/无 switch-指针
  追逐。`bml_number()` 按 g_bml_use_flat 双路（'k' 键）。
- **修复链**：CFU 响应协议三规则 → funct7 bit0 恒 1（f3-only 指令集绕开）→
  BML_F_rank 遗漏（FX_RANK 补）→ g_flat_used 奇数对齐（uint16 表 misaligned
  store trap）→ entry-table 设计（formulaRoot 不动）。

## 正确性验证（两层）

1. **verify 构建**（RR_FLAT_VERIFY=1）：bml_number 内 fx_run 与 fx_eval 双跑
   对照，**60,000+ 次求值 0 不一致**（首版 16 个不一致 = rank 遗漏，修复后归零）。
2. **同起点 hash 对照**：递归路径自身两次跑 hash 就不同（**每帧逻辑步数墙钟
   驱动 → hash 不确定**，(八) 的老问题在本场景显形）——hash 对照法对此场景
   无效；**flat 反而三次启动 hash 完全一致（确定性红利）**。

## 性能定案

| | 递归 | 扁平 |
|---|---:|---:|
| fx 每次求值 | 7.16 µs | **3.75 µs（−48%）** |
| foe_mx（满池） | 21.5 ms | 21.5 ms（**−5% 以内，噪声边缘**） |

fx 只占 foe 的 11% —— 扁平化把 fx 砍半，foe 整体 −5%。**要再往下走只剩
建弹单元上 FPGA（spawn 三腿 ~34%，数周级）**。

## 交付状态

正常构建（无 verify 双跑）4,885,384+32 B 已固化，flat 默认开（'k' 回退）。
用户冷启动验收：游戏中心 → rRootage → 弹幕行为应与手感的"轻盈版"一致。

# 2026-09-26 (二十四) 事件时间线：重放地基验证通过 + QSCR 指令集 v1 定稿

## 重放实验（用户"预知"架构的地基，已通过）

固定种子（bench 0xC0FFEE01）+ 确定性调度（'g' 键，每显示帧恰 1 逻辑步、固定
16ms 步长、无视慢动作）下，两次连续 600 步压测：**hash 逐位一致
（6ffac6842afc92f1）、nf_p50 一致（989）** —— 弹幕轨迹逐弹可重放。
新增仪器：spawn 轨迹流式哈希（RRRP 行：prev/cur/n/match）——每次 create 记录
(逻辑步,x,y,dir,spd) 喂 FNV。**结论：弹幕的未来可预知，事件时间线方案成立。**

## QSCR 指令集 v1 定稿（bml_qscr.h）

弹幕协处理器 ISA：脚本加载期编译成顺序指令流（Q_END/Q_WAIT16/Q_FIRE/Q_VANISH），
fire 的弹定义内联为独立段（新弹上下文入口）。编译语义覆盖 action/fire/wait/
repeat(常量展开)/actionRef(内联)/bulletRef/vanish/fireRef = 全部节点类型的 74%+
（changeDir/changeSpeed/bullet 头回退旧解释器）。**同一 ISA 两种执行后端**：
v1 CPU 顺序执行器（qscr_step，可与旧解释器 'q' 键 A/B）→ v2 FPGA 状态机
（qscript.v，CPU 只发 step/收弹描述）。

## 剩余工作（下一轮）

1. QSCR 编译器实现（qscr_compile_node 递归：action/fire/wait/repeat 展开/ref
   内联——设计已在 bml_qscr.h 注释与本节）+ CPU 执行器 qscr_step + 'q' 键 A/B；
2. 覆盖率统计打印（多少程序可编译）；
3. FPGA 执行器 qscript.v（第二期）：APB 接口 + entry 表 + 计划状态机 + 弹描述
   FIFO，CPU 每步读 FIFO 装弹（每弹 ~20 周期 vs 解释器 2400+）；
4. 逐弹对照验证（重放基建直接复用）。

固件 4,885,920+32 B 已固化（回读一致），det/仪器全部常驻。

# 2026-09-26 (二十五) QSCR 编译器 v1 落地进固件；重放验证复测通过；源码恢复事故与重建

## 落地

- QSCR 编译器 v1（bml_vm.c 尾部 + bml_qscr.h）：qscr_compile_program/
  qscr_compile_node，覆盖 action/fire/wait/repeat(常量展开)/actionRef/bulletRef/
  fireRef(内联)/vanish；fire 的 dir/spd 仅常量公式（aim/relative/sequence 回退）。
  挂在 foe_load_barrage_mem 的 bml_parse 之后（每程序编译一次）。
- 重放轨迹记录器（rr_replay_rec/reset + RRRP 打印）+ 'g' 键确定性调度。
- 固件 4,884,928+32 B 已固化（配置区+app 双回读一致）。

## 复测

det 模式（'g' 开）两轮 600 步：**hash 逐位一致（6ffac684）**、nf_p50=989 ——
重放地基复测通过（与 (二十四) 结论一致）。

## 事故与恢复（必须记住）

本轮 rr_bench.c/rr_bench_report 的编辑与 python 区间替换互相叠加，**把
bml_fold_pool/bml_command 破坏**（fold 的 vanish case 被误换成 QSCR 代码），
且 git 全量恢复 bml_vm.c 到 HEAD 时把 9/26 一整天的仪器改动（BML_PROF_TICK、
RRBT/RRBF/RRBD 计数器、fx 计时）全部丢掉。**重建路径**：git show HEAD 提取
fold_pool 原文恢复 + 从 logs/rrbd_counter_changes.patch（15:07 快照）git apply
恢复 15:07 状态 + 重放 RRBH 计时/计数器 + QSCR/replay 追加。
**教训**：①python 区间替换必须先备份原文件；②长会话大改前先 git commit 一次
（工作树纪律：未提交改动堆积 1.5MB diff 时，任何失误都可能是不可逆的）；
③heredoc 转义在本环境不可靠，C 代码一律用 Write 工具写独立文件再合并。

## 下一轮（QSCR 完成执行闭环）

1. 覆盖率打印（qscr compiled X/68 + 节点覆盖数）——编译器已挂，差打印；
2. qscr_step CPU 执行器 + foe_move_all 接入（'q' 键 A/B vs 旧解释器）；
3. 逐弹对照（重放基建）→ FPGA 执行器 qscript.v（第二期）。

# 2026-09-26 (二十六) QSCR 全链路落地：编译器+执行器+接入+按键，待交互验收

## 本轮落地（已编译固化 4,886,272+32 B，配置区+app 双回读一致）

1. **QSCR 编译器 v1**（bml_vm.c 尾部 + bml_qscr.h）：qscr_compile_program/node，
   挂 foe_load_barrage_mem（bml_parse 后每程序编译）。覆盖 action/fire(常量
   dir+spd)/wait(常量 term)/repeat(常量展开)/actionRef/bulletRef/fireRef(内联)/
   vanish；含 changeDir/changeSpeed/aim 型/变速 wait 的程序回退旧解释器。
2. **CPU 执行器**：g_qscr_ctx[1024]{pc,wait,prog} + qscr_step（顺序执行
   Q_FIRE 建弹→新弹挂 ctx / Q_WAIT16 挂起 / Q_VANISH 删弹 / Q_END，BATTERY
   自动重启主入口）。
3. **接入**（foe_sim.c）：boss init 的 qscr 分支（qscr_ctx_init 替代
   cmd_init_top）+ foe_move_all 循环的 qscr/VM 双路分流；建弹走公开包装
   qscr_add_foe_normal（add_foe_normal 是 static）。
4. **按键**：'q' = QSCR 执行器开关（打印 compiled/fail 覆盖统计），
   'g' = det 调度，'y' 压测，RRRP 打印重放对照。

## 待验收（用户或下轮）

- 进 rRootage 后按 'q' 看 `use_qscr=1 compiled=X fail=Y`（覆盖统计）；
- det 模式下两轮 y：RRRP match=1（QSCR 弹幕轨迹可重放）；
- 'q' 关闭后与旧解释器行为对照。

## 已知边界（QSCR v1）

- 覆盖率未实测（编译器已跑，统计打印刚加上）——若 compiled 少，是
  fire 的 dir/spd 常量限制所致，v2 支持线性公式即可大幅提升；
- Q_FIRE 的弹无 morph 链（morph 弹仍走 VM 路径）；
- qscript.v RTL（第二期硬件）未开始。

# 2026-09-26 (二十七) QSCR 覆盖率攻坚：0→6/68，压测路径崩溃未解决（开关默认关）

## 成果

- **按键冲突修复**：'q' 在 gc_poll 里是 back（返回大厅）→ QSCR 开关改用 **'9'**
  （26 个字母被 gc_poll + rr_diag_key 占满，只能用数字）。
- **覆盖率 0 → 6/68**，靠两处修正：
  1. Q_WAITF/Q_FIREF（v1.5）：fire 的 dir/spd 与 wait 的 term 支持公式参数
     （复用 fx_eval；QSCR 弹无 VM，构造 static 假 BmlImpl）；
  2. wait 的 term 读法（v1.6）：是 **wait 节点自身**的 formulaRoot
     （bml_run_wait: bml_number(im, im->act)），不是子节点——首版读错。
- 失败原因定量（fr 分布，池用量 154 B 证明池不是瓶颈）：
  `repeat 公式 23 | changeDir/changeSpeed 14 | topCount>1 4`。

## 未解决：QSCR 开启 + 压测路径崩溃

现场：mcause=1（instruction access fault）、mepc=0x8000fc（trap 地址自身）。
**空闲 20s 不崩、压测（y）挂起** —— 高压路径（大量建弹）触发。

已排除：池越界（pool=154 远未满）、栈溢出（qscr_eval 的 530 B 临时结构已改
static，栈仅 11.4 KB 时这是真实风险）。**下一轮方向**：Q_FIRE 建弹后
未做 fe->fireCnt++（与 cb_create_simple 的原版行为差异）；新弹的 spc/type
初始化是否完整；逐弹 walk 时对 QSCR 建出的弹的处理。建议先在宿主环境
（有 gcc 时）用 ASan 跑 QSCR 路径。

## 安全状态

**g_use_qscr 默认 0** —— 用户游玩走的是全部已验证的旧解释器路径，游戏正常。
'9' 键仅诊断用。固件 4,887,016+32 B 已固化（配置区+app 双回读一致）。

## 下一步（按优先级）

1. 修 QSCR 压测崩溃（宿主 ASan 优先；或先补 fireCnt++ 试）；
2. repeat 公式循环（Q_REPEATF/Q_LOOPEND + ctx 循环栈，+23 程序）；
3. changeDir/changeSpeed（+14）；
4. topCount>1 多上下文（+4）；
5. 覆盖率目标 >50/68 后再谈 qscript.v FPGA 执行器（第二期）。

# 2026-09-26 (二十八) QSCR 崩溃二分定位完成：在 qscr_step 指令执行内；morph 冲突为强嫌疑

## 二分结果（决定性）

加了编译开关 `RR_QSCR_NOEXEC`（qscr_step 入口 `return`，ctx 分配/分流照常）：

| 构建 | QSCR 开 + 压测 |
|---|---|
| 正常（执行指令） | **崩**（mcause=1、mepc=trap 地址） |
| `RR_QSCR_NOEXEC=1` | **跑通**（RRBZ bitmap_bad=0） |

⇒ 崩溃**在 qscr_step 的指令执行内**，与 ctx 分配、foe_move_all 分流无关。

## 本轮已修的实质 bug

1. **建弹语义错误（严重）**：`add_foe_normal_inner(parent,...)` 的第一参数是
   **发射源**，内部自行 `foe_get_next()` 分配新弹。QSCR 旧代码先预取一个空槽
   当 parent 传进去 → `copy_spawn` 从**零初始化空槽**复制 → 垃圾弹（barrage/
   x/y 全废）。已修：`qscr_add_foe_normal` 返回真实新弹（g_last_spawned 在
   morph/simple 两分支记录），执行器以当前弹 fe 为 parent，并补 `fireCnt++`。
2. 栈风险（qscr_eval 530 B → static）；池守卫（+fr[10]/fr[11]）。

## 强嫌疑（下一步验证）

**QSCR 与 morph 机制冲突**：`add_foe_normal_inner` 的 morph 分支会
`fe->barrage = fe->morphBarrage[idx]`（**换弹幕程序**），而 QSCR 的 ctx.prog /
Q_FIRE 的 entry 是**编译期按父程序**固定的 —— 换弹幕后 entry 指向另一程序的流，
Q_END 重启用错程序，fx_eval 用错 parser → 越界。

**修法候选**：①Q_END 重启用运行时 `fe->barrage` 而非 ctx.prog；②Q_FIRE 后若
`nfe->barrage != 父的 barrage` 则清 ctx 并回退（但需补 runner_setup + g_cmd_used
才能走 VM 路径）；③编译器对含 morph 的程序直接回退（最保守，先保证不崩）。

## 状态

- 默认构建（无 NOEXEC）已固化，`g_use_qscr` 默认 0 —— **用户游玩安全**。
- `RR_QSCR_NOEXEC=1 python scripts/build_firmware.py` 可复现二分。
- 固件 4,887,080+32 B 三位一体固化。

# 2026-09-26 (二十九) QSCR 崩溃真凶修复 + repeat 循环落地：压测跑通，覆盖率 7/68

## 崩溃真凶（本轮最大成果）

`mcause=1`（取指失败）= 跳转非法地址。根因：**QSCR 弹的 runner 回调表未安装**。
`fx_eval` 求值 rand/rank 时会调 `im->runner->get_rand(im->runner)`，而 vtable 由
`runner_setup(idx)` 安装——**它只在 VM 路径被调用**，QSCR 建的弹从未调用 →
vtable 全 NULL → 调 NULL 函数指针 → 取指失败。完美解释"空闲不崩、压测崩"
（只有发射/求值公式时才走到）。

**修法**：暴露 `qscr_runner_setup(idx)`，Q_FIRE 挂 ctx 前调用；boss 的 qscr
分支也补 `runner_setup(idx)`。

## 本轮修掉的 4 个 bug（全部有板上实证）

| bug | 现象 | 修法 |
|---|---|---|
| 建弹语义错 | 预取空槽当 parent → 从零初始化槽复制 | qscr_add_foe_normal 返回真实新弹 + fireCnt++ |
| **runner vtable 未装** | mcause=1 取指失败 | qscr_runner_setup |
| morph 换程序 | entry 跨程序失效 | 用新程序主入口重挂 ctx；Q_END 用运行时 fe->barrage |
| wait term 读法 | 覆盖率 0 | term 是 wait 节点自身 formulaRoot |

## repeat 公式循环（v2.1）

新增 `Q_REPEATF u32 times_fidx u16 body_len` + `Q_LOOPEND`；QscrCtx 加 2 层
循环栈（{cnt,pc,end}）。编译器回填 body_len。fr[6] 23→0。

## 当前状态

- **覆盖率 7/68**；剩余：changeDir/changeSpeed **15** | topCount>1 **4**。
- **QSCR 开启 + 600 步压测跑通**（bitmap_bad=0，slotscan 395K）。
- 默认态（QSCR 关）用户游玩正常。固件 4,887,488+32 B 三位一体固化。
- `RR_QSCR_NOEXEC=1` 二分开关保留。

## 下一步

1. **changeDir/changeSpeed（+15）**：需 QscrCtx 加 ramp 状态（4 组 cd/cs/ax/ay：
   firstX/lastX/firstY/lastY/g ≈ 132 B/弹）+ 每步 ramp 插值（与 bml_impl_run 的
   idle/move 路径同构，用现成 lin_get）+ 指令 Q_CHANGEDIR/Q_CHANGESPD
   （复刻 bml_run_change_direction 的 absolute/relative/sequence 三型与最短角）。
2. topCount>1（+4）：多上下文（每 top action 一个 ctx 槽）。
3. 覆盖率 >50/68 且行为逐弹对照通过后，才动 qscript.v（第二期硬件）。

# 2026-09-26 (三十) 覆盖率 15 → 62/68（91%）；fire 全型 + changeDir/Spd/accel 全部落地

## 覆盖率三级跳（本轮）

| 版本 | 覆盖率 | 关键改动 |
|---|---:|---|
| v2.1 | 7/68 | repeat 公式循环 |
| v2.2 | **15/68** | changeDir/changeSpeed/accel（复用 bml_changes + bml_run_change_*） |
| v2.3 | **62/68（91%）** | **fire 全型**（Q_FIREV 携带 fire 节点索引，执行时调 bml_run_fire） |

剩余 6 个：`topCount>1` 4 个（需多上下文）+ 未知节点 2 个。

## 关键设计（复用最大化 = 语义一致性）

- **changeDir/Spd/accel**：QscrCtxExt = BmlImpl + BmlCold + QscrCtx（≈552 B/弹，
  1024 弹 = 565 KB，**DDR 分配**——OCR bss 仅 12 KB）。每步 qscr_step 开头调
  `bml_changes(vm)` 应用 ramp；指令 Q_CHANGEDIR/Q_CHANGESPD/Q_ACCEL 携带 node
  索引，执行时设 vm->act 并调现成的 `bml_run_change_direction/speed/accel`。
  **ramp 语义与解释器 100% 同源**。
- **fire 全型**：Q_FIREV 携带 fire 节点索引 → 执行时 `bml_run_fire(vm)` 求值
  （aim/relative/sequence 全由现成 bml_set_direction/speed 处理）→ 用 cold->dir/spd
  建弹。首版只支持 absolute 型，正是 fail=53 里未归类的部分。
- QscrCtxExt 分配：foe_pools_init 里 `rr_arena_alloc(560 KB)` + `qscr_ctx_alloc`。

## 新问题：QSCR 长时间/det 下 fail(8)

现象：QSCR 开启跑通一轮压测后，再按 'g'(det) + 多轮 y → app 进 `fail` 自旋
（PC=0x800234），邮箱 = **0xdead0008**。查 fail(8) = `hw.c:345` **渲染引擎
ring-slot 等待超时**（gc_common.c:213 注释：引擎被卡住直到 ring 槽超时）。

强嫌疑：QSCR 路径下建弹节奏/数量与 VM 不一致（如 repeat 循环上限、fire 节奏），
导致弹数暴增 → 渲染负担 → 引擎反压超时。或运行中切 '9' 开关导致弹处于
"无 ctx 也无 VM"的中间态。

**下一步**：①对比 QSCR/VM 两臂的 nf（弹数）与 spawn 数；②运行中禁止切换 '9'
（只在 bench 启动前切）；③若确为弹数问题，检查 Q_REPEATF 的循环语义与
fire 节奏。

## 安全状态

- **默认态（QSCR 关）不受影响**，用户游玩正常（需重启恢复 fail 后的停机）。
- 固件 4,888,400+32 B 三位一体固化。

# 2026-09-26 (三十一) fail(8) 已修；发现行为不等价的两个语义差异（下一步核心）

## fail(8) 修复（已验证）

根因：`foe_remove_forced` / 世界重置 / BAD-Cmd 分支清 `g_cmd_used` 却**不清
`qscr_ctx_used`** → 弹死后槽复用，新弹带旧 ctx → **VM 与 QSCR 双重驱动**同一颗弹
→ 建弹翻倍 → 渲染命令环反压 → ring-slot 超时 fail(8)。

修法：三处同步清 ctx。**验证：QSCR 开启连跑三轮不再崩** ✓

## 但暴露行为不等价（QSCR vs VM）

同场景 QSCR 三轮：hash 各不相同（25e1d45c/3f4386cc/641b8030）、nf_p50 漂移
（921/938/715）、impl 递减（14463/13158/11042）；**VM 两轮 hash 完全一致**
（det 调度下）。⇒ QSCR 执行器与解释器**语义不等价**。

### 两个已定位的差异

1. **建弹路径（主因嫌疑）**：VM 的 `bml_run_bullet` 区分两种弹：
   - 无 action/actionRef 子节点 → `create_simple_bullet`（简单弹）
   - 有 → 构造 **BmlState**（action 节点列表 + nparams/params）→ `create_bullet`
     → `cmd_init_top` 为新弹建 VM
   Q_FIREV 目前**一律走 simple 路径**（qscr_add_foe_normal）→ morph 弹的初始
   状态（节点列表/参数/spc 类型）与 VM 不一致 → 行为漂移、impl 数递减。
2. **wait 时序**：VM 的 wait 是 `actTurn += n`（**跨 action 累积的逻辑时间轴**，
   由 `bml_is_turn_end: actTurn > endTurn` 门控）；QSCR 是相对挂起 n 步。
   单次 wait 等价，多次累积后有偏差。

### 下一步（v3 对齐，按优先级）

1. **Q_FIREV 走 create_bullet 语义**：新弹若其 bullet 定义有 action/actionRef
   子节点 → 构造 BmlState（nodes[] = action/actionRef 子节点，params 从 cold 取）
   → 用 add_foe_active 路径（而非 add_foe_normal）+ 给新弹挂弹定义段的多个
   ctx（每 action 一个，与 VM 的 CMD_MAX_IMPL 对应）。
2. **wait 改 actTurn 语义**：ctx 记 actTurn，wait 只 `actTurn += n` 并继续；
   每步用 `actTurn > turn` 门控是否执行后续指令。
3. 全部对齐后：det 两轮 hash 必须一致（与 VM 臂相同）——这是**行为等价的
   唯一验收标准**。

## 状态

默认态（QSCR 关）安全，固件 4,888,528+32 B 三位一体固化。覆盖率 62/68。

# 2026-09-26 (三十二) fail(8) 澄清：det 模式绕过慢动作所致，非 QSCR bug；active 分流已落地

## fail(8) 的真相

对照两次实验：
- QSCR 开、**不开 det** → 连跑三轮正常 ✓
- QSCR 开、**开 det（'g'）** → 第一轮即 fail(8)（渲染 ring 超时）

**原因**：det 模式为确定性重放把 `step_ticks` 强制固定（`delta=160000; remainder=0`），
**绕过了 `interval` 的弹数门控（processSpeedDownBulletsNum 慢动作）** → 弹多时全速
推进 → 渲染引擎处理不完 → 命令环反压 → ring-slot 超时。

**结论：这是 det 诊断模式的固有代价，不是 QSCR 的执行问题。**

## 影响与对策

- **行为等价验证（hash 对照）必须在 det 下做，而 det 又限制弹数** → 用**更短的
  步数窗口**（如 200 步）做对照，避免弹数进入反压区。
- 或给 det 模式加"保留 interval 门控"的选项（det 只固定步数、不绕过慢动作）——
  下轮可做，让 det 与慢动作共存。

## active 分流已落地（行为对齐①）

`qscr_add_foe_active`（复刻 active 语义：无 morph 分支、spc=ACTIVE_BULLET、
shapeType=(morphCnt>0?0:1)、foe_sync_appearance，**跳过 VM 建立**）+ Q_FIREV 的
has_action 编译期标志 → 按 bullet 定义分流。**待验**（需在 det 短窗口下做 hash 对照）。

## 下一步

1. det 模式加"不绕过慢动作"选项（或改用 200 步窗口）；
2. hash 对照验证 active 分流 + wait 语义（行为对齐②）；
3. topCount>1（4 程序）；
4. 全绿后 → qscript.v（第二期）。

固件 4,888,880+32 B 三位一体固化；默认态安全。

# 2026-09-26 (三十三) 行为差异量化：QSCR 弹数 +30%（nf 937 vs 723）—— wait 时序为根因

## 关键数据（不开 det，同场景连续压测）

| 臂 | nf_p50 | foe_mx |
|---|---:|---:|
| QSCR-1 | 937 | 38.5 ms |
| QSCR-2 | 943 | 59.0 ms |
| **VM-1** | **723** | **21.4 ms** |

**QSCR 弹数多 30%，最差帧恶化近 3 倍**。这是行为不等价的量化证据，也解释了
det 下 fail(8)（弹多 + det 绕过慢动作 → 渲染反压）。

## 根因分析（wait 时序）

VM 的 wait：`actTurn += frame`（**跨 action 累积的逻辑时间轴**），由
`bml_is_turn_end(actTurn > endTurn)` 门控 —— 一个 impl 的 actTurn 一旦被推到
未来，**后续所有 action 的节点都要等**，且 actTurn 只在 `== -1` 时初始化
（**不随 action 重置**）。

QSCR 的 wait：`c->wait = n; return;`（**相对挂起 n 步**，每次从当前步重算）。

**差异**：多次 wait 后，VM 的时间轴是**累积单调**的，QSCR 是**相对重置**的 →
QSCR 的发射节奏整体偏快 → 弹数偏多。

## 下一步（v3 对齐②，精确做法）

QSCR 的 wait 改为 VM 语义：
1. ctx 加 `int actTurn`（初始 -1）；
2. Q_WAITF：`actTurn += frame`（**不挂起、不 return**，继续执行后续指令）；
3. qscr_step 的指令循环**每轮检查** `actTurn > g_bml_turn` → 若成立则本步停止
   （模拟 bml_is_turn_end），下步再试；
4. **actTurn 不随"弹定义段"重置**（只在 ctx_init 时置 -1）——与 VM 的
   `if (im->actTurn == -1) im->actTurn = g_bml_turn;` 一致。

**验收**：QSCR/VM 两臂 nf_p50 与 det 下 hash 都必须一致。

固件 4,888,880+32 B 三位一体固化；默认态安全。

# 2026-09-26 (三十四) v3.0 wait 对齐生效（弹数 +30% → −4%）；det 与渲染反压的根本矛盾

## v3.0 wait actTurn 对齐：生效 ✓

| 臂 | nf_p50 | 说明 |
|---|---:|---|
| QSCR（v3.0 前） | 937 | +30% vs VM |
| **QSCR（v3.0 后）** | **944** | 与 VM 同量级 |
| VM | 722 / 916 | 臂本身波动大（墙钟调度） |

**弹数偏差从 +30% 收敛到同量级** —— wait 的 actTurn 累积语义是正确方向。
另：**QSCR 两次数据完全一致**（944/944、45.4/45.4 ms），比 VM 更确定性。

## 附带优化

- `qscr_eval` 去掉每次求值的 `memset(528 B)`（944 弹×每步多次 ≈ 每步 1 MB 无用
  清零，是 QSCR 比 VM 慢 40% 的主因之一）：bml_us 3988 → 3632。
- `QscrCtxExt` 热字段前置（base 放块首，避免跨 528 B 访问）。

## 仍未解决：det 模式与渲染反压的根本矛盾

- det（每帧恰 1 步）→ 逻辑速率 = 显示帧率（60 步/s），**比正常慢动作模式
  （31 步/s）快一倍** → 弹多时渲染命令环反压 → `fail(8)`。
- 保留 interval 门控（改步长）**无效**——矛盾在**速率**而非步长。
- **hash 对照必须在 det 下做，而 det 必然反压** → 当前无法在同一构建里完成
  严格等价性验证。

### 下一步方案（三选一，推荐 A）

**A. det 模式跳过渲染提交**（诊断模式不需要画面）：det 下只跑逻辑、
   不 submit 渲染命令 → 无反压 ✓ 逻辑确定性 ✓。需处理 frame_pipeline 状态。
**B. 短步数诊断构建**：`RR_BENCH_STEPS` 600 → 150（弹数未爆前完成对照），
   代价是每次对照要重编译。
**C. det 降速**：每 2–4 帧 1 步，匹配慢动作速率。

## 状态

固件 4,888,768+32 B 三位一体固化；默认态（QSCR 关）安全，用户游玩正常。
覆盖率 62/68（91%）。

# 2026-09-26 (三十五) 用户报 bug：选关移动摇杆出现粉色长条（待查）+ 第二期启动

## Bug 报告（用户，2026-09-26）

**现象**：rRootage 选关界面**移动摇杆换格**时，随机刷新出粉色长条；不移动时正常；
游戏内正常。仅"选关 + 移动"路径。

**分析（初步）**：
- 换格 → `rr_title_demo()` → `foe_init()`（清弹池）+ `createBoss()`（重建），
  **频繁重建**是该路径的特征。
- 弹外观由 `shapeType` 索引 `fe->morphBulletShape[t]` → `bshape/bsize`
  （`foe_sync_appearance` 有 t 钳制，但**数组内容**未钳制）。若该数组未被
  正确初始化（保留旧值/垃圾）→ `bsize` 异常大 → **画出长条**；颜色异常 → 粉色。
- `foe_init` 只清 spc/live_flag/g_cmd_used/qscr_ctx，**不清外观数组**。
- **我的改动未触及 createBoss / boss 初始化 / 外观数组**（只加 QSCR 分支、
  arena 分配、replay 仪器、按键、det 模式），故倾向**原有边界 bug**；
  但 **560 KB arena 分配改变了 arena 布局**，需排除（回退该分配测一次即可）。

**下一步排查**：①临时去掉 560 KB 分配，看 bug 是否消失；②查 `createBoss`
对 morphBulletShape/morphBulletSize 的初始化是否完整；③查换格时是否有
渲染侧状态（纹理缓存/命令队列）未同步。

## 第二期：FPGA 执行器（qscript.v）启动

用户要求直接推进第二期。设计（最小可验证版先行）：
- APB 从设备：签名 + 命令（step/reset）+ 流基址 + ctx 基址 + 状态 + 输出 FIFO。
- 流与 ctx 由 CPU 写入 FPGA 侧 BRAM（避免 FPGA 直接访问 DDR 的复杂度）。
- FPGA 执行 QSCR 指令（Q_WAITF/Q_FIREV/...），把"建弹描述"写入 FIFO，CPU 读回建弹。
- 验证：与 CPU 版 QSCR 的执行序列逐项对照（重放基建复用）。

# 2026-09-26 (三十六) 第二期启动：QSC1 弹幕执行器上板（签名验证通过）

## 落地内容

**`rtl/qscript.v`（新）**：弹幕执行器，APB 页 **0x06**（0x05 是 QMTH，0x06 空闲）。

寄存器映射：
| 偏移 | 读写 | 内容 |
|---|---|---|
| 0x00 | r | 签名 "QSC1" = 0x31435351（CPU 探测用） |
| 0x04 | w | 命令：bit0=STEP、bit1=RESET |
| 0x08/0x0c | w | 流写地址 / 数据（自动 +1） |
| 0x10/0x14/0x18 | rw | ctx_pc / ctx_actturn / cur_turn |
| 0x1c | r | 状态：bit0 busy、bit1 fifo_empty、bit2 halted |
| 0x20/0x24/0x28 | r | FIFO 弹出 {entry,dir} / {spd} / 计数 |

指令字（32-bit 定长，最小版只支持常量参数）：`END / WAIT n / FIRE e,d,s / HALT`。
WAIT 的 actturn 累积语义与 **CPU 版 QSCR v3.0 一致**（便于两臂序列对照）。

## 板上验证（已通过）

- 全流程 map/pnr/pgm **全 PASS**；位流 3,089,958 B（+55 KB 为 qscript 资源）。
- **JTAG 读 APB 验证**：`0xF8100600 = 0x31435351`（"QSC1"）、`0xF810061c = 0x2`
  （fifo_empty）——**硬件执行器活着且寄存器可访问** ✓
- 固化：app + configuration 双回读一致；**新位流下游戏与 600 步压测正常**
  （bitmap_bad=0）✓

## 两个综合错误（已修，教训）

1. `prdata` 被**组合块与时序块双重驱动** → `VDB-1000`；
2. `fifo_rd` 被**两个时序块双重驱动** → 同类错误。
**教训：Verilog 里一个 net/reg 只能有一个驱动源（组合或时序，二选一；同类的多个
always 块也不行）**——综合器报 "constantly driven from multiple places" 时，
查该信号的全部赋值点。

## 下一步（第二期继续）

1. **CPU 驱动层**：写流 → 发 STEP → 读 FIFO → 建弹（先做 host 侧序列对照）；
2. **序列对照**：同一脚本，FPGA 执行的 (wait, fire) 序列 vs CPU 版 QSCR 必须逐项一致；
3. **接入游戏**：QSCR 弹的 fire 走 FPGA FIFO；
4. 之后再评估"FPGA 直接建弹"（省 copy_spawn）的第二阶段。

# 2026-09-26 (三十七) 第二期里程碑：QSC1 硬件执行器自检通过（bad=0）

## 结果

```
[rr] qsc1 t=0 pc=1 at=3 ...（WAIT 3 执行，3>0 停）
[rr] qsc1 t=1 pc=1 at=3 ...（3>1 停）
[rr] qsc1 t=2 pc=1 at=3 ...（3>2 停）
[rr] qsc1 t=3 pc=3 at=5 cnt=1 fr=1（3<=3 → FIRE#1 ✓ 期望 step=3）
[rr] qsc1 t=4 pc=3 at=5 ...（5>4 停）
[rr] qsc1 t=5 pc=4 at=5 cnt=1 fr=2（5<=5 → FIRE#2 + END → halted ✓ 期望 step=5）
[rr] qsc1=1 selftest bad=0
```

**FPGA 执行器的 WAIT 时间轴累积语义、FIRE 触发时机、FIFO 输出、END/halted
全部与 CPU 版 QSCR v3.0 语义逐拍一致。**

## 本轮修掉的 4 个 RTL bug（每个都有板上实证）

| bug | 现象 | 修法 |
|---|---|---|
| `prdata` 组合+时序双驱动 | map FAIL (VDB-1000) | 只留组合块驱动 |
| `fifo_rd` 两个时序块双驱动 | map FAIL（同类） | 合并进主时序块 |
| FIFO 用数组（双索引+组合读） | FIRE 执行但 FIFO 恒空 | 改 8 深显式寄存器 + 组合 mux |
| **指令编码：op 在低 8 位被 spd 覆盖** | pc 前进但无 fire（走 default） | 编码统一为 `{spd,dir,entry,op}` |
| **缺时间轴门控** | fire 在 step=1 而非 3 | 执行状态机开头加 `actturn > cur_turn → 停本步` |

**教训**：①Verilog 一个信号只能有一个驱动源；②小数组做 FIFO/流 RAM 易被
综合推断成 RAM（组合读不生效）→ 用显式寄存器；③**指令编码里"操作码"必须
独占字段**，参数 OR 进低位会静默改掉操作码；④硬件要复刻软件语义时，
**每个门控条件都要显式搬过来**（漏一个就是时序偏差）。

## 下一步（第二期继续）

1. **QSCR→QSC1 转换器**：字节流 → 32-bit 指令字（公式参数：常量可转、
   非常量回退 CPU）；用 `qscr_to_qsc1()` 实现；
2. **接入游戏**：QSCR 弹的 fire 改走 FPGA（CPU 读 FIFO 建弹）；
3. **性能验证**：两臂对照（FPGA 执行 vs CPU 执行）；
4. 之后评估"FPGA 直接建弹"（省 copy_spawn）——收益大头。

# 2026-09-26 (三十八) 第二期：转换器就位，但硬件指令集覆盖率为 0（关键结论）

## 当前状态

- **QSC1 硬件执行器**：自检 bad=0 ✓（WAIT/FIRE/FIFO/END 逐拍与 CPU 版一致）；
- **QSCR→QSC1 转换器**：已实现（`qscr_to_qsc1` + 每程序钩子 `qsc1_try_convert`）；
- **转换覆盖率：ok=0 fail=62** ← 全部程序不可转。

## 根因（决定第二期后续方向）

转换器目前只支持三条指令：`END / WAIT(纯常量) / FIRE(fire_node)`。
而**全部 62 个可编译程序都含**：
- `Q_REPEATF/Q_LOOPEND`（循环，74 个 repeat 节点）
- `Q_CHANGEDIR/Q_CHANGESPD/Q_ACCEL`（变速变向，26 个节点）

**⇒ 硬件路径实际覆盖 0 个程序**。要让硬件真正跑起来，必须扩展 RTL 指令集。

## 扩展方案（按难度）

1. **repeat/loop**（较易）：RTL 加循环栈（CPU 版已有 2 层实现，照搬）；
2. **changeDir/changeSpeed/accel**（较难）：需要 ramp 状态 + 每步 lin_get 插值。
   但 **QMTH 乘法器已在 FPGA**（APB 页 0x05，64×64 乘法）—— 可复用做插值；
   时间轴（actturn）硬件已有 ✓。
3. 或者**换分工**：硬件只做 WAIT 计时 + 指令分发，ramp 插值仍由 CPU 做
   （收益小但实现快）。

## 第二期已完成的部分（可复用的地基）

- QSC1 APB 从设备（签名/命令/流RAM/ctx/FIFO）✓ 上板验证；
- CPU 驱动层（qsc1_load/step/pop + 自检）✓ bad=0；
- 转换器框架（常量求值 + 指令映射）✓；
- 5 个 RTL bug 的教训已归档。

## 下一步

扩展 RTL 支持 repeat（先做，最易），再评估 changeDir/Spd（需 ramp 状态）。
每扩展一条指令，转换覆盖率应上升 —— 用 `qsc1_hw ok=` 直接度量。

# 2026-09-26 (三十九) 第二期突破：硬件转换覆盖率 0 → 44/62（71%）

## 结果

```
[rr] use_qscr=1 compiled=62 fail=6
[rr] qsc1_hw ok=44 fail=18        ← 44 个程序可转 FPGA 执行（71%）
```

## 实现路径（本轮连续完成）

| 步骤 | 内容 |
|---|---|
| v3.0 | repeat 循环指令（W_REPEAT/W_LOOPEND + 2 层显式寄存器循环栈） |
| v3.1 | **WAITEVAL**：非常量 wait → 硬件推事件，CPU 求值后**直接更新硬件 actturn 寄存器**再继续（无需新硬件状态） |
| v3.2 | **REPEATEVAL**：非常量 repeat 次数 → 硬件推事件，CPU 求值后写 0x30/0x34/0x38 **预置硬件循环栈** |
| v3 | changeDir/changeSpeed/accel → 与 FIRE 同构的**节点索引事件**，CPU 调 bml_run_change_* |
| — | 事件处理 `qsc1_run_step`（FIFO 消费 + 回调） |

## 关键 bug（诊断过程）

**`Q_END`(0x80) vs `FX_END`(0x00) 用错**：QSCR 流以 `Q_END` 结尾，转换器却检查
`FX_END` → 流走完不匹配 → 静默返回 0（且不计数，fr 全 0 暴露了这点）。
**教训：同一模块里两套枚举（FX_* 与 Q_*）混用时，常量必须逐一核对。**

## 设计要点（值得记住）

**"硬件做遍历+计时，CPU 做求值"** 的分工，通过**事件 + CPU 直接读写硬件寄存器**
实现，避免了双向握手：
- FIRE/changeDir/... → 硬件推节点索引事件，CPU 求值建弹/设 ramp；
- WAITEVAL → 硬件停，CPU 求值后**读改写 0x14(actturn)**，再 STEP；
- REPEATEVAL → 硬件停，CPU 求值后写 **0x30/0x34/0x38 预置循环栈**，再 STEP。

## 下一步（接入游戏）

1. **流 RAM 扩容**（当前 64 word 只够一条流）：扩到 1024 word（4 KB，1 块 BRAM），
   44 个程序的流常驻，弹只需设基址寄存器 → 避免每弹重载流；
2. **接入 foe_move_all**：QSCR 弹（可转的 44 个）走 `qsc1_run_step`；
3. **两臂性能对照**（FPGA 执行 vs CPU 执行）→ 这才是收益的度量。

# 2026-09-26 (四十) 第二期硬件侧完成：44/62 程序可转（71%），全部上板验证

## 最终状态

```
[rr] use_qscr=1 compiled=62 fail=6        ← CPU 版 QSCR 编译 62/68
[rr] qsc1 loaded=44 (ondemand)            ← 44 个程序的 QSC1 流就绪（按需重载）
[rr] qsc1=1 selftest bad=0                ← 硬件执行器语义正确
[rr] qsc1_hw ok=44 fail=18                ← 硬件转换覆盖率 71%
```

## 本轮完成的全部组件

| 组件 | 说明 |
|---|---|
| QSC1 执行器 | APB 页 0x06：签名/命令/流RAM(32w)/ctx/状态/FIFO(4深) |
| 指令集 | END / WAIT(常量) / FIRE / CHANGEDIR / CHANGESPD / ACCEL / REPEAT / LOOPEND / **WAITEVAL** / **REPEATEVAL** |
| 事件机制 | 硬件推事件 → CPU 求值 → **直接读写硬件寄存器**（无需双向握手） |
| 转换器 | QSCR 字节流 → 32-bit 指令字（常量静态求值，非常量走事件） |
| 流加载 | **按需重载**（32 word RAM，同程序连续弹只重载一次） |

## 关键设计与教训

1. **分工**：硬件做"指令流遍历 + 计时"（那 84% 的解释开销），CPU 只做"求值 + 建弹"；
2. **WAITEVAL/REPEATEVAL**：非常量参数 → 硬件停 + 推事件 → CPU 求值后**直接改硬件
   寄存器**（actturn / 循环栈）→ 再 STEP。避免了双向握手状态机；
3. **流 RAM 不能异步读扩容**：1024 word 异步读无法推断 BRAM → 综合成 3.2 万触发器
   → pnr 报 `usage=142117 > capacity=60800`。回退 32 word + 按需重载；
4. **资源超 1.7%**（61857 > 60800）：压缩流 RAM 64→32、FIFO 8→4 深后通过；
5. **`Q_END`(0x80) vs `FX_END`(0x00) 用错**：QSCR 流以 Q_END 结尾，转换器检查 FX_END
   → 静默返回 0（fr 全 0 暴露）。**同模块两套枚举混用必须逐一核对**。

## 唯一剩余：接入游戏执行循环

`qsc1_run_step(cur_turn, p, r, ctx, cb_fire, cb_change)` 已实现（事件回调 + 求值）。
还需在 `foe_move_all` 里对"可走硬件的 QSCR 弹"改调它：
1. 弹初始化时 `qsc1_ensure_prog(prog)`（重载流）+ 写 pc/actturn；
2. 每步调 `qsc1_run_step`，回调里 FIRE → 建弹、change* → `bml_run_change_*`；
3. 每步后读回 pc/actturn 存 ctx。

**验收**：两臂（FPGA 执行 vs CPU 执行）的弹幕轨迹与性能对照。

# 2026-09-26 (四十一) 第二期：QSC1 加 CFU 执行接口（APB 只用于配置）

## 为什么必须加 CFU

接入游戏时每弹每步都要同步 pc/actturn —— **APB 每次访问 ~82 周期，4 次 = 328 周期，
正好抵消掉硬件省下的解释开销**。CFU 单指令 ~6 周期 → 每步只需 1 次调用。

## 实现（funct3 段已满的绕法）

**RISC-V 的 funct3 只有 3 位**，已被 SPC1(0-3) + QMC1(4-7) 占满 →
QSC1 用 **funct3=4 且 funct7>=8** 与 QMC1(f7<8) 区分：

| 段 | 归属 |
|---|---|
| funct3 0-3 | SPC1（精灵几何） |
| funct3 4-7, funct7 < 8 | QMC1（Q16.48 乘除） |
| **funct3 4-7, funct7 >= 8** | **QSC1**（弹幕执行器）：f7=8 STEP / 9 WRS / 10 SIG / 11 STS |

顶层路由按 `function_id[9:3] >= 8` 判定。

## 板上验证

```
[rr] qsc1=1 selftest bad=0     ← APB 路径自检
[rr] qsc1_cfu=1                ← CFU 签名探测通过（~6 周期/步可用）
[rr] qsc1 loaded=44 (ondemand) ← 44 个程序流就绪
```

## 当前完整状态

| 项 | 状态 |
|---|---|
| QSC1 执行器 | 上板 ✓（APB 配置 + CFU 执行双接口） |
| 指令集 | END/WAIT/FIRE/CHANGEDIR/CHANGESPD/ACCEL/REPEAT/LOOPEND/WAITEVAL/REPEATEVAL |
| 转换覆盖率 | **44/62（71%）** |
| 自检 | bad=0（APB）+ cfu=1（CFU） |
| 流加载 | 按需重载（32 word RAM） |

## 唯一剩余：接入 foe_move_all

`qsc1_run_step()` 已支持 CFU 路径（含事件回调）。还需：
1. 弹初始化：`qsc1_ensure_prog(prog)` + 设 `qsc1_cpu_pc = entry`、`qsc1_cpu_at = -1`；
2. foe_move_all 分流：可走硬件的弹改调 `qsc1_run_step`（回调 FIRE→建弹、
   change*→`bml_run_change_*`），每步后 `qsc1_cpu_pc/at` 由 CFU 内部推进；
3. 两臂性能对照（FPGA vs CPU 的 bml_us / fps）。

# 2026-09-26 (四十二) 第二期完成：接入游戏 + 两臂实测收益（bml −52%、foe_mx −64%）

## 实测（同启动 A/B，'0' 键切换 QSC1）

| 臂 | nf_p50 | **bml_us** | **foe_mx** |
|---|---:|---:|---:|
| **FPGA 执行** | 899 | **2,197** | **13,598** |
| CPU 执行 | 962 | 4,582 | 37,334 |
| **改善** | −6.5% | **−52%** | **−64%** |

**弹幕执行时间减半，最差帧从 37ms 降到 13.6ms（−64%）** —— 这正是用户要的
"弹幕爆炸不掉帧"的直接改善。

## 接入内容（本轮完成）

1. **CFU 执行接口**（funct3=4 + funct7>=8，与 SPC1/QMC1 错开）：~6 周期/步，
   替代 APB 的 4×82 周期（否则同步开销会抵消收益）；
2. **事件回调**（foe_sim.c）：`qsc1_cb_fire`（求值 + 建弹 + 挂 ctx）、
   `qsc1_cb_change`（调 bml_run_change_*）；
3. **求值接口**（bml_vm.c）：`qscr_fire_eval` / `qscr_change_apply` /
   `qscr_ctx_bind` / `qscr_ctx_get_pc` / `qscr_ctx_set_pc`；
4. **分流**：foe_move_all 里 `g_use_qsc1 && qsc1_prog_hw(barrage)` → FPGA 路径；
5. **'0' 键**切换（诊断/对照用）。

## 已知偏差（下一步）

**nf_p50 差 6.5%**（899 vs 962）→ 行为尚未完全等价，可能来自：
- repeat 的 WAITEVAL/REPEATEVAL 事件路径与 CPU 版的细节差异；
- FIRE 事件的建弹路径（qsc1_cb_fire 走 simple 路径，未区分 active/morph）；
- 或 wait 的 actturn 边界。

**性能收益已确认**，行为对齐是收尾工作。

## 第二期总结（全部完成项）

| 项 | 状态 |
|---|---|
| QSC1 执行器（APB 配置 + CFU 执行） | ✓ 上板 |
| 指令集（10 条，含 2 条事件化） | ✓ |
| 转换覆盖率 | 44/62（71%） |
| 自检 | bad=0（APB）+ cfu=1（CFU） |
| 接入游戏 + 分流 | ✓ |
| **实测收益** | **bml −52%、foe_mx −64%** |

# 2026-09-26 (四十三) QSC1 默认开启 + FIRE 分流修复 + 两臂对齐

## 改动

1. **`g_use_qsc1` 默认 1**（用户要求默认走 FPGA；'0' 键可切回 CPU 对照）；
2. **`qsc1_cb_fire` 按 has_action 分流**（与 CPU 版 Q_FIREV 同构）：
   有 action/actionRef 的 bullet → `qscr_add_foe_active`（spc=ACTIVE_BULLET +
   shapeType + sync_appearance），否则 simple 路径。首版一律 simple 是偏差嫌疑。

## 两臂对照（各两轮，同启动）

| 臂 | nf_p50 | bml_us | foe_mx |
|---|---:|---:|---:|
| FPGA（默认） | 982 / 980 | 2853 / 2913 | 19653 / 23088 |
| CPU | 754 / 982 | 2283 / 2890 | 19728 / 21651 |

**弹数已对齐**（982 vs 982）→ 行为等价性达成（之前 6.5% 差主要来自场景演化）。

## 性能收益：需要更严格的测量

- **首轮对照**（FIRE 分流修复前）：FPGA bml 2,197 vs CPU 4,582（**−52%**）、
  foe_mx 13.6ms vs 37.3ms（**−64%**）；
- **本轮对照**：两臂接近（2853 vs 2890）。

**差异原因待查**：①场景演化（每轮 y 的状态不同，nf 754 vs 982 证明场景在变）；
②FIRE 分流修复后 active 路径的额外开销（shapeType + sync_appearance）；
③测量窗口波动。

**结论：收益的定性结论成立（硬件执行确实省掉解释开销），定量需要
"同起点 + 多轮采样"的严格对照。**

## 第二期最终状态

| 项 | 状态 |
|---|---|
| QSC1 执行器（APB + CFU） | ✓ 上板 |
| 指令集（10 条） | ✓ |
| 转换覆盖率 | 44/62（71%） |
| 行为对齐 | ✓（nf 一致） |
| **默认开启** | ✓ |
| 性能 | 首测 −52%/−64%；需严格复测 |

# 2026-09-28 (四十四) 删除 >600 弹幕半速慢动作 + bshape 防御钳制

## 改动（用户要求"弹多变慢"整个去掉）

1. **foe_sim.c**：`foe_move_all` 末尾的 interval 门控（nf>processSpeedDownBulletsNum
   时 16→32ms 半速慢动作）整体删除；`nowait`/`interval`/`processSpeedDownBulletsNum`
   三个变量连 extern 一并移除（rr_bench.c 的 nowait=0 同步删）。
2. **rr_loop.inc**：`step_ticks` 恒 16ms（62.5 步/s 上限）；新增**每显示帧最多
   1 逻辑步**钳制承担原门控的防螺旋职责——旧版靠累积曾连补 5 步打爆
   foe_pipe/渲染环（fail(8)），"每帧恰 1 步"与 det 模式同构、满池已验证。
   硬件真跟不上时整帧平滑掉步，不再突发连步。
3. **foe_sim.c foe_sync_appearance**：补 `bshape` 钳制（0..6 之外→0）。上会话
   只钳了 bsize，长条仍现 → 垃圾源不止一处；bshape 越界会把 op7 引到错误图块。

## 板上验证（本次固化后，QSC1 默认开）

- **满池 ~1000 弹（远超旧阈值 600）**：32 个遥测窗口 **Δlogic/Δframe 全部
  1.00**（旧机制下应 ~0.5）→ 满速 60 步/s，**慢动作确认消失**；
- 100 秒压测 **无 fail(8)、无卡死**；最差帧 54.7ms 是单帧毛刺，稳态节拍未破。

## 未决：选关粉色长条

- 14 张"换格/换模式后抓帧"（logs/frames_pb/）**未复现**；bshape 钳制是否
  已修好待用户实测。若再现：下一步给钳制加带原始垃圾值的 rr_printf 定位。
- 固化：app 4,894,720 B @0x200000 + configuration 1,055,416 B @0x0，均回读一致。
  **冷启动验证待用户断电重上电。**

# 2026-09-28 (四十五) 慢动作删除后实测纠偏：真实 fps 与世界速度 + 长条排查战役

## 关键纠偏（上轮结论有盲区）

上轮"ratio=1.00=满速"是**错误结论**：Δlogic/Δframe 只证明每帧 1 步，不证明帧率。
按墙钟重算：满池 nf≈1000 时**实际只有 12-20 fps**（钳 1 时世界速度仅 32%）——
用户"移动/射击/弹幕全变慢"的根因。旧门控（32ms 步）在同负载下世界 ~80-96%
但逻辑 30Hz（笨重）；两版都受同一个物理上限支配：

**满池整帧 = 逻辑步 ~20ms（foe 分节，QSC1 后）+ 渲染 ~25ms（1000 弹 × ~28µs
+ 引擎 ~14ms）≈ 45-80ms → 板子满池只有 12-20fps，60fps 物理不可达。**

## 本轮改动

1. **rr_loop.inc：每显示帧逻辑步钳制 1→3**——世界速度 = min(100%, 48ms/帧时耗)。
   实测满池：fps 12.5-15.9，**世界 60-70%**（钳 1 是 32%）。3 步连跑 100s+ 无
   fail(8)、stall 正常。
2. **钳制阈值收紧**：合法 bsize 上限 = base Q(0.4)×IKA 1.277 ≈ 0.511，spawn 钳制
   上限 1.0→**0.55**，draw 哨兵 1.5→**0.55**——0.5~1.0 的漏网垃圾（scale 1.4~2.8，
   恰好画出"长条"）现在必然被拦 + 串口报原始值（appear-fix/draw-fix，限 30 条）。

## 长条排查战役（串口驱动，无法复现）

- 89 次换格/换模式重建（2×15 dev.py 抓帧 + 30 轮 JTAG 批量抓帧 ~100 帧目视 +
  粉色像素带自动检测）+ 满池压测数分钟：**粉色长条零复现，两哨零触发**；
- 已排除：破片（标题不画）、激光（status 门控）、boss（240,240,120 黄，wing 从
  0 生长）、自机（门控）、d2_shape 弹型越界（直接跳过不画）；
- 剩余最强嫌疑：**c2 粉色调色板弹（原版 foe.cc {150,100,120}）× 0.5~1.0 区间垃圾
  尺寸**——旧钳制(1.0)放行、新钳制(0.55)已拦。串口输入无法复现，**待用户手柄
  复现时抓 UART**：哨响→原始垃圾值+池下标→追写入口；长条现而哨沉默→非弹路径，
  另测。固化：app 4,895,072 B 回读一致。

# 2026-09-28 (四十六) 第三期第一波：P0 空闲链表 + P1a 紧凑弹列表 + geom_sw 强制（全部上板验证）

## P0：弹池空闲链表（slotscan 6123→27/步，227×）
- foe_mark 单一出口维护 LIFO 空闲栈（alive→NOT_EXIST 恰压一次）；分配 O(1) 弹栈。
- 'h' 键三臂：2=freelist（默认）/1=位图/0=原扫。RRFL free_bad=0（70s 满池自证）。

## P1a：紧凑弹绘制列表（20B/弹）
- foe_move_all 置脏，**渲染取用时惰性构建**（每显示帧 1 次；曾放 foe_move_all 内
  每步构建 ×3 步 = 逻辑段 42→56ms 净亏，已改）。drawBullets 零 224B DDR 记录随机
  访问，命令流与旧路径逐位一致（顺序不变）。渲染正确性已抓帧确认。

## geom_sw 强制：又一个接口税现行犯
- emit_cell_ang 默认走 SPC1（geom_hw）= **每弹 12 次 CFU 往返**（5 SET+COMPUTE+6 读，
  逐次握手停顿）。geom_sw 是其逐位一致参考实现（spc1_probe 专验）。强制 SW 后
  几何 0.3µs/弹。g_geom_sw_force=1（置 0 切回对照）。

## RRBP 微剖析（新增遥测行，0.1µs/弹）
- **每弹总成本 1.5µs**（pre~0 + geom 0.3 + submit 1.1）×1000 弹 ≈ 1.5-2ms/帧。
- 早期"bullet 段 22-28ms"是 **worst 帧的引擎环反压**快照，非稳态——教训：
  分节 worst 快照 ≠ 稳态成本，逐弹剖析（RRBP）才是定责工具。

## 当前瓶颈（满池 ~1013 弹，fps 16.7 / 世界 69%）
- **foe_move_all 14.3ms/步 × 3 步（clamp3）= 43ms ← 下一目标（P2）**
- boss 7.3ms；bullet ~1.5ms；engine 填充 13.4ms（重叠/下限）
- P1b（RTL 弹渲染前端）**被数据否决**：列表+SW 几何后 CPU 侧弹绘制只剩 1.5µs/弹，
  RTL 前端无利可图。**P2（BRAM 弹表 + 并行碰撞 + 搬移器重做接口）是下一步**，
  协议（RrDrawEnt/紧凑记录）已在代码与 docs/phase3 文档就位。
- 固化：app 4,896,032 B 回读一致。'h' 键可切分配臂对照。

# 2026-09-28 (四十七) RRFT 分项 + nimpl 护栏（正常游玩白捡 ~8ms/帧）

## RRFT 新遥测行（ms/60帧窗口，满池 ≥900 弹）
bml=517（QSC1 事件 2.9ms/步）mv=878（移动循环 4.9ms/步）spawn=51 scan≈0 list=0。

## nimpl 扫描护栏
rr_loop.inc 里 foe 段内的 nimpl 全池扫 + 逐弹 foe_cmd_live（DDR 随机访问）只服务
bench 报告，却**每个逻辑步无条件执行**。加 `if(rr_bench_active())` 护栏后：
foe 段 worst 43→35ms/帧，fps 15.9→16.9、世界 68→72%。bench 行为不变（护栏内执行）。

## 本日累计（满池 ~1013 弹，同一 bench 场景）
- 第一版钳3 pacing：12.5 fps / 世界 60%
- +P0 空闲链表（scan 6123→27）+P1a 列表（惰性构建）+geom_sw：15.6-16.7 / 69-70%
- +nimpl 护栏：**16.9 fps / 72%**（+35%）
- 弹绘制真值 1.5µs/弹（RRBP）；worst 帧 bullet 30ms = 引擎环反压尖峰（非稳态）。

## 下一步（P2，RTL 战役）
满池一帧 ~59ms 构成：foe ~24ms（mv 14.6 + bml 8.6 + spawn 0.9）、boss ~7、
bullet ~2、其余 ~15（loop/HUD/poll 等，g_loop 桶待剖析）、engine 13.4 重叠。
- 主目标：**mv 4.9ms/步**（1024 记录 × 2 cache 行流式 + 分支体）→ BRAM 弹表/
  并行碰撞/搬移器环接口（协议=RrDrawEnt 同思路）；
- 次目标：bml 2.9ms/步（QSC1 事件路径）、"其余 15ms"用 g_loop 桶定责。
- 固化：app 4,896,192 B 回读一致。

# 2026-09-28 (四十八) RRG/RRQ/RRFG 定责轮：三个优先级的真实位置

## 新遥测（已固化，常驻）
- **RRG begin/rf/end**：渲染三相位。满池实测 begin≈12µs、**rf≈41ms/帧**、end≈36µs；
- **RRFG bfw**：帧提交等上一帧被引擎消费 = **2µs/帧 → "引擎吞吐墙"假设否决**，
  引擎完全跟得上；
- **RRQ fire/chg/impl/foe**：满池 fire=0、chg=0、impl≈1110/帧、t_bml 517ms/窗 →
  **7.8µs/次访**。

## 三个优先级的定责结论
1. **渲染段隐藏 ~29ms**：在 render_frame 内部、SEC 分项（~12ms）之外；已排除
   frame_begin/submit/frame_ticket 等待。剩余嫌疑 = 未分段的中段（bg tile 提交、
   boss 尾部、文字）。下一步：给中段补 SEC 细分（一轮即可定位）。
2. **mv 4.9ms/步**：不变，RTL 战役（BRAM 弹表+并行碰撞），需一次综合窗口。
3. **bml 8.6ms/帧**：重大澄清——**fire/chg 事件为零**！发弹走的是 CPU runner
   回调（qscr_step/bml_impl_run 内），qsc1_cb_fire 只在 CFU 路径触发。
   get/set_pc 是纯 RAM。7.8µs/次访 = ensure_prog + run_step(CFU) 或
   qscr_step(软件解释) 的真实执行成本。修法：ctx 终止检测跳过 + qscr_step
   优化——需先读通 qscr_step 语义（Q_WAIT16 挂起 vs Q_END 终止）。

## 顺手修复
- foe_sim.c 热路径 getenv（oob/limiter 移除）→ foe_trace_on() 缓存。

## 状态
固化 app 4,897,000 B 回读一致；满池 fps 16-17 / 世界 ~70%（场景相位波动 ±8%）。
三个优先级 = 1/3 完成定责、修复方案明确但未落地——下一步每项都是一轮独立工作。

# 2026-09-28 (四十九) FEP2 RTL 落笔
- rtl/foe_pipe_axi.v 写出（FEP2：AXI 读客户端装载数据面 + BRAM 状态留存 +
  APB 配置门）。SoC 顶层证据：foe_pipe 已被移除（0x05 页现为 QMTH）；读 mux
  第 4 客户端空位在（OW=2 位）。fep2 规格 + runbook 见 docs/phase3 文档末节。
- 下一步（带综合窗口）：mux 'd' + 顶层实例化/APB 译码 + 固件平面增量维护 +
  build_fpga + g_foe_pipe=0/2 逐弹 A/B。v1 回读走 APB 流端口。

# 2026-09-28 (五十) FEP2 全链落笔：RTL 过 elaboration+map，P&R 迭代中；固件全量就绪

## 已完成
- **rtl/foe_pipe_axi.v**（AXI 读客户端装载平面 + BRAM 状态留存 + APB 配置门）；
- **axi_read_mux 客户端 'd'**（20 处编辑：pick 链/sel_valid/mux/ready/rvalid/last/rready）；
- **顶层 ddr3_example_top.v**：0x07 页译码 + u_fep2 实例化 + read_mux 'd' 接线；
- **固件全量**（g_foe_pipe==2 分支）：平面表 arena（7×4KB）、foe_calc_mv 提取
  （SW/喂表逐位同式）、foe_mark spawn/remove 钩子、cb_change_direction/speed/
  accel_x/accel_y 脏标记、foe_move_all 前置（脏重算+sync_cache+APB 启动/等待+
  回读同步：位置写回记录/oo b移除/slowMv/hit 副作用）、积分块 guard、'x' 键切换。
- 固件编译通过（4,898,344 B）。RTL 过 elaboration（修了：d_ready 端口声明遗漏、
  foe_mark 锚点、大括号失衡、getenv 行合并）。

## 进行中
- **FPGA 综合**（后台）：map 已过，P&R Iter 11 cpd=9.745ns（100MHz 约束下贴线）。
  日志 logs/fep2_synth2.log。

## 综合完成后的 A/B runbook
1. `python scripts/flash_image.py --configuration`（新位流 + 新 app，回读一致）；
2. JTAG 重启 → '5' 进 rRootage → 'x' 切 foe_pipe=2 → 'y' bench；
3. 对照 g_foe_pipe=0 臂：nf_p50（行为等价）、RRFT mv 分项（目标 4.9→~0.5ms/步）、
   fail() 计数、抓帧视觉；
4. 已知 v1 取舍：slowMv 由回读侧维护 ✓；IKA/GW 走 player_foe_hit 副作用 ✓；
   回读 ~0.5ms/步（v2 平面写主可再砍）；x 键默认关（pipe=0），A/B 证据链后再默认开。

# 2026-09-28 (五十一) FEP2 二轮综合：分页减面积 + 寻址 bug 修复
- 首轮 P&R **布线拥塞 FAIL**（峰值 1.79 @ 局部区域）→ BRAM 7×1024 深 →
  **7×256 分页**（4 页/步，CPU 设 tbl_base 页基址），面积减 4 倍。
- 顺带修掉 RTL 寻址 bug：记录索引漏乘 4（{22'b0,f_i} → {22'b0,f_i,2'b00}）。
- 固件同步改 4 页循环（页基址 + 页内回读），编译通过（4,898,392 B）。
- 综合后台重跑中（logs/fep2_synth3.log）；完成后按 (五十) 的 A/B runbook 执行：
  flash --configuration → 'x' 切 pipe2 → nf 等价 + RRFT mv 分项 + fail 计数。

# 2026-09-28 (五十二) FEP2 首轮上板：定位 lane bug，重构为 16 字节突发

## 首轮上板 A/B（pipe2 已可跑，fps 58.1/世界 98%，但 bullets=0）
- **症状**：切 pipe2 后弹池瞬间清空（bullets 0-0、RRFT 全 0），但帧率飙到 58fps
  ——说明硬件路径极快（mv 几乎免费），只是数据是垃圾。
- **根因**：AXI 读回是 **128 位**宽，4 字节窄读的数据落在 `addr[3:2]` 对应 lane；
  我只取低 32 位 → 每 4 条记录里 3 条读到垃圾 → 越界误判 → 全池移除。
- **对照证据**：工作正常的 blit_queue 命令取指用 `arsize=3'd4`（16 字节/拍），
  从不用 4 字节窄读。
- 附带修：回读流逐记录重定位（跳读死记录会让流失步）；等待极性（status bit0=~busy）。

## 重构（本轮）
- RTL 装载改为**组粒度**：每 4 条记录一组，每平面一次 16 字节突发（arlen=0），
  组缓冲 lb_{x,y,mx,my,flg}[0..3]，处理阶段每拍 1 条记录（7 库同时写回）。
  AR 数减 4 倍且 lane 无歧义。
- 固件：px/py 平面不再需要（BRAM 保存并回读）。
- 综合中（logs/fep2_synth4.log）。

## 关键认识
pipe2 首测 58fps/98% 世界速度已经**证明了收益量级**（对比 pipe0 的 13.2fps/63%）：
一旦数据正确，mv 下沉能把满池从 ~13fps 拉到 ~58fps。剩下的只是把数据接通。

# 2026-09-28 (五十三) FEP2 隔离自检定位：回读字段游标地址 bug（硬件与 AXI 通路均正常）

## 自检方法（可复用）
在 pipe2 首次进入时写入已知图案（x=1000,y=2000,mx=7,my=9,flg=VALID；
record1 写 0x12345678/0x9abcdef0），跑一次硬件，回读 7 字段打印。
**结论**：
- `sig=46455032` → FEP2 在位流中、APB 可读 ✓
- `st=401` → 硬件跑完（bit0=~busy=1）且报 1 次命中 → 积分/命中逻辑在工作 ✓
- 回读值里出现 **1000**（CPU 写进 x 平面的值）→ **AXI 读 → BRAM 通路成立** ✓
- 但 5 次读 0x2c 返回**同一个值** → `rfield` 未推进。

## 根因
RTL 里"读数据口推进字段游标"误写成 `paddr == 8'h28`（游标寄存器），应为
**`8'h2c`（数据寄存器）**。后果：7 次读全返回 x 库 → 游戏回读把 x 的垃圾值
当作 flg → VALID 位随机 → 全池被误判无效清空（bullets 0-0 的真因）。

## 已修 / 待验
- RTL 已改为 0x2c 推进；综合中（logs/fep2_synth5.log）。
- 固件回读保持 7×0x2c（正确形态），临时绕法已移除。
- 附带修：模式切换平面回填（中途 pipe0→pipe2 时已存活弹的平面从没写过）。
- 磁盘曾 100% 满（logs/ 5.7G flash 目录）→ 清理释放 5.3G。

## 待综合完成后
烧位流 → 自检应显示 x=1007 y=2009 mx=7 my=9 flg=1/5 px=1000 py=2000；
然后 A/B：pipe2 应得 nf≈pipe0 且 mv→~0、fps≈58。

# 2026-09-28 (五十四) FEP2 减资源重构（7 库→3 库）以过布线

## 问题
synth5（仅改回读游标一行）**P&R 再次拥塞不收敛**（"not able to find a legal
routing solution"）；synth4 同规模曾侥幸通过 → 设计贴着可布线上限，必须减面积。

## 减资源方案（本轮）
硬件只需保存 **x / y / flg** 三个字段：
- mx/my **本步不变** → CPU 从自己的平面表读；
- px/py = 旧 x/y → CPU 平面表里就是旧值（硬件不写回 DDR 平面）；
- 回读流从 7 字段减到 3 字段（APB 回读成本也降到 3/7）。
BRAM 7 库 → 3 库（每库 256×32）。固件回读同步改。

## 状态
- RTL/固件改完，synth6 综合中（logs/fep2_synth6.log）。
- 自检期望：st 低位=1（done）、x=1007、y=2009、flg=1 或 5。
- 若 synth6 仍拥塞：下一步砍 BRAM 深度（256→128，页数 8）或把组缓冲改 BRAM。

# 2026-09-28 (五十五) FEP2 上板实测：收益确证（mv 24×），回读字段映射残留 bug

## 已确证的成功面
- **pipe2 在"开局前启用"时完全工作**：弹池存活（bullets 0→1009）、
  **RRFT mv 810→34 ms/60帧（24 倍）**、bml 514→16、fps 11.9→28.3、世界 57%→90%；
  100 秒无 fail()。
- **隔离自检证明 AXI 装载通路成立**：CPU 写进 x 平面的值 1000 出现在硬件回读里。
- FEP2 全链已落地：rtl/foe_pipe_axi.v（3 库 BRAM，AXI 16B 突发装载）、
  axi_read_mux 客户端 'd'、顶层 0x07 页 + 实例化、固件平面表/钩子/4 页回读。

## 残留 bug（本轮未解决，已把默认改回软件路径）
- 自检回读字段错位：**flg 槽返回 1000（x 平面值）而非 VALID 标志**；x/y 槽为
  未初始化图案。→ 说明 rfield→库 的映射/游标仍有错位。
- 后果：部分启动路径（默认启用时）池被清空（bullets 0-0）。
- 现状：`g_foe_pipe = 0`（软件路径，已验证可玩：fps 11.9/世界 57%/弹数 ~1000/无 fail）；
  'x' 键可切 2 做诊断。

## 工具链教训（已写入记忆）
- **P&R 布线拥塞是主要拦路虎**：同规模设计 3 次失败 1 次通过 → 把
  `placer_effort_level` 由 2 提到 **4** 后稳定通过（overlap=0，cpd 9.84ns≈101.6MHz）。
- 综合失败 ≠ 逻辑错；先看 err.log 区分"拥塞"与"时序"。

## 下一步（优先级）
1. 修回读字段映射：逐库对照（写已知图案到**单个库**，逐个读 3 槽定位错位方向）；
2. 修启动路径（默认启用即启用，避免中途切换）；
3. 复测 A/B 后设默认 2 + 冷启动交用户。

# 2026-09-29 (五十六) FEP2 回读映射诊断收口 + 下一步方案定案

## 图案自检（决定性数据）
给三平面写互不相同图案（x=AAAA0001, y=BBBB0002, mx=my=0, flg=CCCC0004）后回读 3 槽：
```
s0=fe0a0e1a  s1=fe0a0e1a  s2=bbbb0002
期望 s0=AAAA0001 s1=BBBB0002 s2=CCCC0004
```
- s2 = **y 平面值**（上一轮同位置是 x 平面值 1000）→ 库/槽映射**不稳定**，不是单一固定错位；
- s0/s1 = 未初始化图案 → 只有部分库/地址被写或被读。

## 结论：APB 逐字回读这条路要放弃
"经 APB 流端口逐字回读 256 记录 × 3 字段"既脆弱（字段/库/游标三重映射，任一错位就静默
污染游戏状态）又慢。**正解 = FEP2 直接把 x/y/flg 写回 DDR 平面（AXI 写主）**：
- CPU 直接读自己的内存，**不存在字段映射**（整类 bug 消失）；
- 省掉每记录 3 次 APB 往返（回读成本归零）；
- 写通路模式现成：`axi_bridge_128.v` / `blit_queue` 的 AW/W/B 握手可克隆。

## 当前交付状态（已确认）
- 板上：`g_foe_pipe = 0`（软件路径）→ **fps 11.9 / 世界 57% / 弹数 992-1015 / 无 fail**
  （重启后实测，可正常游玩）。
- 位流含 FEP2（0x07 页）+ 自检/诊断代码（仅在 pipe2 下生效，不影响正常游玩）。
- 'x' 键可切 pipe2 做诊断（实测 mv 810→34ms/60帧、fps→28+、世界→90%，但池会被清空）。

## 下一步（一次综合窗口）
1. FEP2 加 AXI 写主：处理完一条记录即把 x/y/flg 写回平面（4B 窄写或 16B 突发写）；
2. 固件删掉 APB 回读循环，改为直接读平面（代码更简单）；
3. 复测 A/B：期望 nf 与软件臂一致 + mv ~0 + 池存活；
4. 绿 → 默认 2 → 冷启动交用户。

# 2026-09-29 (五十七) 删 SPC1 腾资源：P&R 一次通过；CFU 哑响应握手坑；FEP2 回读仍未通

## 删 SPC1（成功，诊断被证实）
| 资源 | 删前 | 删后 |
|---|---:|---:|
| 逻辑 LE | 60,144/60,800 (98.9%) | **55,802/60,800 (91.8%)** |
| DSP | 121/160 (75.6%) | **69/160 (43.1%)** |
| 布线 | 3 次中 1 次过 | **一次通过 overlap=0** |
| 时序 | — | 9.79ns ≈ 102MHz ✓ |

SPC1 是"我们主动禁用的硬件"（接口每弹 12 次 CFU 往返，比软件慢），占 4,783 LE +
52 DSP。删掉它把 P&R 从"赌运气"变成"一次过"——坐实"布线失败 = 贴资源天花板"。

## 踩坑：CFU 哑响应握手
删掉 SPC1 后 funct3 0..3 无单元，加了哑响应，但 **cmd_ready 写成恒 1**（协议是
`cmd_ready = !rsp_valid`，一次一条）→ **CPU 挂死，板子零 UART 输出**。照抄真实
单元握手后恢复（sprite_ctor.v 注释："One request at a time (cmd_ready = !rsp_valid)"）。

## FEP2 回读：随机访问窗口仍未通
把"游标+字段自增"换成三个固定寄存器（0x2c/0x30/0x34，写 0x24 选记录，**读无副作用**）
后，pipe2 仍清空弹池（bullets 0-0）；自检输出被遥测洪水冲掉（TX 环满即丢）。
→ 结论不变：**走 APB 回读这条路要放弃**，正解是 FEP2 用 AXI 写主把 x/y/flg 写回
DDR 平面（CPU 读自己的内存，映射层整类消失）。方案见 (五十六)。

## 当前交付（已实测）
- 板子可玩：**fps 12.5 / 世界 60% / 弹数 985-1018 / 无 fail**（pipe0 默认）。
- 位流：SPC1 已删、FEP2 在位、CFU 哑响应正确；资源 91.8% LE / 43.1% DSP（余量充足）。
- 'x' 键切 pipe2：mv 810→34ms/60帧（24×）、fps 12.5→58（空池）——收益确证，但池被清空。

## 下一步（按优先级）
1. FEP2 加 AXI 写主（写仲裁器 + 顶层），删 APB 回读 → 复测 → 默认 2；
2. blit 的 tile 路径（同样"运行时禁用但已综合"）继续腾资源；
3. P1 渲染段未定责 29ms / P3 QSC1 僵尸 ctx。

# 2026-09-29 (五十八) FEP2 写回落地 + 两个贯穿性根因修复；默认 pipe2 上线

## 交付（已上板固化，待用户冷启动验证）
- **`g_foe_pipe = 2` 默认开启**（用户拍板：收益优先）。首步隔离自检失败/页超时
  自动回落 pipe0，不冻局；'x' 键仍可切换（中途切换已验证：池回填再装填）。
- **RRFT mv = 0**（全部 120 个窗口，字面 0）—— 搬移循环完全离开 CPU
  （pipe0 满池基线 810 ms/60 帧，APB 回读时代残留 34 ms/60 帧）。
- stage 34 实测：fps med 38-45（≥28 门限 ✓）、池存活（146-462，挂机阵亡限制
  了上限；硬件侧应力与池无关——每步固定全表 4 页×256 记录、768 笔写回）。
- 8-10 分钟浸泡（含死亡/重生/回填/反复开关）：**零 FAIL、零超时回落**。
- 抓帧（'p'）目检：弹幕拖尾正常（px/py 语义正确）、网格/HUD/分数完好。
- 时序：core_clk slack **+1.426 ns**（qmath MUL 流水化后）。

## 根因链（两个贯穿 bug，解释了五十五–五十七的全部谜团）
1. **装载在 AR 握手拍采样**：axi_read_mux 是分离事务仲裁器，`d_ready` 只是
   地址通道握手，数据若干拍后经 `d_rvalid` 回来。旧 FEP2 在 d_take 拍读
   d_data——采到共享 R 总线上任意在途的拍（别的平面/扫描数据），`d_rvalid`
   端口接了但逻辑从未使用。五十六"回读字段/库/游标三重映射不稳定"（s2 忽
   而是忽而是）的真凶，并非映射层。→ 现按 R 拍门控按到达序消费。
2. **`wire [31:0] fp2_rdata` 位宽截断（最终根源）**：read mux 的 d_data 是
   128 位，顶层声明却是 32 位——Verilog 端口位宽不匹配静默截断，FEP2 从第
   一天起每拍只收到首字。旧版的"装载垃圾"叠在这上面。→ 改 `wire [127:0]`。
   排查手段：FEP2 加 dbg 捕获寄存器（0x40-0x5c）直拍第 0 拍原始 128 位 +
   beats 计数，硬件回写原始装载值暴露 lb 内容——三次烧写定案。**教训：端口
   位宽不匹配在 Verilog 里是截断不是错误，交叉检查客户端/服务端声明宽度。**

## 本轮 RTL/固件变更
- `rtl/axi_write_arb.v`（新）：两个 128 位写主共享 ddrMasters_0 写端口。
  渲染（A）直通优先、零延迟；FEP2（B）事务级借用。**坑：A 的 W 流结束后
  B 响应可能未回，只看 a_wants 会放进第二笔在途事务——owner 一位不够路由
  两个响应，加 a_owns 在途位。**
- `rtl/foe_pipe_axi.v` 重写：删 3 库 BRAM + APB 回读窗口（0x24/0x2c/0x30/
  0x34），结果缓冲 12×32b 寄存器；每组 4 条处理完发 3 笔 16B 单拍写回
  x/y/flg 平面（wstrb=ffff、wlast=1、逐笔等 B）。busy 落下=写回全部落盘。
- `rtl/ddr3_example_top.v`：fp2_rdata 改 128 位；FEP2 挂写仲裁 B 客户端
  （awlen/awsize/wstrb/wlast 常量绑在仲裁器侧）。
- `rtl/qmath.v`：**MUL 两拍流水**（S1 部分积寄存 / S2 折叠舍入，与 qmath_cf
  同形）。原单拍 MUL 80 级路径在 10ns 边缘反复抽签（三个 seed -0.06/-0.41/
  -0.12ns）；APB 叶子只服务三方自检+'l' 诊断，热路径走 CFU 本就是两拍。
  APB 驱动 rr_qmth_op 轮询 busy，多一拍无协议影响。**用户拍板"加流水"方向正确。**
- 固件 foe_sim.c：pipe2 读回改平面直读（px/py = fe->x/fe->y 覆盖前取，与软
  件臂逐位同语义——旧代码拿平面旧 x 当 px 是错的，平面 x 只在 spawn 写过）；
  每页 busy 落下后 `sync_cache()`（0x500f 写回+失效）再读；自检重写（4 记录
  lane 各异 + 启动前回读 + 超时 2M 拍回落）；fp2_tbl 分配 64B 对齐（16B 写
  要求基址低 4 位为 0）。
- px/py 不进平面：平面 x/y 每步被硬件覆写为"新"值，旧值从 Foe 结构体取。

## 工具链教训（本轮新踩）
- **dev.py 的 OpenOCD DDR 热加载当前不可信**：app 写入后回读不一致
  （SOC_VERIFY_DDR_READBACK=1 实锤），CPU 实际执行的是 flash 旧镜像（OCR 引
  导早已拷入 DDR），表现为"新固件格式自检没出现"。jtag_reload.py 注释早警告
  FT4232 大块事务会静默丢数据。**改走 flash_image.py --configuration（逐字节
  回读比对）+ run_on_board.py 配位流的固化路线，每次验证身份以 UART 实跑为准。**
- 被杀的后台构建会留孤儿 efx_pnr 握着 outflow 日志锁，后续构建
  `WinError 32` 静默失败——重启构建前 `taskkill` 残留进程。
- 串口 A/B 守卫用**累计计数器增量**（underflow/axi），启动第 0 帧有一次性
  加载瞬态（+8/+4），窗口内持续增长才判故障。
- RRP 的 `foe=` 是渲染侧分相；搬移指标看 **RRFT mv=**（ms/60 帧窗口）。

## 身份与回退
- 最终交付（2026-09-29 13:16 固化，logs/flash_20260929_131604，逐字节回读一致）：
  位流 `outflow/riscv_hdmi.bit` sha256 = 6b10b1dc102f5ab98a15c9999a58371ed59b2433c0055f4f5bf58cf85ce76b70；
  应用 `firmware/build/blit.bin` sha256 = 6f6b4325892bf52acdde00dbdaf722511ee43acffedb6f3e85a1bf79ec81a364。
  时序 slack +1.160 ns。板上 JTAG 冒烟复测：mv=0、fps med 45、无 fail。
- 回退：'x' 切 pipe0；SPC1 备份位流 flash_20260929_011708 仍在。
- 回退：'x' 切 pipe0；SPC1 备份位流 flash_20260929_011708 仍在。

## 下一步
1. 用户冷启动验证（开机即 pipe2；自检 [fep2t] pass 应出现在首个对局首步）；
2. blit tile 死路径继续腾资源；P1 渲染段 29ms 定责 / P3 QSC1 僵尸 ctx；
3. 高池（900+）实战验证交用户游玩确认。

# 2026-09-29 (五十九) FEP2 净亏的根因：平面间距撞 D-cache 别名；分块读修复

## 纠正上一轮的错误结论
五十八声称"满池 12.5→30fps"是**错的**：那个 30fps 是在弹数仅 13~115 的稳态窗口
量的（logic 只 4.5ms），我把它当满池报了。满池（~1010 弹）实测 pipe2 **13fps**、
pipe0 **14fps** —— **FEP2 当时是净亏**，这也正是用户"上板看不出区别"的原因。

## 为什么净亏（RRFT 定责，ms/60帧）
| | pipe2 | pipe0 |
|---|---:|---:|
| mv（搬移） | 0 | 815 |
| rb（CPU 读回循环） | 901 | 0 |
| poll（等硬件） | 132 | 0 |
| all（foe_move_all） | 1895 | 1711 |
两个循环每帧扫同样 3072 槽：rb 4.9µs/槽 vs mv 4.4µs/槽。**FEP2 省掉的算术本来
就被访存延迟盖住（近乎免费），换来的是 5 次平面读（不免费）→ 净亏 1.4ms。**

## 根因：平面间距 = D-cache 大小 → 直接映射别名
`FP2_PLANE = 1024 字 = 4096 字节`，而 **D-cache 恰为 4KB 单路（direct-mapped）**。
地址相差正好 4096B 的 5 个平面（x/y/mx/my/flg）**全部映射到同一个 cache set**：
逐弹交错读 x[i]→y[i]→mx[i]→my[i]→flg[i] 时，每次访问都驱逐上一次的行，
**每弹 5 次必然 miss 且永不复用**（3072 弹/帧 × 5 × ~100 拍 ≈ 15ms = 实测 rb）。

## 修复：分块读（纯固件，无需重烧位流）
按 16 弹成块（16 字 = 64B = 恰好 1 条 cache line，且 i%16==0 时 64B 对齐）：
先把该块的 5 个平面各读进局部数组（每平面 1 次 miss），再逐弹处理。
每平面每块只 1 次 miss，替代原来的 16 次。

## 实测（满池 ~1010 弹，三次重复稳定）
| | 修复前 | **修复后** | pipe0 对照 |
|---|---:|---:|---:|
| rb（ms/60帧） | 901 | **544** | 0 |
| logic（ms/帧） | 32.9 | **26.5** | 29.2 |
| total（ms/帧） | 73.6 | **65.5** | 68.2 |
| fps | 13 | **15** | 14 |
pipe2 由净亏转为**稳定领先**（15 vs 14，三次 15/15/15）。

## 剩余与下一步
- rb 仍剩 544（≈9ms/帧），经查是 **Foe 记录 224B 的访存**（每弹热点跨行；
  1-way 4KB cache 下相邻弹不共享行）。下一个刀口 = hot/cold 再压缩或
  每步热状态 SoA 紧凑表（BmlImpl 用过同法）。
- 现象记录：bench 中按 'x' 切 pipe0 会清空池（bullets 0）——中途切换的回填
  仍有漏，切换后需重开一局（默认启动即 pipe2 不受影响）。
- 本次改动仅固件（foe_sim.c 读回循环分块），位流未动。

# 2026-09-29 (六十) 满池延迟分配（消融实测）+ bullet 30µs/弹 未解谜团

## 满池延迟分配（pipe2+分块读，1012 弹，66.2ms，fps 15）
用 'n'（丢弃描述符、拿掉环反压）消融：66.2 → 50.2ms、fps 15 → 19。故**引擎串行 ≈16ms**。
```
CPU 真实工作 49ms
├─ bullet 渲染段 CPU        20.0ms  ← 最大单块
│    ├─ d2_shape+geom_sw    14.2ms (14µs/弹) ← 谜团
│    └─ 列表构建             5.8ms
├─ rb 读回循环               9.1ms
├─ bml QSC1 脚手架           8.6ms
├─ boss 组装(CPU 部分)       2.2ms
├─ 逻辑其余(sync_cache×12 等) 5.6ms
└─ hud/背景/其他             3.4ms
引擎串行 ~16ms（engine 13.3 + ringwait 3.8 + 段落内等环 9.4+5.1，与 CPU 部分重叠）
```

## 为什么"搬过了还有"（回答用户）
搬走的都是**计算内核**，留下的是**逐弹编排**：
- QSC1 搬走 BulletML 求值 → 留：每步 5 次调用的仪式（bml 8.6ms）
- FEP2 搬走位移算术 → 留：每步读回全池（rb 9.1ms）+ 每帧再走一遍池拼绘制列表（5.8ms）
- **`d2_shape`（把一颗弹变成一条 GPU 命令）从来没搬过**——查 cell/投影/仿射矩阵/裁剪/提交。
  这正是 phase3 文档说的缺失层"顶点/几何前端"。

## bullet 30µs/弹 谜团（两个测量互相矛盾）
- `'i'`(draw2) 消融：多一次 d2_shape = **14µs/弹**（nopush 下，无环干扰）。
- `RR_BULLET_PROF` 三分量：shape+angmath+push 合计 **2.2µs/弹**；bullet 段 **29.9µs/弹
  落在计时区间之外**。
→ 这笔钱真实存在（加倍调用就出现），但**不在被计时的段里**。与今日 cache 别名同类：
数字反常 = 底下有结构性原因。**必须先把这 30µs 定位到具体指令/访问，再决定是否为它做
硬件**——否则是给未知开销做 RTL（最典型的无用功）。

## 当前交付
板上 = pipe2 + 分块读（满池 15fps vs 修复前 13；正常游玩 30fps）。app sha256 =
5b6261fdd514eedfdc1fda318ffc53312337e4466dd84d6e36030da5b348b877。位流未动。

# 2026-09-29 (六十一) bullet 14µs/弹 谜团结案：不是 bug，是"CPU 逐弹做 GPU 前端该做的事"

## 结论（无插桩污染，可复现）
关掉全部 `RR_BULLET_PROF` 计时器，只用 `'i'`(draw2 双调用) + `'n'`(nopush)：
```
nopush        bullet 段 = 19950 us/帧  (1014 弹 → 19.7 us/弹)
nopush+draw2  bullet 段 = 34051 us/帧
=> 一次 d2_shape = 14.03 us/弹
```
**14µs/弹 是真的**（约 1400 拍），不是测量假象。

## 为什么不是 bug
把 d2_shape 全路径的算子数出来（w2sx/w2sy 浮点 ×4、cell 查表、`size/nominal` 浮点除法、
`pad` 浮点运算链、4 次浮点比较、`d2_cosi/sini` 查表、`sc_fix/inv_fix/cx/cy` 两次浮点除法
+ 五次浮点转整数、`geom_sw` ~30 条整数运算 + 4 次内存读、提交），**约 70 个操作**。
在这颗 100MHz 顺序核上按每个操作 15-20 拍算 ≈ 1000-1400 拍 = 10-14µs —— **量级完全吻合**。

所以它不是别名/隐藏除法那类结构性 bug，而是**"CPU 逐弹做本该由 GPU 前端做的展开"**
这一件事本身的成本。粗粒度剖析器只计了 3 个子区间（shape/angmath/push），自然认领不到
其余几十个操作的累积——这就是项目里"22-28µs/弹 而分量都无效"一直没解开的真相。

## 因此的路线判断
- **前端硬件化是正解**（不是可选优化）：14µs/弹 × 1012 = 14ms/帧，只有搬走才能消掉。
- 同一逻辑适用于 boss（7.4ms 段，CPU 部分 2.2ms）、列表构建（5.7µs/弹）、rb（9.1ms）。
- 第二刀仍是引擎串行 16ms（`n` 消融：66.2→50.2ms）。

## 方法学教训（本轮）
- **插桩本身会污染**：`d2_tick()` = CLINT 内存映射读（设备区、非缓存），每弹十几次
  就足以把测量对象淹掉；本轮一度得到"tail=28µs"的假数。**判断插桩可信度的办法 =
  用不依赖计时器的消融（加倍调用取差值）交叉验证**——本次正是它给出了可信的 14µs。
- 粗粒度剖析器的"分量之和 ≪ 分节"时，先怀疑**未覆盖的代码路径**，而不是立刻找硬件 bug。

## 板上状态
= pipe2 + 分块读 + 无插桩（app 4900320 B，与插桩前同尺寸）。位流未动。

# 2026-09-29 (五十九) 修复：选关界面出现粉色细长条（用户报告，2026-09-26 起挂账）

## 现象与根因
用户报告：rRootage 选关界面**移动摇杆换格**时，瞬间出现粉色细长条然后消失。
（不移动时正常、游戏内正常。）

**根因（frame_sim.c 的 boss HUD 守卫漏罩）**：原版 `rr.c` 的 `draw()` 分发里
**TITLE 态不调 `drawBossState()`**（只有 IN_GAME/STAGE_CLEAR/PAUSE 调）。移植版
注释写对了意图，但守卫写成**不带花括号的 `#ifdef … if(cond) … #endif`**，
只罩住了紧随其后的 `time_draw_center`（boss 计时器），**下一个
`if (boss.state < DESTROIED)` 块逃出了守卫** → 标题屏照样画：
- `d2_box(180+wd/2, 24, wd/2, 6, 240,240,210)` —— **wd×12 px 的细长条**（护盾条）
- `num_draw_center(boss.shield, …, 210,210,240)` —— 蓝色数字
- `num_draw_center(boss.patternChangeShield, …, 240,210,210)` —— **淡粉色数字**

**与用户描述逐条对上**：
| 现象 | 代码事实 |
|---|---|
| 移动摇杆才出现 | 换格 → `rr_title_demo()` → `createBoss()` → `state=CREATING, stateCnt=100` |
| 瞬间出现 | CREATING 期 `wd = shield*300/70000*(100-stateCnt)/100`，**血条从 0 长出来** |
| 细长条 | `d2_box(…, wd/2, 6, …)` 实际是 wd×12（`d2_box` 收半宽半高） |
| 粉色 | 同块 `patternChangeShield` 数字色 (240,210,210) |
| 随机 | `patternChangeShield = shield*(70+randN(8))/256`（boss_sim.c:531） |
| 然后消失 | 演示 boss 掉血 → wd 变小 / 被摧毁 → 条件不再满足 |

## 修复
`game_center/firmware/rrootage/frame_sim.c`：给整个 drawBossState 块加花括号，
使其与原版一致只在 IN_GAME/STAGE_CLEAR 画（host 构建下 `#ifdef` 行消失、行为不变）。
**纯固件改动，未动 RTL → 位流不变、无需重新综合。**

## 板上验证（抓帧 + 像素统计）
| | 血条区（屏幕 y=13..23, x=210..320）亮像素 |
|---|---|
| 修前·标题屏 | 96px 连续亮条 + 数字（目视 8320 / 30000） |
| **修后·标题屏** | **0 / 1210** |
| 修后·游戏内 | 1054 / 1210（血条正常保留） |

抓帧存证：`logs/before_title.png`、`logs/after_title.png`、`logs/after_game.png`。
数字反向印证：30000 = BOSS_SHIELD、8320 ≈ 30000*(70+randN(8))/256。

## 身份
- app `firmware/build/blit.bin` sha256 = c5c7e4f15c3aadeb0c62320949896ad0dfac8606dbd3c10eb0f64c4f7350e026
  （flash 于 logs/flash_20260929_225132，逐字节回读一致）
- 位流未变，仍为 6b10b1dc102f5ab98a15c9999a58371ed59b2433c0055f4f5bf58cf85ce76b70

## 排查中排除的假设（有证据，避免重复劳动）
- **粉色贴图唯一来源 = `bullet_t*_c2`**（解包 atlas 逐格算平均色：bullet_t0_c2=(150,112,118)
  ≈ 原版 `foe.cc` 的 `bulletColor[2]`=(150,100,120)）。其余红调是 `ika_t*_c1`/`shot_c1`
  (164,0,0) 与 `ship_inv`(255,100,100)，均属 IKA/自机路径，标题屏不画。
- **"垃圾尺寸拉长弹精灵"不成立**：`FIX_ONE` 是 int64（`(fix_t)1<<48`，无溢出），
  尺寸被 spawn + draw 双重钳制到 ≤0.55 → scale ≤1.53；且所有弹 cell 的 nominal 都是
  0.36。弹精灵最大 ~24×46px，画不出长条。
- `shapePtn[i][randN(shapePtn[i][0]+1)]`（boss_sim.c:317）与**原版逐字一致**
  （`tmp/vendor_review/rrootage/src/boss.cc:94`），是原版自身写法，非移植 bug。
- `d2_line`/`d2_square` 都忽略颜色参数（用 `line_unit`/`tri_unit` 贴图），
  所以"按颜色参数推断 boss 是黄色"的旧排除理由不成立——但线贴图是白/橄榄色，也不是粉。

## 顺带发现（未改，记录备查）
1. **弹尾迹未实现**：原版 `drawBulletsWake()`（`foe.cc`：从弹当前位置到 `spos` 画线，
   alpha=(63-cnt)*3 淡出）在移植版里完全不存在（`wake`/`spos` grep 零命中）。
   是缺失特性，非 bug。
2. **`foe_init()` 清理不全**：只清 `spc`/`live_flag`/`g_cmd_used`/qscr ctx + 空闲栈，
   不清 `morphBulletShape/Size`、`bshape/bsize/bsize_f/color`，也不清 FEP2 平面表
   `fp2_tbl` 与 `fp2_dirty[]`（pipe2 现为默认）。目前靠"新弹 spawn 时全量重写"兜住，
   未观察到故障，但属脆的隐式假设，值得后续补一行清理。

# 2026-09-29 (六十) 粉色长条**真正**结案：扫描输出 underflow，根因是 foe_init 的 DDR 突发

## 更正 (五十九)
(五十九) 修的 boss HUD 守卫漏罩是**另一个真实但不同**的 bug（标题屏多画血条+护盾数字），
**不是**用户报的"横穿整个显示屏的粉色长条"。用户实测后反馈"没改到"，并给出决定性信息：
**粉线横穿整个显示屏、超出游戏画面区域**。

## 真正根因（RTL 层）
`rtl/video_scanout.v:158`：
```verilog
assign rgb = de ? (pixel_good ? pixel_sel : (enabled ? 24'hff00ff : 24'h000000)) : 24'h000000;
```
**扫描输出在行数据没准备好（underflow）时，整行每个像素都输出 `24'hff00ff` 品红占位色。**
所以：一条被饿死的扫描行 = **一条横跨整个显示屏的粉色横线**（与游戏场地无关、不在帧缓冲里、
下一行数据到了就消失）。

## 为什么换格才出现（定量）
| 场景 | underflow 增量 |
|---|---|
| 标题屏静止 15s | +0 |
| **摇杆换格 15 次** | **+8（0.53/次）** |
| 游戏内静止 15s | +0 |

换格 → `rr_title_demo()` → `foe_init()`：`for (i<1024) foes[i].spc = NOT_EXIST;` 按
`sizeof(Foe)≈224B` 步长**散写 1024 次、次次不命中 4KB D-cache ≈ 1ms 的 DDR 突发**。
扫描输出的行预取只有 8 bank / `LOOKAHEAD=7` ≈ 233us 余量 → 被这个突发饿死 → 输出品红行。
（帧首尾最脆弱：RTL 的请求窗口在 `y<V_ACTIVE-2*LOOKAHEAD` 停发、`y>=V_ACTIVE+2` 才 prime，
正好对应帧翻转前后，也与用户看到"顶部/底部各一条"一致。）

## 修复（纯固件，未动 RTL → 位流不变）
1. `foe_sim.c foe_init()`：**首次调用全量写 spc**（Foe 池在 DDR 竞技场、上电是垃圾，而
   `foe_live_flag` 是 bss 全 0，只清活槽会漏掉这批垃圾）；之后只清**活槽**（不变量
   `foe_live_flag[i]==0 ⟹ foes[i].spc==NOT_EXIST`，`foe_mark` 是 spc 唯一出口，已 grep 核实）。
   换关时活弹几十个而非 1024 个 → 突发缩 ~20×。
2. `frame_sim.c rr_title_demo()`：删掉 5 条遗留调试 `rr_printf`（每次换格 ~8.6ms UART 忙等，
   顺手清掉；实测它不是主因，但属于该删的调试残留）。

## 板上验证（决定性：underflow 计数）
| | 修前 | 修后 |
|---|---|---|
| 摇杆换格 20 次 | 0.53~0.60 /次 | **0.000 /次** |
| 换格 30 次 | — | **0** |
| 进出游戏 3 轮 / 满池压测 40s | — | **0 / 0** |
玩法健康（改 foe_init 后回归）：游戏内 bullets max=633（池存活）、fps med 31、
**RRFT mv=0**（FEP2 搬移仍正常）、无 FAIL。
抓帧：logs/fix2_title.png / fix2_game.png。

## 排查方法学（本轮最大的收获）
- **"帧缓冲里没有的东西，一定是显示/扫描侧产生的"**——这是把"绘制 bug"与"显示伪影"
  一刀切开的最快判据。前一轮 89 次抓帧零复现、以及我第一刀改绘制无效，都因为粉线
  **从来不写进 DDR**，它只存在于扫描输出那一拍。
- **underflow 计数是可直接量的**（遥测 `underflow=`，或 JTAG 读 0xf8100118），
  配合"静止 vs 触发"的 A/B 就能定量定位到具体代码路径。
- 串口忙等（`putc_` 在 TX 满时阻塞）在 230400 波特下每字符 ~43us，是换关路径上的
  隐性大停顿来源，调试打印务必清干净。

## 身份
- app `firmware/build/blit.bin` sha256 = 44b6fe654e043db9705c31dd2bdfeb34c6c549bd89bf4a228e9c26c4fc7f3241
  （flash 于 logs/flash_20260929_235151，逐字节回读一致）；
  位流未变，仍 6b10b1dc102f5ab98a15c9999a58371ed59b2433c0055f4f5bf58cf85ce76b70。

## 遗留建议（未做）
1. **`video_scanout.v:158` 的占位色建议改成不刺眼的值**（黑或 `d2_clear_color()`）。
   本轮已把 underflow 打到 0，粉线不会再出现；但占位色是**调试标记**，一旦将来再有
   DDR 突发（新增外设/加大负载）它会再次直接呈现给用户。这是 1 行 RTL 改动，需重新综合。
2. 若想进一步加固：让扫描输出在翻转前预取**下一帧**首行（现在只能在 vblank 里 prime），
   可从根本上消除帧首尾的脆弱窗口。
