# PERF预旋转模板与有效span直绘原型

日期2026-10-25；起点220c96c。用户允许内部改变及有限视觉近似、保持当前效果接近。本轮隔离实现，不修改正式SoC/固件，不下载或烧Flash。

## 裁决

单相位32方向、当前尺寸驻留的小模板，加双像素混合流水和下一run预取，首次在真实1000条PERF记录的同存储模型仿真中少用8.52%周期。不是板上FPS，不是史诗级倍增，也未通过连续观感和整机资源验收，不能直接作为默认交付。

## 从根本减少的工作

预先制作方向外观，运行时只产生有效像素run，跳过通用仿射矩形中的透明区域；四色用真实RGBA tuple索引，不假设tint等价。硬件共享压缩ROM，源外观不再逐实例从DDR装入。MAX仍用现有pixel_pair精确语义，不偷换COPY。

新增隔离模块：perf_template_command_stream（资源解析/裁剪/run预取）、perf_tuple_rom_decoder（ID8双色像素查表）、perf_span_stream（同步ROM到目标坐标像素流）、perf_span_blitter_w2（真实混合和DDR写回）。正式队列、顶层、旧光栅核心和游戏路径均未接入它们。

## 资源与视觉代价

当前尺寸32方向phase0压缩资源：16px6824B、14px5600B，含descriptor/run/tuple IDs和464B四色palette；两尺寸不同时驻留，切尺寸需要换资源。预展开ARGB会显著扩大，不作为硬件方案。

仅方向量化最大角度误差5.625度；位置子像素相位还会引入采样变化。原精确画面与phase0_32在真实1000记录tick600下：16px战场44403/103680像素不同（42.83%），RGB平均绝对差约22.95/255；14px约39.77%，差22.83/255。轮廓距离p95约1px、少量2px。不能因小弹轮廓只差1px就宣称观感已相同；尚未有显示器连续视觉验收。

保全16phase可减少差异，但资源83–203KB且源缓存miss增加；没有采用。1024方向单phase也不是低成本精确替代。

## 真实数据与测试边界

使用当前真实元素更新/生成/记录函数、实际atlas和sprite_batch几何，pat1固定1000、tick600。Boss为初始固定端点夹具，framebuffer是空间ARGB测试pattern，不含实机Boss/HUD/背景消费或视频扫描争用。

软件golden分两种：原direct与原精确采样比较；新路径与同phase0_32近似模板比较。新路径零差异只针对自身同近似golden，不代表原精确图像相同。

新旧使用同一128bit随机DDR模型，读写通道独立接受请求，均实际重跑。旧目的缓存实验的全局串行slave与新blitter AR→AW→RUN会产生死锁，已修公平两路径使用相同独立读写策略，不能沿用旧serial周期。

## 吞吐改进

初始span blitter每次发射后等pixel_pair返回；PIPELINE=1以src/bg弹性对齐、四项结果FIFO及在途credit打通主体2pixel/拍。每span仍等待真实B。

Parser PREFETCH=1在当前span执行时利用空闲ROM解析下一run，tuple优先、每次请求锁存response owner。下一cmd仍等前一真实B完成，保持画序、颜色稳定和最终排空。

## 千弹公平周期

| 路径 | 全周期 | blitter/core忙周期 |
|---|---:|---:|
| 初始模板串行 | 941379 | 810505 |
| 模板双像素流水 | 686599 | 555725 |
| 模板流水＋run预取 | 615685 | 555187 |
| 原精确direct，本轮重跑 | 673016 | 607016 |

最终全周期较原direct少8.5185%，约1.093倍吞吐；相对最初模板少34.60%。这是一个仿真seed、一种尺寸与图案、一帧负载，不能推导板上60FPS容量。

最终新路径DDR读/写总线各658960B，原direct读1559152B（含源5888）/写1553264B，总流量下降57.66%；16144条span、116389有效像素，原包围盒517894样本。AR/AW/B新均16239，旧15126/15113/15113。事务数量并未降低，仍是剩余开销。

ROM parser23525、tuple67009次读取守恒，20033次parser读取在blitter busy期间，预取收益有实际重叠证据。最终和前一模板版本逐项计数守恒，未少画对象。

## 正确性门禁

- 16记录首组及1000记录全画面/guard比对；同近似golden零差异。
- 坏header真实parser报错、source offset+1产生1723像素差、少量异色alpha逆序114像素差，负例有效。
- Span/decoder/parser/blitter单元分别覆盖随机ready、同步ROM、odd/lane3/tag8/partial、4KiB、颜色和顺序、源/背景不同pair形状、FIFO满、错误及提前完成。
- 单元吞吐2pixel/拍不等于全链每拍2pixel；短span和逐spanB等待仍存在。

## 后续门禁

在默认接入前，至少要扩展14px、不同seed和帧，以及板上同状态/连续观感；先做资源综合确认压缩ROM、palette组合查表和控制逻辑能放入现余量。8.52%不是可承诺的板收益，也不足以牺牲明显视觉变化。未满足这些条件不烧写。

原bedfe固件和170de位流未变。此次无板上提帧成果，无PnR或Flash操作。

## 复跑与证据

scripts/perf/perf_prerotated_templates.py
scripts/perf/perf_template_chain_probe.py --pipeline1 --prefetch1 --subset 1000 --direct-full --modules-stable
scripts/perf/test_perf_span_blitter.py
stream/scripts/test_perf_span_stream.py
stream/scripts/test_perf_tuple_rom_decoder.py
stream/scripts/test_perf_template_command_stream.py

logs/perf_prerotated_templates/report.json及comparison PNG；logs/perf_template_chain_first16.json、pipeline1000.json、prefetch1000.json。日志/生成资源被git忽略时仍保留本地，不能声称已随代码上传。
