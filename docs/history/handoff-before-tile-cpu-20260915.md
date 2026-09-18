# 当前交接：DDR 行流水线与逻辑时间解耦

更新：2026-09-15。用户要求逐项优化DDR访问效率，并解除逻辑速度与绘制帧率绑定。源码和JTAG/DDR已更新；本轮未写Flash、未提交/推送。此前宝石缓存/紧凑队列记录已存 `docs/history/handoff-before-latency-realtime-20260915.md`。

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
