# rRootage 硬件浮点与 32 KiB OCR

用户指出 rRootage 卡顿，要求补上硬件浮点单元，并明确将片上 RAM 改为 32 KiB。
此前接入只保留了原支线游戏逻辑，CPU 仍是无 FPU 的 RV32IM，漏掉了原支线的硬件依赖。

## 配置与内存

使用 Efinity 官方 Sapphire IP 生成器重新生成全部 SoC 网表，不手改生成后的 CPU RTL。
`scripts/generate_rr_soc.py` 在隔离目录生成候选；当前候选为
`logs/rr_soc_32_i16_candidate`，生成配置为：

| 项目 | 当前值 |
| --- | --- |
| CPU | RV32IMFD，100 MHz，单/双精度硬件浮点 |
| OCR | 32 KiB，`0xF9000000..0xF9007FFF` |
| 指令缓存 | 16 KiB，4 路，每行 64 B |
| 数据缓存 | 4 KiB，1 路 |
| 启动程序/栈 | `0xF9000000..0xF9000FFF` |
| JTAG 重载跳板 | `0xF9001000`，第二阶段 `0xF9001080` |
| 片上热代码/数据 | `0xF9002000..0xF9004BBB`，实际 11,196 B |
| 应用栈 | `0xF9005000..0xF9007DBF`，11,712 B |
| 状态/异常邮箱 | `0xF9007E00` |

共用 DMA 提交、精灵变换和少量辅助函数仍在 OCR。Kit 模拟、世界遍历执行于 DDR，
12 KiB 敌人状态迁入 `.gcram_bss`，启动时统一清零。没有减少敌人数、弹幕或特效。
栈启动时填入 `0xA5A5A5A5`，用于实际回归后的最高占用检查。

构建按 IP 的 FPU/FPEXT 设置选择 ISA/ABI，当前为
`rv32imfd_zicsr_zifencei / ilp32d`；全部 C 对象和数学库保持同一 ABI。
启动先安装异常处理，再置 `mstatus.FS` 并清 `fcsr`。
启动自检使用不能被常量折叠的输入验证单/双精度加、乘、除，结果为 `ST fpu bad=`。

开启 FPU 后官方 IP 的 OCR 数据通路变为 64 位，初始化文件必须采用八个字节通道，
32 KiB OCR 对应每通道 4,096 项。`build_firmware.py --init` 根据实际生成的网表验证几何，
同步工程根目录、`ip/soc` 和网表目录。三套文件已重组成完整镜像并逐字节验证。

应用格式升级到 ABI 2：旧 ABI 1 应用的片上地址超出 32 KiB，启动程序必须拒绝加载。
JTAG 重载和异常检查工具的邮箱已同步移动。应用与配置 Flash 本轮均未写入。

## 显示缓存

保留八行缓冲和七行预读。行缓存只保存 HDMI 实际输出的 RGB24，且将每行 160 个
数据块分为 128+32 存储，回收原来按 256 个数据块分配的空位。DDR 帧缓冲仍是 ARGB8888，
混合语义、分辨率、透明度计算和预读深度均保持原值。

`logs/rr_fpu_packed_scan` 的 RTL 仿真逐像素检查 10,137,600 个输出像素、10 次翻页，
包含 11 次 200 微秒 DDR 停顿；欠载/AXI 均为零。

## 性能测量

软浮点基线：`logs/rr_soft_profile.uart.log`，NORMAL 第 0 关，持续主键 35 秒。
8 个实际战斗帧率样本为 14..48 FPS，中位 15 FPS。慢帧的 Boss 绘图命令计算约 32 ms，
对应整帧引擎忙碌约 11 ms，证明 CPU 浮点计算是此前的重要瓶颈；两者有重叠，不能相加。

`scripts/profile_rrootage_board.py` 使用同样的关卡、主键和时长，保留完整 UART 与 JSON。
`RRP us/frame` 分别报告背景、Boss、激光、碎片、自机、敌弹、HUD、逻辑、等待和引擎耗时。
帧率汇总只统计 `status=1` 的战斗样本，不把标题演示算成战斗。

新配置同场景 35 秒，23 个战斗样本为 **36..59 FPS，中位 43 FPS**，约为此前中位数的
2.87 倍。Boss 绘图命令计算的重负载样本由约 32 ms 降到约 12..13 ms。
记录为 `logs/rr_fpu32_profile.json` / `.uart.log`。前后还包含 OCR 与指令缓存布局变化，
这是整套配置的实测收益，不是隔离缓存变量的 FPU 单项 A/B；仍不能称全程 60 FPS。

## 最终验证

- 官方 map/interface/pnr/pgm 全部通过，片上 RAM **240/256**；OCR 本体 32 块，
  指令缓存 24 块，八行 RGB 缓存 17 块。100 MHz core setup 余量 **2.510 ns**，
  core hold 余量 **0.026 ns**。
- 新 FPGA 已 JTAG 配置。应用 **4,846,900 B** 完整下载并逐字节读回一致，
  `logs/rr_fpu32_download.log`；`logs/rr_fpu32_selftest.log` 的浮点与图形自检全零。
- `logs/gc_controls_rr_fpu32.json` / `.uart.log`：五款全部 PASS，持续输入、松键、
  暂停/恢复、rRootage 四模式、退出/再次进入均通过，欠载/AXI 全零。
- `tests/test_memory_image.py` 四项通过，包括新 ABI 正常镜像及拒绝旧 64 KiB 布局镜像。
- 本轮 rRootage ASan/UBSan 组合回归通过：160 种关卡/模式，每种 600 帧，
  26,570,775 条实际 DMA 变换。此测试不是人工通关。
- main / Kit 固定 B 场景 14 秒采样，384 敌人稳态为 **58 FPS**（首个填充样本 52 FPS），
  `logs/rr_fpu32_kit384.uart.log`，欠载/AXI 全零。这是固定场景，不代表动态后期全程。
- 五款操作和压力场景后，`scripts/test_ocr_stack_board.py` 检查填充标记，
  栈保留 11,712 B，实际最高使用 **5,368 B**，剩余 **6,344 B**；
  `logs/rr_fpu32_stack.json`。该数字是本轮路径的实际值，不是所有关卡的形式化上界。
- 新配置实际 RGB888 抓图：`logs/frames/rr_fpu32/rrootage.bmp`，Boss、激光、网格和自机
  正常。抓帧前通过 `GC hold` 排空引擎，最终返回大厅并释放 COM22。

应用 SHA-256：`e39a929c60fac3d8329f2196d71a98e0171c77fd8f5b7580ae71949104d637dd`。
FPGA SHA-256：`39460cd71db258a167d86f062dfcac9f8a278432d4df4cfbb2686272de29d88c`。

仍使用 `Play.bat` 控制，大厅按 5 进入 rRootage。本轮未更新应用/配置 Flash，
断电后会回到旧 Flash 中的整套配置；不能仅下载硬浮点应用到旧的无 FPU FPGA 上运行。
