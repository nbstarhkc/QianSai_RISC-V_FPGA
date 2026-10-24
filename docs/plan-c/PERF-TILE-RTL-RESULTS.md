# PERF激进tile RTL原型与决策

整理日期：2026-10-25（主机实测日期）。起点fonly-base/34b34df。

## 结论

实现了真实的有序tile调度RTL和w2片上目的缓存，不再只是紧凑提交前端。像素正确、DDR流量显著下降，但最快32×16原型在本次公平夹具中仍慢41.1%。不接正式queue/顶层，不启动PnR，不下载或烧写这个原型。不把流量下降当成帧率提升。

这是有界64实例、人工重叠夹具结果，未证明1000/2000实例真实PERF分布的效果，也不能宣称tile技术永远无效。

## 新文件

- stream/rtl/perf_tile_scheduler.v：全批原子预检查、bbox metadata、按tile原序裁剪/重放，支持16/32宽、固定16高。
- stream/rtl/perf_tile_target_w2.v：官方同步BRAM目的tile、w2 pair/tag协议、宽字/行burst装入及dirty行写回、真实B完成。
- stream/tb/tb_perf_tile_scheduler.sv、tb_perf_tile_target_w2.sv、tb_perf_tile_chain.sv。
- scripts/perf/test_perf_tile_scheduler.py、test_perf_tile_target.py、perf_tile_chain_probe.py。
- scripts/perf/perf_batch_probe.py、test_perf_batch_baseline.py：修正后的实际四颗op9对照。

模块均隔离，现有SoC源列表、queue和固件未接入新路径。

## 先修正的旧结论

旧perf_batch_probe的hash范围未覆盖实际绘制位置，且缺少两路径全像素比较。其原像素等价结论撤销。新基线覆盖640×360及两侧guard共232448个32位字，要求实际修改像素非零，异色alpha交换层负对照必须失败。当前系统是四颗一包op9，一颗一包仅是控制组，不能用它夸大性能。

## 实现和资源边界

Scheduler默认MAX64：完整20word descriptor共6个RAM10，加bbox metadata2个，共8。1024/2048实例需紧凑记录或DDR backing，不能直接放大完整描述符数组。META限制批次bbox并过滤不相交项；PIPE_REPLAY依赖9字优先读、其余11字与裁剪/输出重叠。固定stride2560、屏幕≤640×360，删除动态除法和动态stride乘法。

Target默认回退路径2个RAM10；LOCAL_PIPE=1使用even/odd双bank共4个RAM10，支持每拍2px与本地R/W并发。MGMT_BURST=1为128bit按行burst、4KiB切分；MGMT_PIPE=1双bank装入/写回流水。32×16利用同样4个RAM10的深度，不额外增加原语。合计12个RAM10是结构实例预算，未综合验证实际整机占用或时序。

不能改变同一像素的精灵顺序；所有B排空后才完成。批次超容量/非法源目标/纹理别名在任何目的写前拒绝。目标本地地址通过隔离路由转换，不抢现有地图DDR窗口。

## 验证

- 可信基线：2seed×2尺寸×16/64实例，共8case，legacy/实际compact/swapped三路24次仿真；全帧及guard比较、异色Alpha顺序负对照通过。原PERF默认MAX不能用于检验交换顺序，因为MAX可交换，另设真正Alpha夹具。
- Scheduler：ModelSim同步EFX RAM，多seed/容量边界/任意ready，预检查失败无目的请求；错UV/乱序负对照通过。16和32宽默认、参考和流水回退均覆盖。
- Target：Icarus随机AR/R/AW/W/B和engine背压；16/32宽各6配置、5seed+确定吞吐+负对照，共84次通过。含pair、tag8、部分字节、奇起点、行/4KiB边界、裁剪、错误排空、管理互斥和完成B顺序。
- 全链：真实capture的op4 descriptor→scheduler→真实blit_dma_w2→target及axi_bridge_w2；同一个128bit共享DDR slave。Direct对照用相同core/bridge/slave直接执行相同捕获descriptor。逐像素比较完整画面及guard，UV+1负对照检出差异；Alpha夹具交换层检出4324处差异。

Direct公平对照不含sprite_batch/CPU生产成本；双方core/APB使用相同TB驱动，仿真不是板上FPS。最后优化版只测size16/n64/seed1/MAX，尚非完整多种真实分布验收。

## 公平结果：16px、64实例、seed1、MAX

| 版本 | 全链周期 | 核心周期 | 背景DDR字节 | 纹理DDR字节 | 写DDR总线字节 |
|---|---:|---:|---:|---:|---:|
| Direct同桥同slave | 62051 | 57827 | 117760 | 4096 | 117760 |
| 16×16初始串行tile | 201987 | 112620 | 30720 | 4096 | 24896 |
| 16×16本地双像素流水 | 132173 | 42839 | 30720 | 4096 | 24896 |
| 16×16重放/管理流水 | 103727 | 42868 | 30720 | 4096 | 24896 |
| 32×16重放/管理流水 | 87576 | 36602 | 36864 | 4096 | 30336 |

Direct总239616B，16tile59712B（下降75.08%），32tile71296B（下降70.25%）。32tile仍为Direct的1.411倍时间。各版本正常路径全232448字零差异、guard不变；这不代表随机游戏世界全部像素都已验证。

32tile细分：18tiles/flush、224个裁剪descriptor；核心36602、调度控制28344、装入9229、写回11797。原64个精灵因跨tile变成224次核心调用，重复配置、裁剪、装入写回仍是主因。纹理读取相同，不是源贴图没缓存。

## 决策与下一架构门槛

不再继续放大tile。32×32会提高像素空洞和RAM压力；当前目标已经证明减少DDR字节，未证明降低关键路径时间。

若继续追求大提升，下一项必须先证明可消除逐tile子矩形的通用20word配置和核心启动，采用更直接的tile内采样/合成入口，或在有真实分布收益证据时做目的缓存驻留。不能把现有scheduler再抠几个cycle当成史诗级方案，也不能把CPU逐元素等待搬进RTL。

正式接入与上板的门槛仍是：同条件完整消费周期下降、资源/时序通过、普通路径不变、真实场景与边缘错误验证通过。未过门槛不进行整机综合和Flash覆盖。

## 现场

旧应用与位流未改：payload SHA bedfe6ded8e6de8ad746e315edb5e5a6a4f3ee2fec4ee0d1978e0d59d34b2f4a；bit SHA170de596f65278a3821ef71c1c287976e297bad7a0a393454e14ed0848942d6c。保存不可变副本tmp/perf_tile_baseline_20261024/identity.json。

已对原板版本运行固定千弹基线（logs/perf_tile_preboard_20261024.uart.log），回大厅关闭串口。没有装载新RTL、没有PnR、没有写Flash、没有推送。

主要证据：logs/perf_tile_baseline.json、perf_tile_fair_alpha.json、perf_tile_fair_max.json、perf_tile_pipe_fair_max.json、perf_tile_optimized_fair_max.json、perf_tile_wide_fair_max.json。
