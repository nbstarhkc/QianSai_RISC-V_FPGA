# 当前交接：宝石缓存与紧凑命令队列

更新：2026-09-15。用户要求查看所有文件分析瓶颈后逐项优化。本轮完成两项并通过主机、RTL和上板验证，JTAG/DDR运行新版本，Flash未改，未提交/推送。旧环绕/拖尾/雷击/四行扫描实现与固化记录在 `docs/history/handoff-before-perf-steps-20260915.md`，游戏规则和画面效果保留。

## 逐项优化完成（2026-09-15）

XP 宝石改用现有纹理缓存和二值 alpha 免背景读，直接生成整数平移矩阵；I 固定 256 敌人＋512 宝石，K 切换缓存，默认开启。最终硬件同帧开关 27.6923→34.2857 FPS（+23.8095%）；1248 个实际渲染器全帧主机对比和板图审计通过。

16 项命令队列改为 512×32 位同步 RAM，快照 20 字后逐字写入，连续提交遵守 APB PREADY，顶层已接通；完成仍等待全部命令和真实 DDR B。队列 RAM32→2，整板 RAM255→225 / 256，LUT25867、FF25167、DSP23；map/interface/pnr/pgm 全 PASS，最小 setup +0.292ns / hold +0.026ns，core_clk setup +2.292ns。B/L/I 三种同固件新旧硬件 FPS 变化均不到 0.05%。

新硬件 20 次场景切换（45 报告）和 180 秒 N 压力测试通过，完整 B/L/I 板图审计为零，欠载/AXI 为零。N 有72条连续战斗报告，30.4333 FPS（26.2774～46.7532）、最多278敌人/512掉落；世界22.381ms、逻辑6.524ms、HUD3.881ms，动态负载不能与旧 N 算严格 A/B，仍非全程60FPS。

应用 4,503,272 B、CRC32=3198529626，hot_end=f9008988、bss_end=f900c8e0、ddr_bss_end=00c9adc0，热点/状态余1824B，OCR仍64KiB。当前 JTAG/DDR 运行两项优化后的版本，已恢复正常主菜单60FPS、COM22释放；**本轮未写 Flash，掉电后仍启动15:23旧版本**。未提交/推送。分步证据 `docs/performance-steps.md`、`logs/perf_step2_result.json`；镜像哈希 `logs/perf_step2_images.json`，可回退验证包 `logs/perf_step2_verified.tar.gz`。

## 验证与复现

- 完整主机 ASan/UBSan：`logs/perf_step1_final_host.log`，包括1248次直接调用真实渲染器的宝石参考对比；镜像边界3测试：`logs/perf_step2_memory.log`。
- 队列旧操作/依赖/快照/回绕/故障、40次快速提交（561个APB等待周期）、20个打包位置复位/恢复：`logs/perf_step2_queue_port.log`。
- 四/两组行缓冲各50个affine黄金帧、48直接填充边界、2776延迟B和错误排空恢复：`logs/perf_step2_affine_port.log`、`logs/perf_step2_affine_port_two.log`。旧独立tb_mux不在本轮，不称全部历史TB通过。
- 完整FPGA流程 `logs/perf_step2_flow.log`；归档map/层级资源/时序 `logs/perf_step2_riscv_hdmi.*`。第一次条件读口被综合为逻辑存储的失败记录 `logs/perf_step2_first_*` 保留，最终使用明确单个同步读口映射2个RAM。
- 硬件启动50组报告：`logs/perf_step2_hardware_boot.log`；DDR完整读回、8项自检及下载各阶段视频计数为零：`logs/perf_step2_load.log`、`logs/perf_step2_dev_boot.log`、`logs/perf_step2_dev_load.log`、`logs/perf_step2_readback.json`。读取镜像SHA与应用完全一致。
- 严格同应用新旧硬件 B/L/I 默认模式分别32.6960→32.6975、37.1308→37.1134、34.2702→34.2857 FPS，变化均小于0.05%。`logs/perf_step2_before_*`、`logs/perf_step2_after_*`；原宝石开关基准在`logs/perf_step1_direct_gems_uart.*`，详细方法见`docs/performance-steps.md`。
- B/L/I 全32位板图审计均0：`logs/frames/perf_step2_*.audit.log`；BMP为RGB332串口预览，非显示器实拍。抓图独立于性能测量。
- 20次切换：`logs/perf_step2_transitions_uart.log`；180秒N：`logs/perf_step2_late_uart.log`；最终主菜单：`logs/perf_step2_menu_uart.log`。总流程 `logs/perf_step2_board.log` 的 STEP2_BOARD_PASS 已确认。

## 维护与下一处瓶颈

只改C/翻译/素材仍使用 `scripts/dev.py`，不综合；只有RTL/IP/时钟/配置启动器变化才运行 `scripts/build_fpga.cmd`。COM22/230400独占，当前已释放，用户可直接使用Play.bat。I为宝石、L雷击、B384敌人、N后期诊断；K宝石缓存、E雷击切片、Y四/两组行块，R退出诊断。

快照提交后，配置可继续更新，后续提交需等待PREADY；占用计数含尚在打包的命令。禁止恢复顶层硬接PREADY=1。OCR仍65536B，保留链接ASSERT与现有mailbox/stack地址。

半透明阴影/拖尾的目的背景短读和重复写回、世界提交、逻辑与HUD仍有成本。第一项后N记录每帧约1.4万外部DMA读请求、读等待7.52ms；普通纹理缓存不能直接消除目的背景读取。释放的30块RAM可支持后续目的块缓存方案，但本轮尚未实现，不宣称已绕过DDR或全程60FPS。

起点回退包 `logs/perf_step1_before.tar.gz`，第一项已验证包 `logs/perf_step1_verified.tar.gz`，两项最终包 `logs/perf_step2_verified.tar.gz`。本轮没有写Flash配置/应用分区；末尾存档区未进行烧写操作。JTAG恢复并读取Flash启动已测，物理断电冷启动与显示器动态观感未测。
