# 2026-09-18 正确性、资源与瓶颈审计

本记录覆盖当前工作树的修复与实际 JTAG 上板验证。旧文档中的“加深队列完全无效”、
“DDR 物理墙已确认”和“逻辑资源耗尽”不再作为当前结论。

## 真正阻塞的位置

实际通路是 `blit_dma -> axi_render_target -> axi_bridge_128 -> axi_read_mux -> DDR`。
此前交接图漏掉了 `axi_render_target`。虽然 DMA 已设置 `TILE_BUFFER=0`，包装器仍保留
tile RAM，并用 `r_busy` 等 RLAST、`w_busy` 等 B 后才接下一笔事务；下游四深队列因此无法发挥作用。

给包装器增加默认兼容的 `TILE_BUFFER` 参数，在当前顶层设置为 0，普通 DDR 请求直接连到宽度桥。
tile 功能的默认实例仍保留原行为。`tb_target_pipeline` 检查四个读请求在首笔数据返回前被接受；
同一测试设置 `TILE_BUFFER=1` 可复现第二笔请求阻塞。

另一个验证漏洞是把 Efinity flow 的 `pgm PASS` 当成“已下载到板子”。该阶段只生成 bitstream。
本轮改动前的硬件能力读回仍含 `TIL1`，与当时工作树的禁用配置不符，旧队列深度 A/B 缺少
实际运行版本的证据。现在构建脚本明确提示“未下载”，上板脚本记录 bit SHA256，且支持
`--expected-revision 0x26091801`，实际 JTAG 配置后读回 APB `0xf810020c` 核验。

## 同板测量

同一份 4,516,108 B 固件、冻结 B 场景、384 敌人；所有模式以 UART 报告为准。

| 指标 | 旧板上硬件 | 本轮硬件 |
| --- | ---: | ---: |
| cpf | 22.537 ms | 19.337 ms |
| 100 MHz / cpf | 44.37 FPS | 51.72 FPS |
| wsort | 1.532 ms | 1.531 ms |
| wshad | 7.057 ms | 6.863 ms |
| wbody | 11.499 ms | 8.577 ms |
| p00 engine_busy | 83.20% | 71.04% |
| p05 narrow_ar_wait | 40.00% | 0.01% |
| p15 shared_read_gap | 34.59% | 37.90% |

帧率提升约 **16.6%**，帧时间降低约 **14.2%**。日志：
`logs/audit_20260918/baseline/uart.log`、`optimized_uart.log`，解析见两个 `profile.json`。
旧计数器实现及在途计数宽度也有缺陷，因此跨版本百分比用于辅助定位，独立帧计时和新版内部开关
实验是收益依据。事件互相重叠，不能相加；p15 分母随帧变短，百分比增大不等于绝对等待变长。

新版硬件上 `-` 键切读流水线，按实际 `rdp2` 分组并剔除过渡报告：

| 模式 | 稳态报告 | 按扫描帧数计算的 FPS | cpf |
| --- | ---: | ---: | ---: |
| 关闭 | 18 | 43.7247 | 22.878 ms |
| 开启 | 21 | 51.7100 | 19.336 ms |

提升 **18.26%**；`read_pipeline_ab.log/.json`。该结果推翻“客户端排队深度一律无效”的结论，
但它比较的是流水线开关，不是对 2/4 槽逐级独立测量，不能据此宣称深度越大越好。

最终确认键修复版另用 `/` 键开关写流水线，读流水线保持开启：关闭13个稳态报告为
**47.4645FPS / cpf21.065ms**，开启29个报告为 **52.4360FPS / cpf19.070ms**，
提升 **10.47%**。`write_pipeline_ab.log/.json`；该试验与读开关/跨硬件收益不能相加。
结束恢复rdp2=1、wrp2=1。最终固件B再次全帧审计零差异，`audit20260918_B_final.audit.log`。

## 资源优化

| 综合资源 | 修改前工作树报告 | 最终报告 |
| --- | ---: | ---: |
| FF | 33,209 | 16,203 |
| LUT4 | 32,351 | 19,060 |
| RAM | 241 / 256 | 235 / 256 |

最终布局 XLR **29,408 / 60,800（48.37%）**，DSP 23。OCR 64 KiB、CPU 100 MHz、
I/D cache 各 4 KiB、HDMI 720p60 与源画面色深不变。资源对比来自综合报告，不应与旧板上的
未知具体综合版本混为一个独立实验。

- 去掉禁用 tile 包装器释放 20 块 RAM，同时移除其控制逻辑。
- 宽度桥 65 x 144 bit 写突发存储去掉无意义的数据清零，用单端口同步写推断 RAM。
  数据必定在读取前被完整写入，复位仍清控制状态。
- 读侧 FIFO 改为同步 RAM 读取，最后一个窄 lane 握手时预取下一宽字，保持连续输出。
- PER1 高位计数存储使用厂商可识别的同步 RAM 读写形式；最终桥使用 15 RAM、PER1 使用 2 RAM。

最终 `map/interface/pnr/pgm` 全 PASS，最小 setup **+0.460 ns**、hold **+0.026 ns**，
core_clk setup **+2.029 ns**。证据是本目录日志中的 `fpga_final_build.log`、
`riscv_hdmi.map.rpt`、`riscv_hdmi.place.rpt`、`riscv_hdmi.timing.rpt`。

## 正确性修复

1. `perf_monitor` 原 APB 读取早于同步 RAM 数据，测试可读到 `0x0003` 而应为 `0x1003`。
   重做 RAM 取数状态，低位与待处理进位同拍取快照，补偿尚未落 RAM 的 carry，支持立即停止后读取。
2. 顶层共享读在途计数从 2 bit 增至 3 bit；四笔在途不能回绕成 0，否则 p15 漏计。
3. `axi_read_mux` 在 ARVALID 被反压时不得因扫描优先级升级而改 ARADDR。
   锁定已选请求，优先级只用于选择下一笔事务。
4. `blit_queue` 中 4 bit 常量 16 被截成 0，改为 5 bit。
5. 完整板图审计发现 `visual_identity` 快路径忽略软件模式，纯 CPU 参考仍提交 DMA，
   产生缓存一致性问题。软件模式及无 affine 硬件时走 `visual_sprite` 的参考路径。
   修复前主机新增断言复现失败，修复后 ASan/UBSan 全过；硬件绘图数学未改。
6. 抓帧脚本遇到像素审计差异、缺失审计或不完整帧时返回失败，保留图片与诊断日志。
   帧比较脚本拒绝 BMP/截断数据，差异返回非零；UART 分析只采用完整报告块。
7. `game.c` 的诊断分支吞掉正常 `F/f` 确认键，菜单无法进入、升级/宝箱无法领取。
   将 identity 诊断键移到 `!`。新增测试直接执行真实 UART 分发器，修复前主菜单确认断言失败；
   修复后菜单、选关、暂停/恢复、奖励和诊断开关检查及整套 ASan/UBSan 通过。

## 验证与证据

- 原始修改前工作树完整归档 `logs/audit_20260918/baseline/current.tar.gz`，保留用户原有改动。
- 原15项 RTL 闸门全 PASS：`final_rtl/results.json`。另有长延迟/扫描竞争、mux 深度 1/2/4、
  计数器并发进位/运行中读取测试。失败归因都与原始 RTL 对照。
- 修复测试台自身的错误：桥读驱动跳拍；mux 驱动在上升沿撤销请求；affine 测试把扫描请求误记为
  DMA 提前发行，且只检查两槽；集成测试尺寸、地址、DDR 模型、混合参考和呈现协议过时。
  `tb_bridge` 修复后在原始和优化 RTL 均 PASS。集成重测 `integration_fixed/results.json` 与
  `baseline/integration_fixed/results.json` 都 PASS，各检查921600个720p输出像素且无欠载。
  默认回归已加入修复的桥和集成测试，共17项。
- 原始 BGRA 跨新旧硬件对比：世界区域 y>=44 的 202,240 像素零差异，HUD 44 像素差异均为 FPS 字形。
  输入 `baseline/frame.bgra` 和 `optimized_frame.bgra` 各 921,600 B。
- 最新主机测试 `host_input_fixed2.log` 全过；软件参考与按键失败复现分别在
  `host_reference_before.log`、`host_input_before.log`。
- B/L/I和九技能共12张完整32位软件/硬件审计均零差异：`logs/frames/audit20260918_B_fixed.audit.log`、
  `audit20260918_L.audit.log`、`audit20260918_I.audit.log`、`audit20260918_0*.audit.log`。
  这批使用软件参考已修复、确认键尚未重编的应用。后续确认键变更仅输入分发，不改绘图代码。
- 最终确认键上板验证 `input_board_uart.log` / `input_board_result.json`：28条报告，
  scene顺序0→1→2→4→7→4，idf始终1，欠载/AXI0，菜单选择/选关/战斗/暂停/恢复通过。
- 180秒N结果见末尾；最终B复核 `logs/frames/audit20260918_B_final.audit.log` 全帧零差异。

## 剩余瓶颈与边界

新版引擎每帧约 13.7 ms，整帧约 19.3 ms，已有约 5.6 ms 时间引擎未忙。
剩下的关键路径需要同时看 CPU 命令生产/排序和共享 DDR 服务，不能沿用旧的“引擎固定 18.4 ms”下限。
排序约 1.53 ms，阴影阶段约 6.86 ms，主体阶段约 8.58 ms；这些阶段包括队列等待，并非纯 CPU 耗时。
PER1 不包含 CPU 内部 DDR 请求，所以不能用外部流量计数直接宣称达到 DDR 物理带宽上限。

最终180秒N压力提供了另一种负载下的分解：连续战斗时逻辑13.30ms/绘制帧、世界17.20ms、
HUD4.16ms。低绘制帧率下每帧推进多个固定逻辑步，逻辑实际仍59.99Hz；动态后期还需要优化
CPU游戏逻辑与渲染，不能只盯DMA，更不能用旧“一绘制帧一步逻辑”的记录作严格A/B。

本轮先修复已被实测证实的串行化瓶颈，并回收大块逻辑资源；没有以减少敌人、画质或改时钟换 FPS。
当前仍未达到固定 384 敌人全程 60 FPS，更不能外推到动态后期负载。Flash 没有更新，未提交或推送。

## 版本与复现

实际 JTAG 上板版本 **0x26091801**，`program.log` 与 `logs/board_20260918_131324/` 可查。

- bit SHA256: `0735b0dfc381c774310911cc225295f94d7310277b01da00f743971c514e7f95`
- 同固件硬件 A/B 用应用 SHA256: `33161e7747c4363492592b48836963014e02b70afbc6ed47ba6d7b4da27cfd00`
- 12张像素审计用软件参考修复版应用4,516,156 B，SHA256: `92f69df7468b7c69dfc768f5e901764dae9f83e258ff5da73f7cd21c194b9797`
- 最终确认键修复版应用 **4,516,188 B**，CRC32 **836766132**，SHA256:
  `6872515248f6d3234aec32c37ed62b3a555ac110d588c6e0a02599693a42d672`。
  已完整DDR下载/读回；hot_end=f90093e0、bss_end=f900cc58、ddr_bss_end=00cfd4c0，OCR热点/状态余936B。

```bash
python3 scripts/test_rtl.py
python3 scripts/test_rtl.py --timeout 900 tb_integration
python3 scripts/test_kit.py
python3 scripts/verify_render_benchmark.py --analyze-only --scene B --toggle=- --out logs/audit_20260918/read_pipeline_ab.log
```

Windows Efinity 环境通过 `scripts/efinity_exec.cmd` 初始化，WSL 调用：

```bash
MSYS_NO_PATHCONV=1 cmd.exe /d /c 'scripts\efinity_exec.cmd scripts\build_fpga.cmd'
MSYS_NO_PATHCONV=1 cmd.exe /d /c 'scripts\efinity_exec.cmd python scripts\run_on_board.py --seconds 12 --expected-revision 0x26091801'
MSYS_NO_PATHCONV=1 cmd.exe /d /c 'scripts\efinity_exec.cmd python scripts\dev.py --boot --observe 26 --keys 2:b --log logs/my_B.log'
```

仅 C 变更只执行最后一条。抓图和性能采样分开，COM22/JTAG 同时只运行一个板上工具。

## 最终压力验证

最终应用运行N后期诊断180秒，全程不抓图；原始日志 `stress_N_uart.log`，运行摘要同名JSON，
分解 `stress_N_profile.json`、逻辑频率 `stress_N_realtime.json`。

- 110个完整报告，丢弃1个初始过渡后109个；取37个相邻RUN端点，累计77.10秒连续战斗观察。
- 连续战斗绘制 **28.7938FPS**，区间22.36～54.55；逻辑 **59.987Hz**，限幅0。
- 欠载/AXI错误全0，最多310敌人、512掉落，最长取行34.11us。
- 平均逻辑13.298ms、世界17.196ms、HUD4.160ms、拖尾2.936ms（包含于世界，不能重复相加）。
- 其余时间含奖励界面与过渡，不把它们当连续战斗，也不把菜单60FPS混入后期平均。

## 最终收尾

最终应用重新完整下载并读回一致，恢复正常主菜单；`final_menu_console.log`、
`final_menu_uart.log`记录10个完整报告，均60FPS，scene=0、game_frame=0、rx=0，
欠载/AXI/丢帧全0，rdp2=1、wrp2=1、tile=0。板上测试工具已退出，COM22释放。
未写Flash、未提交或推送，掉电仍运行旧Flash版本。

`logs/audit_20260918/verify_results.py`已核验保留的17项RTL结果、13次像素审计
（12场景加最终B复测）、跨硬件世界区逐字节相等、主机/输入回归、压力数据、
bit/app哈希、完整DDR读回和主菜单报告。汇总为同目录`verified_result.json`。
历史失败日志保留用于复现，不应把失败修复前的`B.audit.log`或180秒超时记录当成最终结果。
