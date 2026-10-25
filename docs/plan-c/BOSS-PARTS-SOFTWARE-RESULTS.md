# Boss选择性部件预合成软件实验

日期2026-10-25；基线017d19c。仅软件，使用原170de位流，未RTL/PnR/Flash。

## 结果

候选完成实现、真实像素近似检查、固件构建和板上off/on/reverse。没有收益，已撤回生产源码及生成物，恢复bedfe应用并完整DDR回读。不是因未命中而作废。

PERF第19格（stage18 seed191875）、固定1000弹、16px、pat1，共同stage-step1000..1408报告窗口：

| 路径 | 整帧报告块中位 | FPS |
|---|---:|---:|
| 候选off | 21.2165ms | 47 |
| 候选on | 21.2700ms | 46–47 |
| 恢复bedfe反向 | 21.0730ms | 47 |

本场景Boss与默认PERF第1格不同，不得与此前55–58FPS数字混比。报告块边界略有错位，不是逐帧p99或严格同帧配对。on累计12096 hits=27×448帧，证明候选生效；无FAIL/显示欠载/AXI错误。

## 候选与预算

捕获实际createBoss(seed191875,round4)及moveBoss连续1000步，901完整态帧。未冻结Boss运动。选择27个源尺寸≤64²、仿射形变稳定的翼，原54个三角提交替换27个紧源仿射；其他翼、骨架、光晕、核心、攻击/炮口/碰撞等原路。PERF独立^键默认off，普通BML不启用。

真实atlas预合成源137052B，Z_FIXED压缩1932B，场景初始化一次展开到0x00600000..0x0062175b。没有每帧CPU烘焙。原选中翼bbox中位112082，实际整数回放103901，仅降低7.30%；源全冷潜在字节由原共用三角6400B放大到137KB，未独立量实际cache miss，不能将潜在载量当实测。

## 正确性边界

真实C与生成物bp_draw逐字相同；61连续姿态selected-only黑底栅格比较，RGB MAE均值0.5997/255、最大帧0.6111，约3.55%比较区域像素不同。故意偏移矩阵MAE0.7166被负对照拒绝。不是全场景逐像素一致或用户HDMI视觉验收。

## 身份与恢复

候选4955488B SHA1b38dd2d677e62acbfd46e84289d149db83970d36f4c95fd5175b0fd46f66dd2；SoA --init及app/boot零浮点通过。

候选与恢复均GC hold→关闭UART→不可变镜像JTAG装载→完整DDR回读→resume。恢复生产源码并重建与bedfe逐字一致，原位流170de未变。已回大厅、COM11独立open/close及锁释放。Flash未动，未新验五游戏/冷启动。

## 证据

- tmp/boss_parts_20261025/summary.json：结果、逐块窗口、像素、哈希。
- 同目录off.uart.log/on.uart.log/reverse.uart.log及load.log/restore.log。
- 同目录capture.bin/budget.json：真实连续几何与预算。
- 同目录rejected_source：被拒候选源码和资源。
- scripts/perf/boss_parts_probe.py、build_boss_parts.py、check_boss_parts.py：复跑工具。

仅否定这27翼预合成组织，不证明所有软件画法不可优化。但当前命令减半并未带来有效采样面积大降，不能继续以“命令少了”推断大收益。没有新的提帧成果。
