# 原序精灵流目的驻留缓存：实测与止损

日期：2026-10-25；起点7918448。仅隔离离线RTL实验，未接入正式SoC、未综合、未上板、未烧Flash。

## 结论

实现了不拆分精灵、不重放tile的跨精灵目的缓存，真实完整1000条PERF记录像素一致。最佳已测试版本减少52.57%目的总线字节，但全消费周期增加30.53%。性能门禁未过，不接入默认。不能将字节节省描述为帧率提升。

## 数据来源和适用范围

抽取当前真实elem_step/add/draw、sp_scale_fix/sp_make_words_fx，真实三角表、真实atlas纹理，经实际sprite_batch RTL捕获op4几何。pat1、16px、live1000、暖机600步后的帧；固定Boss初始端点，未恢复实机移动Boss轨迹。当前MAX混合保留，源纹理读经原axi_bridge_w2。

Framebuffer为确定性空间ARGB测试图案，不是游戏背景截图。Direct与cache共用同一个128bit存储slave、同一core/bridge，按原descriptor顺序执行。周期包含配置、全部绘制、最终dirty flush及真实B排空，不含CPU游戏逻辑和显示扫描竞争，不能外推板上FPS。

## 实现

- stream/rtl/perf_destination_cache_w2.v：SLOTS4/8，16×16 FIFO缓存，实际framebuffer绝对地址、stride2560、宽640，高度支持360末tile裁剪。
- 官方efx_bram_sdp同步even/odd数据银行，命中持续每拍2pixel；保w2 pair、tag8、partial byte语义。
- 跨精灵驻留；本地B表示本地写提交，批次fence等真实DDR B。
- SECTOR_LOAD=0保留整tile加载；=1每tile64个128bit sector valid，按需加载。
- COALESCE=0保留单sector请求；=1合并当前请求span内连续无效sector，遇valid立即截断，不能覆盖dirty；写回同row相邻dirty宽字合并burst。
- dirty保持逐byte精确strobes，8槽8192 dirty FF，加512 sector valid位；数据8 RAM10。未综合，不宣称资源/时序可装入当前系统。
- 非法地址、WLAST及DDR错误failclosed，需reset恢复。

## 功能验证

Icarus与ModelSim多seed unit、全framebuffer逐byte oracle、持续pair吞吐、4KiB/row/tile边界、partial/key、dirty eviction/fence、R/B错误排空；漏dirty、提前done、跨valid覆盖dirty负对照均有效。

64条真实序列MAX及额外异色alpha的direct/cache，全232448个32位字（640×360及双guard）一致；逆序alpha负对照产生102个像素差异。

完整1000条MAX捕获20000words，两路执行计数都为1000，原始descriptor未改，无tile重放；完整232448words零差异，65232像素发生真实绘制变化，全部B排空。输入SHA256 ce8ec9a6dd8a312a8d1bd592ee740027c7fc09566affa7ec4415eaae5312a317。

## 公平周期与流量

### 同一帧前64条

| 路径 | 全周期 | 目的读B | 目的写总线B |
|---|---:|---:|---:|
| Direct | 50633 | 80720 | 80720 |
| 整tile缓存 | 154722 | 244736 | 39232 |
| 按需sector | 134273 | 80544 | 39232 |
| sector＋事务合并 | 85749 | 80544 | 39232 |

整tile过取确实放大读流量。sector消除过取，但事务变碎；合并后仍慢69.35%。因此扩大到完整1000仅为检验完整工作集复用，不据64直接否定所有规模。

### 完整1000条

| 指标 | Direct | sector＋合并缓存 |
|---|---:|---:|
| 全周期，含flush | 916489 | 1196323 |
| 核心周期 | 850489 | 1128971 |
| 目的读B | 1553264 | 994672 |
| 目的写总线B | 1553264 | 478816 |
| 目的总线B | 3106528 | 1473488 |
| 源读B | 5888 | 5888 |
| AR总请求 | 15126 | 25689 |
| AW/B | 15113/15113 | 13997/13997 |
| manager busy | 0 | 674557 |
| manager占用DDR端口 | 0 | 498129 |
| 最终flush周期 | 0 | 1348 |

目的字节下降52.57%，但AR事务增加，管理并未充分隐藏；manager非端口占用176428周期。等待计数互相重叠，不能与核心累加。这正是“不把带宽节省等同延迟改善”的反例。

## 有效像素模板预算

真实16/14px贴图约22%包围盒样本有效，说明透明采样存在理论空间。但逐实例精确UV模板几乎每弹唯一，先构建再消费约为原bbox工作1.22倍，千弹offset表约178–233KB；本轮不实现逐帧模板，不将77%透明比例当作77%可得收益。

## 决策与后续边界

本实现不集成、不PnR、不烧板。若再次迭代，必须先用计数证明有具体机制减少请求往返并让miss管理与采样重叠；不能只加槽位、降低写字节或再次承诺翻倍。方向模板近似属于另一种视觉取舍，须明确误差，不能悄然替换精确当前画面。

原payload bedfe6ded8e6de8ad746e315edb5e5a6a4f3ee2fec4ee0d1978e0d59d34b2f4a，位流170de596f65278a3821ef71c1c287976e297bad7a0a393454e14ed0848942d6c，均未修改。未发生本轮板上提帧成果。

## 复跑与证据

- scripts/perf/perf_destination_workset.py
- scripts/perf/test_perf_destination_cache.py
- scripts/perf/perf_destination_chain_probe.py（--sector-load 1 --coalesce 1 --max-only --subset 1000）
- logs/perf_destination_workset.json/.md
- logs/perf_destination_chain.json
- logs/perf_destination_chain_sector64.json
- logs/perf_destination_chain_coalesced64.json
- logs/perf_destination_chain_coalesced1000.json
- logs/perf_destination_sector_model.json

上述日志通常被仓库忽略；文档保留主要结果及局限，原始文件保留本地，不能声称它们已随代码推送。
