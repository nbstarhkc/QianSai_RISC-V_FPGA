# DDR 短读延迟与固定时间步（2026-09-15）

## 问题与范围

已有 PER1 记录指出，固定 384 敌人每绘制帧约 1.7 万次窄侧读请求，读等待约 9 ms；纹理装载约 0.26 ms。重点是逐行目的背景访问的延迟，而非继续扩大纹理缓存。12 槽实验已撤回，正式纹理缓存恢复 8 个小槽加 1 个大槽。

## 逻辑时间

`realtime.c` 累积 CLINT 周期，按 1,666,667 周期一个逻辑步调度。每次绘制前执行 0..8 步；正常帧保留小数余量，输入按键状态持续应用，单字符方向脉冲只消费一次，零步时保留脉冲。内部仍为 60 Hz 定点模拟，没有增大移动距离或跳过碰撞来追赶。

开始、恢复和重新开始时重建时间基准并消费一个即时逻辑步；一次逻辑步进入暂停/升级/宝箱/死亡后，立即停止剩余追赶。菜单 notice 使用固定时间步，游戏 frame 不前进。抓图是主动冻结的诊断，结束后丢弃抓图耗时。

为避免永久追赶，累计时间最多 8 步（约 133 ms），超过时明确计入 `logic_clamps`；极端持续低于约 7.5 FPS 的绘制仍受此上限约束。`logic_ticks` 是每组绘制报告的逻辑调用次数，`sim_ticks` 仍为 CPU 逻辑耗时。

主机回归比较 120/60/30/20/10 FPS 绘制时的同一实际游戏状态，覆盖移动、时间、随机状态和波次；另测余数、超大延迟、整数溢出、暂停、升级和宝箱。完整 ASan/UBSan 回归见 `logs/latency_host_final.log`。

同一旧队列硬件上的 90 秒 N 压力记录 `logs/latency_realtime8_uart.log`：47 个完整报告，11 个相邻 RUN 区间共 24.0833 秒显示时间、24.0333 秒游戏时间，绘制 27.4048 FPS、逻辑 59.8754 Hz，限幅 0、欠载/AXI 0。报告端点可相差几个逻辑步；奖励界面不纳入连续运行区间。分析工具为 `scripts/analyze_realtime.py`，结果 `logs/latency_realtime8_timing.json`。这是重负载短测，不是从开局完整无尽游玩。

最终新硬件与新固件的180秒N组合测试通过，83个完整报告，排除首个过渡报告后82个。28个相邻RUN区间共72.7333秒显示时间、72.7000秒游戏时间：绘制23.0981FPS（区间17.0616～43.9024）、逻辑59.9725Hz。全部报告限幅0、欠载/AXI0；最多334敌人、512掉落、106投射物。对应每绘制帧平均逻辑16.533ms、世界22.949ms、HUD3.740ms，世界含拖尾3.564ms。证据`logs/latency_final_N_retry_uart.log/.json`、`logs/latency_final_N_retry_timing.json`及`logs/latency_final_N_retry_summary.json`。

## DDR 行流水线

复用四组前景/背景行块：采样器不再等待当前行背景读结束；每块独立记录采样完成、背景请求和读取完成。DDR 读携带自己的块号，写引擎按原顺序等待两者完成后才能混色和写入。全透明块不产生背景读/写，二值 alpha 块不读背景。

不跨命令缓存可变背景，因此无需推测 CPU/DMA 一致性或改变混色顺序。AXI 仍通过原宽度桥和扫描优先仲裁；真实 RLAST/B 完成以及错误排空规则保留。发生失败时停止发布和新写入，已拉高但未接受的 AR 保持到握手，再排空读响应。

`0xa0 = BGP1 (0x42475031)` 标识能力。flags[10] 置位暂停采样器等待背景，Z 可在同一硬件/同一固件/固定画面切换，`bg_pipe` 报告当前模式。旧硬件不启用此开关。flags[9] 的四/两行切换继续独立保留。

两/四行、串行对照、共享读争用仿真均通过 50 个黄金帧、48 个填充边界、延迟 B 和读写错误恢复；新增模拟 HDMI 的每拍数据检查。强争用仿真不等价于物理 DDR，吞吐可能随仲裁时机变化，必须以同板 A/B 决定是否采用。

最终 map/interface/pnr/pgm 全 PASS，RAM225/256、LUT26495、FF25204，最小 setup +0.286ns / hold +0.026ns，core_clk setup +2.186ns。100MHz / OCR64KiB 和显示时钟不变。应用4503960B，CRC32=3180441557，hot_end=f9008a28、bss_end=f900c988（余1656B）、ddr_bss_end=00c9b080；镜像哈希见 `logs/latency_images.json`。

同硬件同固件开关（每种场景60秒，开启/关闭/开启，排除过渡报告）：

| 场景 | 关闭 FPS | 开启 FPS | 提升 | 稳定报告数（关闭/开启） |
| --- | ---: | ---: | ---: | ---: |
| B：384敌人 | 33.2717 | 34.6471 | 4.1338% | 10/21 |
| L：256敌人+12雷击 | 37.5000 | 38.7097 | 3.2258% | 12/24 |
| I：256敌人+512宝石 | 32.7571 | 33.6449 | 2.7103% | 10/21 |

B 中世界绘制28.1945→27.0017ms，引擎21.3858→20.6000ms；窄侧读等待9.1098→8.9615ms，读请求仍约17204次/帧。收益来自重叠，不是减少透明效果/采样像素，也不是把短请求合并为长突发。`p0a` 增加是采样器提前做完并等待受占用的行块，不能据单个重叠计数断言整体变差；`p08` 略升，最终总绘制时间降低。各场景独立测量，百分比不相加。

旧硬件同一新固件另测 B 为33.4286FPS（13稳定报告），新硬件默认约34.6471FPS；这是另外的前后硬件比较，和 Z 同板开关口径分开。原始 UART/JSON 为 `logs/latency_[BLI]_uart.*` 及 `logs/latency_old_hw_B.*`。B/L/I 及九技能共12张完整ARGB板图审计全部0差异（`logs/latency_audits.json`、`logs/frames/latency_*.audit.log`）。完整读回哈希与应用一致，见 `logs/latency_readback.json`。

第一次180秒N尝试被Windows串口`ClearCommError`拒绝访问中断，保留`logs/latency_final_N_board.log`和原始UART，不计为完整测试；连接恢复后独立重测180秒通过，最终结论采用retry日志。随后通过cache清理跳板重启现有DDR应用：8自检、14个主菜单报告通过，60FPS、scene0/frame0/rx0、限幅/欠载/AXI0，背景流水线默认开启，COM22已释放。`logs/latency_restored_menu.json`记录最终状态。本轮未写Flash、未提交/推送；掉电仍启动15:23旧版本。


## 剩余瓶颈与后续方向

当前并行化没有减少每帧约1.7万次读请求；B场景世界绘制仍约27.00ms，读等待约8.96ms。继续增加纹理小槽收益有限，正式配置因此保留8槽。各项计数存在重叠，不能将读等待、写等待与采样周期直接相加。

下一项优先评估按屏幕小块合成：一块背景读入片上后，按原绘制顺序处理覆盖该块的精灵，最后一次写回，减少重叠精灵对同一背景的重复访问。16×16 ARGB块本身仅1KiB，但还需命令分桶、纹理切换、跨块裁剪和一致性处理；必须保持原混色顺序，再用完整ARGB审计及同板固定场景对比决定是否采用。此方案尚未实现或测出收益。

逻辑恢复60Hz后，慢绘制帧需要执行多个完整逻辑步，CPU模拟成本随之增加。后期动态N场景的FPS不能与旧版每绘制帧只走一步的N记录直接比较；应同时报告逻辑Hz和绘制FPS，再根据sim/world/HUD耗时决定优化碰撞查询还是绘制提交。

## 复现入口

```sh
python3 scripts/test_kit.py
iverilog -g2012 -s tb_affine_bridge -Ptb_affine_bridge.FAST_FILL=1 \
  -Ptb_affine_bridge.READ_LATENCY=300 -Ptb_affine_bridge.WRITE_LATENCY=1 \
  -Ptb_affine_bridge.SCAN_TRAFFIC=1 -o /tmp/bg_pipeline \
  tests/tb_affine_bridge.sv rtl/blit_dma.v rtl/blit_queue.v \
  rtl/axi_bridge_128.v rtl/axi_read_mux.v rtl/pixel_operator.v
vvp /tmp/bg_pipeline
```

`SERIAL_BG=1` 是相同 RTL 的串行对照，`TWO_ROWS=1` 是两行缓冲模式。最长读延迟测试的每命令轮询上限为200000次，避免将合法的大图长延迟运行误判为死锁；仍保留全局超时。日志 `latency_drain.log` 为最终长延迟/反压/所有权断言回归：2565个扫描突发逐拍正确，108844次跨行并行采样、2776个延迟写回应。

板测在 Efinity 初始化的 Windows 终端执行 `scripts/verify_render_benchmark.py --scene B --toggle Z --seconds 20 --out logs/NAME_uart.log`，B 可换 L/I；脚本顺序控制 COM22，不与其他串口/JTAG工具并行。抓图独立于性能窗口。修改仅 C 时仍走 `scripts/dev.py`。
