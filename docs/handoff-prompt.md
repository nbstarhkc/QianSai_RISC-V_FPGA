# 后续维护提示词（2026-09-18）

工程在 `C:\Users\31212\Desktop\riscv_hdmi\riscv_hdmi`，WSL 路径
`/mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi`。先读 `AGENTS.md` 顶部当前结论、
`HANDOFF.md` 顶部和 `docs/performance-audit-20260918.md`，再看相关源码。
用户要求逐一修复错误、回收低收益资源、找到并优化实际瓶颈；大量原有未提交改动必须保留。

## 当前架构与结果

Ti60F225，Sapphire RV32IM 100MHz，OCR64KiB，I/D cache各4KiB；HDMI720p60，
640x360 ARGB8888源画面三缓冲。16槽有序命令环；实际绘图通路：
`blit_dma -> axi_render_target -> axi_bridge_128 -> axi_read_mux -> DDR`。

本轮发现 `axi_render_target` 在DMA禁用tile时仍逐笔等待RLAST/B，阻断了下游读流水线。
顶层设置包装器TILE_BUFFER=0直通，并把桥读写存储改同步RAM后，同固件B@384：
**cpf22.537→19.337ms，44.37→51.72FPS（+16.6%），p05 40.00%→0.01%**。
同新版内 `-` 键开关读流水线，按实际rdp2分组为43.72→51.71FPS（+18.26%）。

FF33209→16203，LUT32351→19060，RAM241→235/256；布局XLR29408/60800（48.37%），
setup+0.460ns/hold+0.026ns，未改CPU时钟、OCR、画质与游戏容量。
PER1同步RAM/APB读取错拍、待进位快照、在途计数回绕、mux AR反压时改地址均已修复。
软件参考 `visual_identity` 快路径误发DMA也已修复，主机新增断言先失败后通过。
诊断开关曾吞掉正常确认键F，已移到 `!`，F/f继续用于菜单和奖励确认。

## 必须纠正的旧结论

- `build_fpga.cmd` 的pgm只生成bit，**不下载FPGA**。旧板能力与工作树不同，旧深度实验缺少版本核验。
  必须另运行 `run_on_board.py`，当前增加 `--expected-revision 0x26091801` 读回核验。
- 不再认定“客户端队列深度完全无效/DDR物理墙/逻辑资源耗尽/仅tile重构有收益”。
  新版流水线开关有明确收益，但尚未独立测2/4槽增量；不要混淆两者。
- 新引擎忙约13.7ms/帧、整帧约19.3ms，旧18.4ms下限已经过时。
  剩余瓶颈需分解CPU生产/排序和共享DDR服务；PER1不覆盖CPU内部DDR，事件不能相加。
- 历史tb_bridge和tb_integration有测试台错误，已修正并在原始/优化RTL上通过。
  不应继续永久忽略它们；`scripts/test_rtl.py`默认包含两项，完整720p仿真较慢，默认每项900秒。

## 当前镜像与验证入口

已实际JTAG配置，APB `0xf810020c` 读回 **0x26091801**。

- bit SHA256 `0735b0dfc381c774310911cc225295f94d7310277b01da00f743971c514e7f95`。
- 最终应用哈希、尺寸及DDR读回记录见本轮审计文档的版本节。
- 同固件硬件A/B用修复软件参考前的4516108B应用，不能把两个固件当同固件实验。
- 所有证据在 `logs/audit_20260918/`，抓图在 `logs/frames/audit20260918_*`。
  最终场景审计、压力及板子状态见审计文档末尾。未写Flash、未提交/推送。

```bash
python3 scripts/test_rtl.py
python3 scripts/test_kit.py
MSYS_NO_PATHCONV=1 cmd.exe /d /c 'scripts\efinity_exec.cmd scripts\build_fpga.cmd'
MSYS_NO_PATHCONV=1 cmd.exe /d /c 'scripts\efinity_exec.cmd python scripts\run_on_board.py --seconds 12 --expected-revision 0x26091801'
MSYS_NO_PATHCONV=1 cmd.exe /d /c 'scripts\efinity_exec.cmd python scripts\dev.py --boot --observe 26 --keys 2:b --log logs/my_B.log'
```

## 操作约定

1. 只改C用dev.py编译/下载/完整读回，不综合；RTL先仿真，再构建、实际下载、读版本。
2. 性能按完整稳态报告和实际开关值分组，抓图与性能采样分开。COM22@230400同一时间一个工具。
3. 跨版本像素比较用capture_frame_jtag.py输出的921600B `.bgra`；`_cmpframe.py --world-only`
   排除HUD帧率字形。P审计是完整32位软件参考，UART图片仅RGB332预览。
4. 新失败先在相同测试台/参数下对照归档原始RTL，不能凭旧失败记录豁免新问题。
5. `.ddr_bss`是NOLOAD，默认开关须启动显式赋值；cache维护和DMA真实B完成语义必须保留。
6. 诊断键不能用逗号（dev.py键序列以逗号分隔），Verilog不能用关键字release作标识符。
7. 不缩敌人/波次/画质伪造FPS，不把固定B的结果外推成动态后期60FPS。
8. 不提交、推送或写Flash，除非用户针对下一步明确要求；更新结论同步AGENTS/README/HANDOFF。
