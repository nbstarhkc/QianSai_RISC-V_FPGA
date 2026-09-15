# Ti60 渲染搬运与 SoC 优化实测（2026-09-14）

本轮目标：保留 640×480、全部特效、透明度、旋转和游戏行为，优化 Boss 爆炸时的卡顿，尽力接近 60 FPS。使用真实 Ti60 板、COM11 日志与 JTAG 临时加载。没有写 Flash。

## 可复核结果

固定 stage16 / mode0，240 帧，每渲染帧推进一个逻辑步，不移动、不射击、测试期间无敌；第120帧调用 `destroyBoss()`。这些条件只在 `RR_PERF_REPLAY` 下启用，正式游戏不受影响。计时区间内不打印 UART；记录更新、命令生成、提交等待、命令数和碎片数，结束后统一输出。

下表为爆炸段117个样本：120–239帧中排除120/161/221（前一帧抓取 hash 会排空流水线，干扰下一帧正常重叠）。FPS 是渲染吞吐 `1e6/平均耗时`，不是 HDMI 独立显示帧率，也不是全关卡最低帧率。

| 配置 | 平均帧耗时 | P95 | 吞吐 | 原始日志（logs/perf_20260914/） |
|---|---:|---:|---:|---|
| 修正坐标后，硬件优化关闭 | 37.975 ms | 44.229 ms | 26.33 FPS | board_hw_off.txt |
| 4槽纹理缓存 + 精确空块跳过，32拍 | 31.552 ms | 35.553 ms | 31.69 FPS | board_hw_on.txt |
| 上述 + 128拍突发 | 28.324 ms | 32.232 ms | 35.31 FPS | board_burst128.txt |
| 上述 + 同步BRAM双缓冲 + 仿射预读 | 27.071 ms | 30.433 ms | 36.94 FPS | board_sync_bram.txt |
| 上述 + SoC读仲裁允许两笔未完成事务 | **25.134 ms** | **28.043 ms** | **39.79 FPS** | board_mux2.txt |

最终相对同画面基线：平均帧耗时下降33.8%，吞吐提高51.1%。爆炸前115个样本平均17.940 ms / 55.74 FPS。以上为固定场景各一次完整运行，未提供跨多次运行的置信区间。

上述每次运行均有240行完整样本，逐帧命令数/碎片数相同，且119/160/220帧全帧FNV校验分别为 `3d619b80 / 2f62b6fa / 6d3ca4a1`，`uf=0 err=0`。三帧 hash 不代替所有画面或所有关卡的像素证明，但能排除仅靠零总线错误而漏掉的明显数据错误。机器可读结果见 `logs/perf_20260914/verified_results.json`。

原始坐标RTL存在跨32像素块重新从行起点取样的问题，本轮修正。原始位流的三个hash不同，不能和修正后的画面直接混算性能。单独比较CPU优化前后，在原始位流上hash完全相同，爆炸均值37.267→37.818 ms，CPU命令生成18.084→15.290 ms；说明CPU改动没有改善整帧瓶颈，后续工作转向硬件。

## 当前数据流与并行边界

```mermaid
flowchart LR
  CPU[官方 Sapphire CPU\n游戏逻辑 / 构建第N+1帧命令] --> Ring[DDR双描述符环]
  Ring --> DMA[blit_dma_v2\n顺序执行第N帧]
  DMA --> Cache[4×4KiB纹理缓存\n另有16KiB staging]
  Cache --> Pixel[仿射采样与像素混合流水线]
  Buf[2×128像素背景BRAM] --> Pixel
  Pixel --> Write[AXI写回第K块]
  DMA --> Read[AXI预读第K+1块]
  Read --> Arb[读仲裁 / 2笔未完成\n轮询发地址 / 按序回数据]
  Scan[HDMI扫描输出\n独立行缓冲] --> Arb
  Arb --> SoC[官方Sapphire\n32→128位适配及DDR仲裁]
  SoC --> DDR[DDR3 / 三帧缓冲]
  Write --> SoC
  DDR --> Buf
  DDR --> Scan
```

- CPU构建下一帧时，DMA可继续渲染上一帧；双描述符环各自有完成计数，复用前等待其上一批退休。
- 仿射路径写回当前块时，把下一块背景预读到另一BRAM bank。当前块写响应完成且预读退休后才交换；无下一块、无需背景读取或前提不满足时不发预读。
- SoC外侧的 `axi_read_mux` 地址通道与响应通道独立，最多两笔已接受读事务。一个客户端的数据尚未返回完，也可发另一个客户端的读地址。通过两项owner FIFO在RLAST时切换归属，锁存被背压的AR载荷。
- 顶层把该Sapphire端口ARID固定为0，同ID响应必须保持顺序；此仲裁器不支持跨ID乱序/交错返回。以后拆端口/改ID时必须同时修改响应分发。
- 显示和渲染仍共享DDR，数据拍不会在同一个32位返回端口上同时传输；两笔未完成是隐藏请求等待，不是把带宽翻倍。DMA自身也不是任意多块乱序引擎，透明混合的命令顺序保持不变。
- 正常游戏只present已完成帧，并在提交前确认写目标不等于当前扫描缓冲或待切换缓冲。CPU构建仍与渲染并行，帧缓存所有权保护可能增加等待，避免画未完成帧或复用仍在显示的缓冲。

## 搬运与缓存细节

矩形和仿射目标块支持32/64/128拍，reset32，当前固件设128。目标和矩形源保留4KiB边界拆分；纹理填充仍用最大32拍。目的背景FIFO改为256字的同步读BRAM，两bank各128字，读地址在算子接收当前像素时预取下一像素；用单个写入口仲裁普通读取与预读，确保综合为实际BRAM。

4个4KiB纹理槽标签包含源地址、stride、宽、高。仅源≤1024像素且descriptor `flags[3]`承诺整个批次内不可变时启用；每次start/doorbell清空标签。CPU更新纹理仍要在批次间写回D-cache并fence。较大或动态源沿用原16KiB staging路径，未承诺的源每命令重新加载。当前批内命中7557次、加载21895次，不声称跨帧常驻。

精确裁剪仅跳过确定整段在同一源边界外的非wrap块；宽有符号端点运算防止定点溢出造成误剔除，不近似旋转、不删有效像素。128拍使空块裁剪粒度变粗：跳过像素由32拍时1500万减为288万，但减少突发数量的总体收益更大。

整段240帧，AW事务由7,770,906减为2,605,392；AR由3,961,785减为2,746,124。预读可能读取随后被判空的块，所以AR略高于不预读的128拍版本；仍以总耗时而非单一计数验收。

| APB偏移 | 含义 |
|---|---|
| 0x80 / 0x84 | 累计纹理命中 / 加载 |
| 0x88 | 累计跳过的包围盒像素 |
| 0x8c / 0x90 | 累计AR / AW事务 |
| 0x94 | idle-only功能开关：bit0精确裁剪、bit1纹理缓存、bit2仿射预读；默认7 |
| 0x98 | `0x52525033`（RRP3）能力标识；驱动兼容此前RRP1/RRP2 |
| 0x9c | idle-only块上限：32、64或128；默认32 |

## 时序、资源与验证范围

最终 `board/outflow/riscv_hdmi.timing.rpt`：核心100MHz，setup slack +2.148ns；报告列出的setup/hold全为正，最小hold +0.026ns。资源 `riscv_hdmi.place.rpt`：XLR 35,552/60,800（58.47%），BRAM 210/256（82.03%），DSP 54/160（33.75%）。这些是整SoC资源，不是仅加速器。未实测功耗。

CPU保持官方Sapphire、FPU、32KiB I-cache、16KiB D-cache、4KiB OCR；本轮未重新生成CPU IP，也未提频。当前核心关键路径约7.852ns，不能据此宣称133/150MHz已收敛。HDMI保持25MHz像素时钟、640×480、800×525总时序，实际刷新率约59.52Hz。

`python tools/test_renderer.py`通过三个套件：

1. 像素黄金模型：copy/add/mod、仿射身份/90°/45°/越界/alpha、参数错误、描述符队列；新增257×9目标、非均匀半透明32×32纹理和背景、多bank、多行/页边界逐像素对拍。MOD透明像素的参考模型按原有skip-write语义补齐。
2. DMA流水线：宽块坐标续接、精确裁剪、缓存复用/失效、128拍、AW/W/AR停顿、AW/B数量匹配；断言预读与写回真正重叠。
3. SoC读仲裁：240笔双客户端请求，随机AR/R停顿、数据/响应码/RLAST归属、AR背压稳定、队列深度；覆盖两笔同时未完成及同拍入队/出队。

早期预读实现曾仿真通过但上板hash失败，已保存诊断日志。使用同一应用切换旧/新位流确认问题在硬件版本；改为同步BRAM实现后上板匹配。尚未证明旧实现内部失效的确切机理，不将综合结构变化当成完整根因证明。失败位流不能用于交付或计入收益。

## 构建、复现与恢复

在工程根目录运行（PowerShell）：

```powershell
python tools/test_renderer.py
cmd /d /c board\compile_bit.cmd
python tools/build_game.py --out game --stage 3 --mode 0
python tools/deploy_app.py firmware/build/game.bin --secs 8

python tools/build_game.py --out replay_verify --stage 16 --mode 0 --define RR_PERF_REPLAY
python tools/deploy_app.py firmware/build/replay_verify.bin --secs 22
python tools/analyze_perf.py logs/perf_20260914/board_hw_off.txt logs/perf_20260914/board_mux2.txt --check
```

构建器统一使用rv32imf/ilp32f、O2、`-ffp-contract=off`，记录flags/defines/stage/mode和BIN SHA256到同名JSON；ps1/sh包装入口均委托它。Efinity通过 `board/riscv_hdmi.xml` 编译 **board/rtl/**，不能只改根目录RTL。根目录与board的blit/arbiter源须同步。

`RR_PERF_REPLAY`会结束后停机，验证完必须重新加载正常游戏。`tools/deploy_app.py`默认JTAG+UART加载DDR应用，不写Flash。原始应用/位流/源保存在 `logs/perf_20260914/baseline/snapshot.zip`；本轮正确位流依次保存在 `cache32.bit / burst128.bit / sync_bram128.bit / mux2_128.bit`，最终为mux2_128。基线硬件与新驱动的能力寄存器兼容检查不可删除。

## 后续路线：依据当前证据排序

尚未达到爆炸60FPS（预算约16.7ms），不能承诺全关卡60FPS。优先继续A2/A3/B1/B2/B3/B6方向：

1. 在仿射采样阶段识别整块透明、整块不透明，用alpha语义省略无效DDR读写；当前只做几何空块跳过，仍不能声称已经实现B3。ADD/MOD不能因为源alpha=255就省背景读取；混合方式必须参与判定。
2. 稀疏碎片与满屏wrap背景分别选择块长度，恢复空块裁剪效率，同时保留长突发收益。先做相同画面的板上A/B，不能用删碎片/改包围盒近似替代。
3. 若测得接收背压明显，再扩大返回FIFO或拆出显示端口、扩宽渲染数据接口。官方SoC已经有32→128位适配，不能把同伴桥直接接入后假定吞吐提升；必须测AR等待、R空拍、W停顿及显示欠载。
4. 根据命中分布再评估8小槽+1大槽或跨批缓存协议。目前余46个BRAM，还需给FIFO/调试留量；跨批缓存必须增加显式失效机制。
5. 自定义指令、OCR扩容、CPU算术仅在新瓶颈测量后考虑。当前数据不支持把它们放在搬运并行之前。

## 正常游戏验收与仍存在的卡顿

最终位流 + 正常stage3/mode0应用已通过JTAG/UART加载，文件为 `board/outflow/riscv_hdmi.bit` 与 `firmware/build/game.bin`。正常应用无 `RR_PERF_REPLAY`；板上已恢复可交互游戏，串口已释放，掉电后仍回到旧Flash版本。

`board_normal_controls.txt`连续采集65秒，得到81条完整遥测：逻辑tick从6636到10620，显示扫描计数8944到12744（约59.5Hz），所有完整记录uf=0、logdrop=0，无engine error/STUCK。跨度覆盖至少一次32位100MHz计时器回绕（42.95秒），未见逻辑tick异常跳跃。原先先除频再相减的回绕错误已修正。

串口q使状态从标题0进入游戏1；发送d后自机x从0到46、92、135，发送a后回到88、42；之后经历状态3并返回标题。代码定义的板载交互保持：标题KEY3开始，KEY2/KEY4选关，KEY1切模式；游戏内KEY1/2/3/4为上/左/下/右，自动射击。物理按键和HDMI肉眼观感未由自动化直接验证。

实战窗口读数最高59FPS，重载存在27–28FPS段，不能用固定回放39.79FPS代替这一结果。tick8729出现一次慢帧：更新80.748ms、构建64.575ms、提交等待0.020ms；对应短窗口fps/tps均16，随后状态3附近窗口24FPS，再恢复59FPS。这个慢帧CPU更新/构建时间较长，说明完成本轮搬运优化后仍存在另一个热点；日志不足以把全部根因归给某一个函数。后续应固定这一真实场景，细分Boss状态切换/碎片构建计时，再决定更合适的批量硬件命令或算法搬移，不能仅因总体偏硬件就忽略新证据。

最终应用/位流/RTL/SoC设置/报告SHA256见 `logs/perf_20260914/final_manifest.json`；正常运行统计见同目录 `normal_validation.json`。正式应用恢复后未写Flash。
