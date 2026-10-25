# Span实验上板验收：功能通过，性能回归

日期：2026-10-25。

## 最终结论

完成正式命令队列、资源装载、CRC、新旧DDR owner、固件钥匙、综合时序以及真实板上A/B。新路径确实运行，但千弹16px从约56FPS降到40–41FPS，拒绝默认。板上与默认源码均已恢复旧版，Flash全程未写。

隔离原型的8.52%仿真收益没有兑现，不能继续引用为板上提速。当前证据不足以将差异归咎某一个模块，尚未独立量化实板短DDR事务、扫描仲裁、CPU打包和队列交接的贡献。

## 构建与功能证据

- 首次PnR容量检查失败：65501 XLR>60800。定位动态palette双读被复制成7424 FF等逻辑，随后将固定真实16px palette生成为组合case；不更改资源CRC。
- 修正版map/interface/pnr/pgm全部PASS。
- 实际资源：59244/60800 XLR、254/256 RAM、62 DSP。
- 核心100MHz setup +0.542ns、hold +0.026ns；所有报告时钟setup/hold为正。
- 27条VERI-2561仅来自既有DDR控制器，无新隐式网。
- 正式queue op11四实例与op12内联资源加载，1706字CRC检查通过；16/1000实例同近似golden零差，坏CRC/未ready/count0和前后普通fill owner切换通过。

## 实际板测

同一新bit/app，固定1000颗、16px、pat1：

| 状态 | 完整报告块 | 整帧中位 | FPS范围 |
|---|---:|---:|---:|
| 新功能关闭off | 12 | 17.4845ms | 55–58 |
| 新功能开启on | 8 | 24.4140ms | 40–41 |
| 反向关闭off | 12 | 17.5470ms | 56–57 |

SPN1 ready=1，实验实例计数增长718000，证明开关确实作用于被测路径。未发生FAIL、视频欠载或AXI错误。

14px固定1000时实验实例计数前后保持3997163不变，证实旧路径回退；回16px混合后计数增至4587051，退出大厅通过。没有宣称用户接受近似画面，也没有冷启动验收。

资源上传首轮只读到1003字，原因是原completed被op9子命令放大，legacy fence可能在资源仍处取指/队列中时提前返回；仅在实验上传后补fetchbusy/queue真实排空等待，仍须硬件CRC ready，未强开。

## 实验身份与保留位置

实验独立本地分支：`experiment/perf-span-board-20261025`，提交`3a2d38f`。包含正式接入源码、生成器、测试和构建证据。没有推送。

- 新bit SHA256：a75f0f54cb12cc561760b425c01b614e0acabe47e3e1e483d2dc99a6e9d9bf43。
- 最终修复实验app 4959004B，SHA256：d52ea27486eb0177b5a7a794386a18eb4cbe54e5d30de2c462e6259bccdbc7a4。
- 不可变实验文件：tmp/span_fixed_verified_20261025/，其中blit_fence_fixed.bin为最终app。
- 本地板证据：logs/span_fixed_board_20261025/performance_summary.json、acceptance.uart.log、fallback.json、restore_ddr.log、restore_hub.uart.log、handoff.json。
- 分支内构建日志：docs/plan-c/span_fixed_full_resume.log及span_queue*。

## 恢复现场

已安全JTAG恢复旧bit170de596f65278a3821ef71c1c287976e297bad7a0a393454e14ed0848942d6c和旧app bedfe6ded8e6de8ad746e315edb5e5a6a4f3ee2fec4ee0d1978e0d59d34b2f4a。4951124B DDR完整回读一致，8项自检全0，正常大厅，COM11已独立open/close释放。

默认bin/app.flash/reload及outflow bit/hex恢复基线。默认源码切回fonly-base原版，实验接入仅存独立分支。ELF/map/timing工作目录仍可能留实验构建结果；下次审计默认固件前必须重建，不能用候选ELF解释旧bin。Flash从未改动。

## 后续纪律

本实验不能默认交付，也不能因功能/PnR成功宣称性能成功。若继续研究，先用本次实板新旧数据分解仿真与实板差距，并给出有足够收益空间的机制，再决定下一次硬件改造；不继续无依据承诺“史诗级”提升。
