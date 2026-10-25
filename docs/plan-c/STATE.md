## PERF全尺寸近60默认容量与固定slot交付（2026-10-25）

统一near60判据：stage0/seed5449/pat1，每点reset清旧弹、暖4秒，至少6个连续完整60渲染帧报告块，所有total<=16800us（约59.52fps）。25弹粒度搜索、边界两轮复验、相邻档；边缘有数十us噪声，非数学精确极限。尺寸实际可选4..32步2，是显示档标签非square源；shape0原素材16x23。

|尺寸|复验通过容量|交付默认真活数|最终默认6块最大total(ms)|相邻失败target|
|---:|---:|---:|---:|---:|
|4|1175|1150|16.770|1200|
|6|1150|1125|16.766|1175|
|8|1125|1100|16.788|1150|
|10|1050|1025|16.776|1075|
|12|1025|1000|16.761|1050|
|14|925|900|16.764|950|
|16|800|775|16.737|825|
|18|725|700|16.756|750|
|20|625|600|16.738|650|
|22|550|525|16.738|575|
|24|500|475|16.728|525|
|26|450|425|16.735|475|
|28|400|375|16.734|425|
|30|350|325|16.727|375|
|32|325|300|16.728|350|

10/20/22档相邻最初复测有一次通过，但最终补测1075/650/575分别max16.844/16.816/16.824ms失败，默认保守留25弹。所有最终默认均n==target、pat1；不是靠少画/虚报活数。原16ms固定tick逻辑62.37–62.68Hz，未降逻辑速度；最终默认块约59.57–59.78fps，不是严格60。

软件与容量表分开：固定slot原位回收删除幸存弹32B搬移，无ID/排序/新增pass。off/on/off同固件固定16x1000中位17.5945/17.553/17.7405ms；14x1200=18.321/17.915/18.245；8x1500=18.8045/18.3495/18.7545。采用明确的小收益，16千弹收益近噪声，不声称大提升；不能与历史8px1500=17.07的不同Boss/采样窗口直接比较。target变化回收/重生及槽画序与原压缩不同，稳态MAX可交换性此前已证明，不声称全事件像素等价。Boss/背景/HUD/图案/速度/真实弹数保留；普通BML不改。

控制：^仅PERF切slot A/B（显式清场），|只切图案无v pushbench副作用，{ / }每次±25，~只在测前清PERF元素；原=1000和+/-100保留。size变更仍只影响新生弹，测量前显式~排除旧尺寸混合。PERF默认入口不再额外覆盖target1000。

实际C四pattern各2500步检查活数、逐颗绘制、速度/年龄、尺寸旧活弹、0/20/1000/1200/2048目标、预算100、1000同时死亡延后hole、重入通过，虚假活数负对照拒绝。不是新全游戏像素金标。SoA --init/零浮点通过，源和生成物同步。最初RRI字符串换行生成错误已修后重建；一次26px超载采样不足5块安全停测，扩大15秒窗口并续扫，无固件故障。

最终4952112B payload SHA256 67dae0f21730bda1458a5f8c7a6aabfc894496f42f70cbdef85261894a218fb4；app.flash.bin 4952144B SHA162dad2357efd6e509f65153a3276c9e53808d37660151b38fff9efd8931b6c4。GC hold→UART关闭→不可变final.bin→完整DDR回读通过；原170de位流未变，Flash未写，未RTL/PnR/提交/push。五游戏移动/操作/暂停/退出/重入全部PASS，rRootage五模式与NORMAL短测通过，双采样恢复逻辑保留。最后回大厅，COM11释放。物理冷启动/长期所有Boss姿态和全像素未验。

证据logs/perf_all_sizes_20261025.json（每点完整块）、_ab.json、_capacity.json、_context.json（stage/seed/step/pace/Boss等）、_final.console、各UART、_games.json。不可变候选/最终bin、构建、加载/回读/host check在tmp/perf_all_sizes_20261025/；原实验归档D盘未覆盖。
# 方案 C 状态板

## 放开PERF逻辑软件改编：四候选实板未达大收益（2026-10-25）

允许改测试模式后实做：八方向紧裁剪、MAX稳定cell分桶、固定slot原位回收重生、source-over cached affine。前两无稳定收益；原位生命周期删99%以上幸存弹对象搬移，真活计数/预算/四pattern测试通过，实板只省0.069–0.354ms（约1200弹+1FPS），候选有效小收益但未默认。source-over引擎省约1.2ms却CPU逐弹op4提交增约13ms，总30ms/33FPS，拒绝。固定千弹logic约1.28ms，归零理论上界仅7.3%，渲染16ms主体，不能再靠逻辑微调承诺大收益。默认源码/生成物已恢复bedfe并全DDR回读，原位流不动，回大厅COM11/锁释放，无RTL/PnR/Flash/push。详情PERF-SOFTWARE-LOGIC-RESULTS.md，候选分别保tmp/perf_tight16、perf_inplace、perf_sourceover。尚未实现用户大收益目标，不把局部收益包装为成功。

## Boss软件27翼预合成：实板无收益已恢复（2026-10-25）

只软件、不改位流：27稳定翼54条三角→27紧源仿射，137052B源压缩1932B初始化一次到0x600000。实际bbox仅降7.30%，潜在源冷装载放大，未独立测cache miss。61姿态selected-only MAE .5997/255（3.55%像素不同），非全场景金标。PERF stage18 seed191875 fixed1000/16px/pat1，on12096hits证实生效；共同step1000..1408 off21.2165ms/47FPS、on21.270ms/46–47、恢复bedfe反向21.073ms/47。拒默认，生产源码/生成物已恢复，SoA --init重建与bedfe逐字一致，JTAG全DDR回读、回大厅COM11/锁释放。未Flash/push。详细BOSS-PARTS-SOFTWARE-RESULTS.md，候选保tmp/boss_parts_20261025/rejected_source。本场景不是默认PERF第1格，不能与55–58FPS直接作回归比较。

## Span真实上板验收：回归并恢复（2026-10-25）

正式op11/12/CRC/DDR owner与PERF钥匙接入完成，fixed palette缩减后整机map/interface/pnr/pgm PASS（59244 XLR、254RAM、62DSP，core setup+0.542ns/hold+0.026ns）。实板同bit/app千弹16px off17.4845ms/55–58FPS，on24.414ms/40–41FPS，反向off17.547ms/56–57；SPN1 ready和计数增长证明真实启用。功能/14px回退/混合退出通过，但性能拒绝。已恢复旧170de bit+bedfe app，4951124B DDR全回读、8自检全0、回大厅COM11释放；Flash未写。正式实验接入独立存本地experiment/perf-span-board-20261025/3a2d38f，默认fonly-base源码已恢复，未推送。详情SPAN-BOARD-ACCEPTANCE-20261025.md。工作目录ELF/map/timing可能仍实验结果，下次固件审计先重建，不能混镜像解释。

## 预旋转＋有效span直绘：千弹仿真少8.52%周期，尚未上板（2026-10-25）

新增隔离压缩32方向phase0 ROM、资源parser/tuple decoder/span producer/blitter与全链。先有效pixel替代bbox采样，后双像素流水+下一run解析重叠；真实1000记录同近似golden零差异，guard与坏header/offset/alpha乱序负例通过。最终615685cycle vs同slave本轮重跑原direct673016（少8.52%），DDR总字节少57.66%。这不是板FPS，也不是原精确像素一致。phase0近似与原图战场约42.83%像素不同、MAE22.95/255、轮廓p95约1px，连续视觉未验；不得先宣称效果完全不变或默认交付。16px单bank资源6824B、14px5600B，固定Boss端点夹具。未接SoC、未综合/板卡/Flash/推送，原bedfe可玩镜像不变。详情PERF-SPAN-TEMPLATE-RESULTS.md。

## 原序流目的缓存完成，完整千弹性能门禁失败（2026-10-25）

新增隔离跨精灵驻留cache及真实函数/atlas/sprite_batch访问取样工具。整tile读放大后改按需128bit sector和连续事务合并；命中持续2pixel/拍、真实B排空、partial/错误/负对照通过。完整1000条原序MAX公平共享bridge/slave，232448words含guard零差异；目的总字节3106528→1473488（-52.57%），全周期916489→1196323（慢30.53%），事务数与管理开销抵消流量节省。8192 dirtyFF等资源尚未综合，不能宣称可装入。拒绝接入正式设计，未PnR/板卡/Flash；原bedfe app与170de bit不变。本轮无板上提帧成果。详情、真实数据固定Boss端点限制和复跑见PERF-DESTINATION-CACHE-RESULTS.md。

## 激进PERF tile新RTL：像素正确但未过性能门禁（2026-10-25）

新增隔离perf_tile_scheduler和perf_tile_target_w2及真实core/bridge共享DDR全链。旧probe像素hash未覆盖绘图区域的结论已撤回并修正。官方同步RAM、全批原子检查、有序裁剪、真实B排空、行burst及双像素读写/管理流水均完成。最终32×16 n64 size16 seed1 MAX公平全帧232448字零差异、UV负对照有效；DDR239616→71296B（-70.25%），但全链62051→87576cycles（慢41.1%）。16×16最好103727cycle。不能把访存减少写成帧率提升；不接正式queue、不PnR、不下载烧写。结果、资源实例预算与局限见PERF-TILE-RTL-RESULTS.md。当前payload bedfe/bit170de未变，板上只复核原PERF千弹基线，回大厅COM11释放；本轮未推送。

## PERF有效版已固化（2026-10-24）

主进程已仅写应用Flash，logs/flash_20261024_150510独立完整回读4951156B一致；另重新解码app_readback.hex逐字节等于最终app.flash.bin。payload4951124B SHA bedfe6ded8e6de8ad746e315edb5e5a6a4f3ee2fec4ee0d1978e0d59d34b2f4a，与实测字复制最快版完全一致。固化后logs/perf_compact_flash.uart.log固定千弹pat1复测16px主要55–58fps、14px58–59fps，未达到严格60。真实1100/1200容量另见perf_compact_summary，不能说千余弹稳定60。配置区未写；物理冷启动、最终版新五游戏回归与显示器视觉验收未做，记录/状态对拍不冒称完整像素金标。当前DDR和Flash均为本有效版，已回大厅且COM11独立open/close释放，无并发硬件进程。

用户进一步授权能多快就多快但效果近似不变。追加shape0专用流式打包首刀已对拍并正反验证：1000/1100两尺寸整帧仅2.5–87.5us差、FPS档不变，已撤回，不在默认中。流水两趟、有序ID、专用draw均不可据局部省时宣称收益。默认保留：空池保状态早退、四色尺度复用、32B内联字搬移。Boss/HUD/背景/图案/速度/真活计数未删改，容量控制仅PERF。

## PERF shape0专用绘制：拒默认（2026-10-24，最新）

- 用户追加允许内部简化但保持效果相近；主进程完成bedfe应用Flash固化后交接独占构建/硬件。本子轮未Flash/提交/push/RTL/综合。
- 唯一候选：PERF shape0四色专用always_inline映射及预置标签，fx_ok已在spawn对cell/scale验证，draw不再逐颗call通用sp_make_words_fx；其他shape完整回退。无额外pass、无图案/尺寸/速度/画序/Boss/HUD/背景删减。原ELF每颗调通用9参数函数，候选常见分支内联；同整数坐标公式，未近似像素。
- 实际旧新elem_step/add/draw+scale/record函数10000帧、四pattern状态及有序记录同（测试明确启用RR_PERF_DRAW_FAST，最初遗漏宏透传已修并重跑）；错scale负对照失败。共享trig/cell夹具，非全游戏像素金标。SoA --init和app/boot零浮点通过。实验bin4951476B SHAdff1d1019b593698c28152a0e29fac470af9b170d9f0c1996f65fd16af0fd50e。
- 以同auto_bench --fixed NAME --plus1100对pat1实际1000/1100、16/14px正反，每格暖4秒测10秒、最后8完整60渲染帧块：候选/bedfe总帧中位16px1000=17.659/17.6615ms，1100=18.4275/18.441ms；14px1000=16.872/16.9195ms，1100=17.3415/17.429ms。16px收益2.5/13.5us属噪声量级，14px47.5/87.5us但FPS档不变，1100仍54/57fps。elem_draw局部约省0.15–0.2ms，engine不变，等待位置/布局有变化未隔离；不能宣称近60容量提高。
- 拒默认，不建议固化该实验；默认生成器/生成物恢复原bedfe，SoA --init重建与tmp/perf_compact_candidate.bin逐字一致，tmp/perf_draw_restore_audit.json零浮点。候选保留tmp/perf_draw_fast_generator_rejected.py、perf_draw_fast_source_rejected.c及不可变bin；logs/perf_draw_summary.json与fast/reverse UART留证。没有继续另一刀。
- scripts/perf/auto_bench.py仅新增--plus1100可选，原--fixed及PORT LOG兼容；每格校验实际n/target/size/pat。最后反向装载bedfe全DDR回读、独立大厅resume确认后完成四格，回大厅COM11独立open/close通过，无FAIL/underflow/AXI，自有perf-draw-fast锁释放。当前DDR=bedfe6ded8e6de8ad746e315edb5e5a6a4f3ee2fec4ee0d1978e0d59d34b2f4a；Flash为主进程已固化相同基线，本子轮未重读Flash。未新测五游戏/全像素/物理冷启动。


## PERF压缩memcpy根因与追加结构实验（2026-10-24，最新）

- 主进程审阅提出压缩调用问题，最终ELF反汇编确证elem_step的n!=i分支li a2,32后调用memcpy（原82b2c0/82b2c4→f9003a3c），每颗幸存压缩一次通用函数往返。改gen_foe_soa.py为八个显式32位字搬移，may_alias避免别名UB、volatile阻止重新识别成memcpy、Static_assert(sizeof(Elem)==32)。包括pad在内全部对象位保留，原序不变、无额外pass，RR_PERF_COMPACT_BASELINE回退。候选反汇编elem_step无memcpy/memmove调用，tmp/perf_compact_disasm.txt。
- 实际旧新elem_step/生成/绘制10000帧四图案状态及有序记录对拍通过，resize/re-entry/cell变化及错scale负对照通过；不冒称全游戏像素金标。SoA --init+app/boot零浮点审计通过。
- 固定1000/pat1、每档最后8完整60渲染帧报告块：字复制16px中位17.6225ms（17.073–17.965，55–58fps），14px16.9035ms（16.858–17.322，57–59fps）；反向相同不可变上轮scale基线16px19.5475ms（18.786–19.686，50–53），14px18.1255ms（18.029–18.349，54–55）。logic中位3.157/2.940→1.321/1.2635ms；engine约12.8/11.8ms不变，整帧收益兑现。59并非严格60。logs/perf_compact_summary.json及candidate/reverse UART。
- 用户追加允许简化PERF内部逻辑后，仅做一项结构候选：固定Elem槽+顺序uint16活跃id+空槽栈，死槽归还、新生追加尾，保留异色混合画序；只搬2B id、不搬32B对象，无额外pass，不动NORMAL/Boss。真实10000帧有序对象及完整输出记录等价，但16px18.1115ms/54–56fps、14px17.0635ms/58–59，logic1.563/1.487ms比字复制更差且draw间接读取多约0.2ms。因此拒默认并恢复字复制，生成器/源码已恢复；实验tmp/perf_ids_generator_rejected.py、perf_ids_source_rejected.c及logs/perf_ids_candidate.uart.log留证。未继续另一结构。
- 最终字复制容量实测pat1真活1000/1100/1200：16px56–58/54/51fps，14px58–59/57/54–55fps。比上一刀容量吞吐提高，但未达千弹以上严格60。默认仍保留现有16px/图案/速度/Boss/HUD/背景/特效，不把缩尺寸伪装成果。
- 最终DDR及firmware/build/blit.bin=4951124B SHA256 bedfe6ded8e6de8ad746e315edb5e5a6a4f3ee2fec4ee0d1978e0d59d34b2f4a；app.flash.bin4951156B SHAde4a6728b3b147ffb6957794ef1e70673a7371b25a0e2880769af8174be4e7a3。默认重建与实际测量tmp/perf_compact_candidate.bin逐字一致，tmp/perf_compact_final_audit.json。GC hold→关串口→不可变bin→完整DDR回读→大厅独立确认；最终恢复后容量测量退出回大厅，COM11独立open/close通过，无FAIL/underflow/AXI。
- 自有perf-compact锁结束释放；未Flash/提交/push/RTL/综合。Flash仍89c56a0。此节覆盖下节旧最终SHA/帧率；物理冷启动、全像素和新五游戏未测。


## PERF元素演示负载：小幅收益闭环（2026-10-24）

- 起点fonly-base/3025daf，独占.lock，无并发构建/COM11/JTAG。未改RTL、综合、Flash、提交或push。普通BML优化暂停。
- 基线先补固定1000/16px与14px/pat1；旧auto_bench为逐档60逻辑步，不能当固定稳态。新增--fixed保留原命令入口，=固定1000、+/-增减100仅PERF。UART held协议无Y位，最初Y注入失败测得pat0，该轮不作pat1结果；修为v后排除8秒pushbench再暖4秒，明确校验pat1和尺寸。
- 固定窗口每档最后8个完整60渲染帧块（非逐帧p99）：baseline16px中位19.9365ms、49–50fps；14px18.7345ms、52–55fps。反向相同不可变bin16px19.985ms、48–51fps；14px18.813ms、52–53fps。旧55/56是短窗逐档扫，不同时间/初始帧/计数历史；本轮固定场景较慢已确认，未隔离全部差异，不冒称同条件回归百分比。
- 初步预算16px逻辑3.6ms、elem_draw约5.55ms、Boss draw约6.0–6.4ms、HUD3.1ms、engine12.8ms、ringwait5.5–6.0ms；14px逻辑3.4ms、elem_draw4.9ms、HUD2.74ms、engine11.8ms。engine/环等待重叠，不能相加。SECU bossup含moveBoss+elem_step，不能全部归Boss；仅两边界CLINT拆分版RRUPDATE测moveBoss37.8–40.9us/步、elem_step2.44–2.60ms/步。探针默认关闭，无rdcycle。
- 记录流水复用sp_rec两趟生产/提交保序，离线0..2048数量有序记录比较通过且反序负对照失败；但真实板测16px21.764–22.880ms/43–45fps、14px20.748–21.141ms/47–48fps，elem_draw反增约2.1ms且环等待增长、engine不变。明确拒绝，源码/生成器已恢复原elem_draw，未留默认流水。
- 采用：foe_move_all仅RR_SOA+PERF+live_count==0+pipe!=1早退，放在g_last_tick/g_bml_turn发布后，仍interval=16，非空保留完整槽序推进。RR_PERF_SCAN_BASELINE可回退。普通玩法不改。bench命令统计原本仅rr_bench_active，未虚算新收益。
- 采用：elem_add重复sp_scale_fix含64位乘/1000和2^32/sc，改PERF四颜色同尺寸复用，elem_reset清key，尺寸只影响新生弹，保留存活弹旧尺寸。RR_PERF_SCALE_BASELINE回退。32B Elem的条件压缩if(n!=i)原本已存在，未重复优化，未改轨迹/图案/速度/特效。
- 离线scripts/perf/check_elem_records.py：真实旧新完整elem_step/elem_add/elem_draw+scale/record函数，四图案10000帧状态和有序记录同，resize/re-entry/cell reload覆盖，scale+1负对照拒绝。三角/瞄准和cell查表用共享夹具，不是全游戏逐像素金标；生成物与源同步。初次归因构建漏foe_live_count声明已修，失败构建未上板。
- 无探针最终候选固定窗口16px中位19.384ms（18.959–19.965，50–52fps）、14px18.192ms（18.081–18.281，54–55fps）。相对前后基线中位约省0.55–0.62ms；逻辑中位3.131/2.938ms，仍远非严格60，不外推普通BML。logs/perf_demo_summary.json及各UART为证据。
- 真活容量另测1000/1100/1200：16px约50–52/48/45–46fps，14px54–55/51–52/48–49fps。没有证明千弹严格60或提升60fps容量；不能把上限2048当实测满载成绩。默认图案/外观/历史尺寸目标未改，仅删误导59即严格60的旧注释。
- SoA --init全app/boot软浮点及F指令0；最终payload4951076B SHA256 68e4e04bba73d3f9c1d9cad4921a8d2edc5f0a86be1028b50059b74764e10b84，app.flash.bin4951108B SHA3b6a000c6352874ef675dad1e2302320627bcc9833c22738fa17ec6f8f9312e2。审计tmp/perf_demo_scale_audit.json。所有装载均GC hold→关闭UART→不可变tmp bin→完整读回→独立大厅确认，最终DDR为该候选，未写Flash（仍89c56a0）。
- 最后PERF移动/开火有laser、容量/尺寸切换/退出成功，全部UART无FAIL/underflow/AXI；回大厅且COM11释放。未跑新五游戏/全像素/物理冷启动。锁结束释放。没有承诺演示已达目标；后续应量elem_step压缩/补弹剩余与消费侧，不能重走已失败记录两趟。


## 路线二事件调度与Boss投影：均未采用（2026-10-24）

- 起点a6e17bf，两独立候选均完成实现、离线对拍及独立板测；默认均关闭，最终恢复正常发行。未改RTL/综合/Flash/push。
- RR_EVENT_SLEEP=1在真实VM返回后登记slot下一事件，仅无ramp且cntT>=8的ACTIVE_BULLET。睡眠不遍历impl、不执行VM、不反向sync，仍原边界发布pool；醒时补endTurn。mark/同步/appearance/pipe/回退tick失效。新增每slot两个int+byte。check_bml_event_sleep.py真实旧生成物+VM，68程序220tick+275边界，三路有效状态hash相同，3934睡眠slot-step，VM调用27606→23097（16.3%）；due/ramp/pool/limiter/vanish/reuse六负对照拒绝。不是完整游戏像素金标。
- 同事件198共同帧：event_sleep logic6.249ms vs base5.954–5.955ms，total29.869–29.917 vs29.837–29.934ms，逻辑反增且整帧无稳定收益。拒默认，未追加无探针候选验收，不宣称事件化路线无效；本次边界登记和保存仍有成本，覆盖范围有限。logs/event_sleep_comparison.json。
- RR_BOSS_PROJECT_FAST=1在ATTACKING/LAST_ATTACK/DESTROIED完整边共享线/翼的两个精确投影，CREATING/CHANGE不改。只改源draw2.c/h、frame.c；生成器原锚点兼容。check_boss_project.py源/生成内存版6000完整Boss序列223462提交尝试全同，错端点及1px负对照能失败；ratio调用1461384→1078016。不改矩阵位宽、画序、像素量。
- 投影采样202共同帧total28.467–28.525 vs base29.727–29.828ms似有收益，但无探针候选3轮实际首高弹28.694–29.574ms/后31.260–31.645，原路径反向3轮27.487–27.806/29.717–29.928ms。明确不兑现，拒默认和烧录。采样代码布局/调度可能影响，未证根因，不把采样版1.3ms宣称收益。logs/boss_project_comparison.json、boss_project_release.json、route2_base_release.json。
- 最终默认无探针构建bin与上轮recipe_off_release.bin逐字一致（SHA5e8c7db1a152be1a19089dbafa9044003a879a70fcdacaf8761ae6a0a574b6a0），JTAG完整读回后原路径三轮真实关卡通过，无FAIL/underflow/AXI，回大厅并释放COM11。零浮点门禁tmp/route2_restore_audit.json。Flash仍89c56a0，DDR含尺寸键修复。未新测冷启动或五游戏。
- 本轮两条是有真实工作削减但未兑现的实验，尚未有路线二新提帧成果。不能继续靠小切片试运气：下一大步需先建立去掉当前逻辑/几何工作的反事实上界（诊断用、不交付删特效），核对真实消费量，预算不足就不扩大实现。不能承诺事件调度或投影复用能治根。

## 路线二确定；等待免反向同步候选拒默认（2026-10-24）

- 用户明确选择路线二，保留现有内容改执行组织，不改成路线三定制内容。更新ROOT-OPTIMIZATION.md。起点2926f0b，route2-wait锁独占，无RTL/综合/Flash/push。
- 首刀RR_WAIT_FAST生成候选：全部impl无ramp、事件未到、外观/DrawSpr已一致且kind有效才省foe_to_hot，仍保留真实VM元数据执行和hot_to_foe池发布。后者不可删，因为boss clearFoeShape直接读池运动。电池/TMP/pipe/低龄limiter/异常均完整回退，RR_WAIT_BASELINE可回退。不冒称实现完整事件执行器。
- scripts/perf/check_bml_wait_path.py真实生成mover+VM对拍：68程序×220tick和125tick边界，3741快路径命中，三路状态/回调摘要相同；漏ramp、漏元数据、漏池发布三负对照均失败。比较排除地址、派生有效位和valid/top屏蔽的无效冷区，不是完整游戏/像素金标。tmp/wait_host_check.log。
- 候选和原路径各3轮RR_FRAME_TRACE同关卡采样，194共同单步：基线logic5.974–5.976ms/total29.999–30.099，候选logic6.180/total30.795–30.877ms，明确回归。保守判定新增读取/分支超过所省同步的可能性存在，但未隔离归因。拒默认，不为已回归切片继续烧录；未做无探针候选性能验收，不把采样结果冒称发行性能。logs/wait_comparison.json。
- 默认RR_WAIT_FAST未设，SoA --init重建，bin与上轮tmp/recipe_off_release.bin逐字一致；GC hold后UART关闭再JTAG全DDR回读，logs在tmp/wait_restore_load.log。恢复后真实NORMAL冒烟logs/wait_restore.json通过并回大厅，COM11释放。全app/boot零浮点门禁tmp/wait_restore_audit.json，Flash仍89c56a0，DDR含尺寸键修复。无新性能收益。
- 绘制准备只读审查已找到确定复用：完整骨架边与其翼板共用两个投影端点；每边W片翼原2+4W次二维投影可降2+2W，不依赖跨帧cache命中，CREATING部分线需保留原路径。尚未实现/验证；不得声称可省ms。进一步逻辑执行应使用显式下一事件/运动段状态，避免用大量每弹防御读取换掉少量同步；默认仍原路径。

## 配方化首刀：操作数索引未兑现，保持关闭（2026-10-23）

- 起点c54f434，独占recipe-profile锁；真实NORMAL stage18 seed191875 step250–500归因完成。RR_RECIPE_PROFILE仅归因构建，窗口后一次输出，无逐帧UART；使用现有BML块tick边界（包含同步与执行内部调用，不是纯解释器成本）。程序2 normal/88way 2364calls/63.754ms，7 normal/growround 1140/77.093ms，31 morph/backshot 13196/253.358ms；合计394.204ms/251逻辑步约1.57ms/步。logs/recipe_profile_0.uart.log、recipe_program_contribution.json。不能按调用数推子节点查找收益；backshot大部分等待/运动段，不是每次发射。
- 实现可选RR_BML_OPERAND_INDEX：复用BmlNode._r0存四个3bit child位置和valid，无额外Parser/Impl/BSS。仅fire/bullet/repeat/changeSpeed固定child查询，不缓存parent/next，不改变公式、RNG或执行顺序。重解析清并重建，超7子节点原查找。RR_BML_INDEX_BASELINE构建相同解析数据但查询仍扫描；只是数据布局一致，机器码/链接地址不一致。
- check_bml_operand_index.py原生Zig实跑：77460节点/name检查、重复解析/共享parent变化/重复名称/容量回退通过；68程序×3seed×600tick三路事件/状态摘要一致，故意索引翻位负对照失败。mock runner最多96 VM、禁QMTH，非完整游戏/描述符金标。tmp/recipe_index_host_check.log。
- 带RR_FRAME_TRACE候选及同解析数据旧查找各3轮，202共同单步事件：logic5.913→5.890ms约23us，但build24.15–24.19→23.09–23.12ms，整帧30.16–30.20→29.08–29.11ms。额外约1ms不归因子节点查询；可能是代码布局/cache/调度，未闭合。logs/recipe_index_comparison.json。
- 无探针候选3轮与完全off反向3轮，logs/recipe_index_candidate_release.json、recipe_off_release.json：首高弹候选27.838–28.266ms，off27.343–27.837；后候选30.003–30.132，off29.693–29.885。块边界不同，不能断言候选系统性回归，但明显没有兑现采样版约1ms收益。因此拒默认、不烧Flash，候选默认宏未定义，保留实验便于后续结构降级，不冒称配方化完成或加速有效。
- 最终SoA --init恢复默认off，无探针镜像已GC hold后JTAG全量DDR回读一致，三轮真实关卡无FAIL/underflow/AXI并回大厅。全app/boot零浮点门禁tmp/recipe_off_audit.json；Flash仍89c56a0，DDR含c54f434尺寸键修复。未改RTL/综合/Flash，无push。首次归因构建rr_printf返回类型声明错误已修，失败构建未上板。
- 结论：固定child扫描不是当前根本大头，不继续堆同类索引。已识别首要程序31 backshot，下一切片应针对其等待/运动段的通用VM与hot↔pool同步，保留原事件时刻；本轮尚未实施该专用执行器，也没有进行几何/引擎改造。

## 根本性优化路线批准与基线补测（2026-10-23）

- 用户认可逻辑配方化→几何复用→实际像素/访存减负路线，完整边界及验收见ROOT-OPTIMIZATION.md。本轮只完成路线落盘和PERF基线，不宣称配方执行器/几何复用/引擎改造已经实现。
- 89c56a0干净起点，无并发硬件进程，recipe-route独占锁。补测真实PERF螺旋pat1：16px1000弹55fps。首次原定14px扫实际仍打印size16，发现rr_loop.inc四处elem_add_size仍传±0.05f，而接口已整数千分单位，隐式转int为0。改为±50，只恢复尺寸键功能，不改NORMAL玩法。
- SoA --init构建、全app/boot零浮点门禁通过（tmp/recipe_baseline_build.log、recipe_baseline_audit.json）；GC hold后串口关闭再JTAG，完整DDR回读一致。修复后第二次扫实为16px1000弹55fps、14px1000弹56fps，logs/perf_route_fixed_20261023.uart.log。为单轮逐档扫描、每档约60逻辑步，不是p99或严格稳态重复验收；v键同时触发旧pushbench，切图案过渡43fps样本不算稳态千弹成绩。
- 当前板上DDR为尺寸输入修复版，已回大厅且串口释放。未写Flash（Flash仍89c56a0），未改RTL、未综合、未push；物理冷启动未测。
- 第19关具体运行程序身份及贡献占比尚未补采，首个逻辑配方化对象尚未确定；不能凭normal目录挑程序。下轮沿既有事件采样补身份，之后只实现单程序小切片，不全量重写。

## 发射分配与普通弹减写已固化（2026-10-23）

- 起点39ea537，用户授权按发射初始化→普通弹→有证据才改引擎推进。工作锁spawn-simple-consumption独占，无RTL修改、无综合、无push。
- 发射分配由反向逐槽扫描改32个32bit空槽字+32bit字摘要（132B），保持逆向第一个空槽、返回不预占、mark即时占用/回收、满池失败游标（初始1024完整失败后为0）完全一致。不依赖有PERF重复push隐患的foe_n_live。所有实际flag维护口只有foe_mark及foe_init，源和生成器都接位图。runner_setup删除复用时重复16回调写，仅首次安装，user仍每次设置；RR_SPAWN_BASELINE可构建旧路径。
- check_spawn_bitmap.py提取真实旧新分配器、真实新mark/init，1471367调用覆盖所有游标×单空槽、满池、回收、未mark重复返回及随机轨迹全同；摘要位负对照失败。runner真实函数首次/复用30720例全同（tmp/spawn_runner_check.log），该项测试回调以同地址桩代替，不证明完整VM。
- 同事件三轮logs/spawn_base与spawn_candidate，DrawSpr旧路径独立隔离。197共同单步记录平均整帧30.244/30.281/30.317→30.011/30.119/30.058ms。关键step402逻辑21.516/21.504/21.509→11.792/11.803/11.779ms，整帧45.778/47.212/47.307→35.978/36.425/37.070ms；step378逻辑18.5→11.09ms、390逻辑19.57→9.69ms。说明分配/初始化切片收益兑现整帧，非等待迁移；未分离两项各自贡献。logs/spawn_comparison.json。
- 普通弹DrawSpr保持原发布时刻，每步仍更新x/y/ang/cnt；sizeq/shape/col/kind仅在同步失效pad_后首次运动刷新，pipe保守全量。RR_DRAW_STATIC_BASELINE为生成时回退。check_drawspr_refresh.py真实提取函数120140比较、五项故意错误负对照通过；不替代完整VM/碰撞/像素金标。单独200共同帧均值约再省0.08–0.2ms，logic稳定6.026→5.950ms；无探针合并后后高弹块29.872–30.001ms，发射单刀29.994–30.143ms，微小但方向一致，不声称大幅提帧。
- 无探针发行spawn_release及spawn_draw_release各3轮，再反向spawn_reverse3轮，旧发行与39ea537保存bin逐字一致。合并候选首高弹27.665–27.940ms、后29.872–30.001ms；反向旧28.326–28.361及30.687–30.889ms。stage250–500块内最差候选37.693–38.114ms（每轮最大）、旧46.812–47.610ms。块边界不同，均值非严格同事件/p99；同事件证据另见采样。
- 引擎只新增scripts/perf/op9_gap_probe.py，真实queue/sprite/core/EFX RAM、4包16颗、随机AR/AW/W/取指及B延迟。16px seed1 total9335 busy8590、seed7 total9527 busy8781，像素hash均f012bc45；前端1008拍中656隐藏、352暴露，15次核心间隙612（配置303/子描述符195/其他114），跨包比批内多252拍。极端消全部空闲仅745拍；本夹具16颗对应7.45us，不能外推实关DDR/扫描争用。批次简化不存在已证明的毫秒级收益机制，因此拒绝盲改RTL/PnR；不能把前端暴露与空闲重复相加。主进程复跑日志tmp/op9_gap_16_seed1.log。
- 每次SoA --init；最终发行与实测合并bin逐字一致，4950756B SHA8efd524a9ddfe6bf015c981d59a495556c22b786e0bb769d99a52f4086a15912，Flash镜像4950788B SHAe57c2319be92449bc524c2353d81c8cf38c41ca64186499752fc6e2f0bab3fdc。全app/boot零浮点通过tmp/spawn_final_audit.json。装载均GC hold后关UART、JTAG全读回，未在装载期间覆盖镜像。
- app-only Flash日志logs/flash_20261023_160222，完整独立回读一致且另解码SHA核对；配置区未写。首次五游戏功能PASS，但其rRootage回标题t键同时关闭dual_sample，导致后续冒烟32–33ms。已以实际t返回dual_sample=1确认污染原因，修测试在关闭时再次t恢复，并重跑验证；不改游戏输入行为。有效固化复测logs/spawn_final_flash_smoke_dual1三轮首高弹27.671–27.958、后29.882–30.014ms，无FAIL/underflow/AXI。物理冷启动、完整像素/状态金标和50–60fps仍未完成。

## 同事件逐帧复核：XY直提交已采用（2026-10-23）

- 起点 fonly-base/081ad67。确认无Python/OpenOCD构建或板测进程，旧event-slice锁原文保存在tmp/event_slice_previous_lock_20261023.txt后接管；本轮锁结束时释放。未改RTL、未综合、未push。
- 将RR_FRAME_TRACE改成step250–500逐渲染帧写384条有界高DDR记录，过500才一次输出。保留from/to、steps、更新前后活槽数及logic/build/drain/present/end原始100MHz ticks；不逐帧UART、不插fence。首次误用未匹配的.gcram_bss输入段导致OCR链接溢出，已改链接器明确接收的.gcram.rr_event_trace，未上板失败构建。发行未启用采样。
- logs/event_base_{0,1,2}.uart.log与event_xy_{0,1,2}.uart.log六轮完成。配对共同176个单逻辑步、相同起止stage-step及前后活槽数：基线平均31.414/31.472/31.304ms，XY30.360/30.505/30.410ms，约省0.89–1.11ms。不是完整状态/RNG或像素等价证明。scripts/perf/compare_event_slice.py生成logs/event_slice_comparison.json，原始trace为ticks，除100000得ms。
- 峰值已定位到401→402，三轮均steps=1、活槽977→1023，logic21.499–21.520ms。整帧基线47.789/48.895/46.776ms，XY47.660/46.575/47.642ms，未见显著系统性尾部回归；377→378、389→390同事件均值亦改善。末drain为数十us，不能移动栅栏；活槽净增不等于发射尝试数，尚不能认定具体BML调用根因。
- 无探针反向六轮logs/event_release_xy.json与event_release_base.json：首高弹均值候选28.087–28.875ms、基线29.600–30.107ms；后高弹候选30.633–31.184ms、基线32.187–32.487ms。报告块边界仍不同，不冒称严格同帧百分比。stage250–500块内最差观察候选45.626/46.319/47.593ms、基线46.477/46.213/48.317ms；不是p99。结合事件配对证据，采用该有界小刀，不再仅因历史错位块worst否决。
- 默认gen_draw2_soa.py为emit_seg_i/emit_tri_i传已有裁剪x0/y0，RR_GEOM_BASELINE非空可回退旧地址解码，仅改两个锚点并严格检查数量。实际提交函数300000例全同、故意坐标偏移负对照失败；真实三角100002例、端点80000例及旧det负对照通过（tmp/event_*correctness.log）。未跑完整游戏逐像素金标。
- 默认SoA --init发行bin与实测候选及旧实验7f223cb保存bin逐字节一致，4950324B SHA9772ab45a303260ef5eb58f8edc1d38586815424cab95c2b7097dda36089c8a2；app.flash.bin4950356B SHAc3edffb45058eabcc0500b375652841fccbeb60d11f6e0a4d5e1483e5bd072c8。全blit/boot零软浮点及F指令门禁通过，tmp/event_final_audit.json。每次装载前GC hold、关闭UART后JTAG，完整DDR回读；构建未与装载/回读并行覆盖镜像。
- app-only Flash0x200000写入与独立回读一致，logs/flash_20261023_145005；另独立解码app_readback.hex逐字节及SHA一致。恢复游戏FPGA后真实关卡logs/event_final_flash_smoke.json：998/875/952弹时28.163/30.427/30.771ms，无FAIL/underflow/AXI，已回大厅且COM11独立open/close成功。配置区未写；未做物理冷启动或其他四游戏新回归，仍未达到50–60fps目标。
- 下一条可疑成本仅完成只读审查：foe_get_next满池失败每次扫描1024flag，近满池也可能长扫描；不能裸用foe_n_live提前返回，因为PERF旧路径有重复push反例。需先量失败尝试次数，再做保游标/回收可见性/所有调用方的独立切片；本轮没有实施或宣称该优化有效。

## boss真实几何归因与XY切片实验（2026-10-23，拒默认）

- 起点12eb33e，默认代码2a01ab4，独占boss-geometry锁。实际完成两版归因应用构建（每次--init）、JTAG全量回读、真实NORMAL stage18 seed191875测量，随后无探针候选三轮及反向基线三轮。没有改RTL/游戏规则/fence，没有综合或Flash写入。实验归档experiment/boss-xy-20261023 / 7f223cb，默认已恢复。
- 实测logs/boss_geometry_detail_0.uart.log：boss稳定帧sqrt42次约0.412–0.420ms，d2_div_d304次约1.039–1.067ms；rr_submit_affine182次约3.23–4.54ms，xy43次约0.69–1.83ms（抽样帧存在等待波动）。boss段约12.3ms（有探针扰动），RRS环等待约1.9–2.2ms；提交计时包含等待，不能再相加。sqrt/div合计约1.47ms，不是约9ms非环等待的大头；提交+映射为已测最大调用块，余下几何/投影未完全拆开，不能声称全闭合。探针增加频繁CLINT读，报告每60帧一个单帧样本；未把归因版当性能A/B。
- 几何缓存可行性实测logs/boss_geometry_reuse_0.uart.log：256直接映射完整键(axf,ayf,bxf,byf,w,h,ax,ay)，高弹附近83/8160、0/8160、83/8160，未证明足够复用覆盖，不实现该缓存。只否定该具体键/表组织，不推断所有缓存无用。
- 实际切片RR_GEOM_XY：生成器把emit_seg_i/emit_tri_i已有裁剪后x0/y0直接传既有rr_submit_affine_xy，删去构造dst后rr_submit_affine再除FB_STRIDE求坐标的往返；其余几何/画序/提交顺序保持。既有emit_cell_ang_fx本来已走xy，不算新成果。候选4,950,324B，隔离tmp/boss_xy_candidate.bin；基线tmp/boss_baseline.bin4,950,372B。没有复活op10。
- tmp/check_boss_xy.py提取真实生成物rr_submit_affine与rr_submit_affine_xy，300000例覆盖三帧缓冲/合法裁剪矩形/矩阵/退化映射/nopush及stage1/3，最终描述符与返回值全同；故意vx+1负对照第1例FAIL，-UNDEBUG。check_wing_pipeline.py复跑真实源/生成物100002三角提交全同、80000端点镜像通过、旧32位det负对照失败。未覆盖完整事件/RNG或全画面像素对拍，不冒称完整金标。
- 无探针三轮logs/boss_xy_release.json：step283、998弹total28.169/28.369/28.340ms；后step398、952弹30.781/30.717/30.794。反向基线logs/boss_base_return.json：step290–292、948–963弹29.842/29.729/29.668；后409–411、978–995弹32.387/32.407/32.317。boss约11.54–11.69→10.76–10.98ms，ringwait约3.93–4.35→3.97–4.56ms。观察到整帧约1.3–1.7ms改善，块边界差7–13步，不能作严格同事件百分比，也未达20ms大提升。
- 尾部拒默认：stage250–500报告块最差观察值基线46.607/46.429/46.704ms，候选47.744/46.789/47.184ms，未稳定改善。仅高弹块内最差候选有所降低，但边界移动使清弹/发射尖峰落入不同块，不能选择性报告。按原要求保留实验、不固化；现有证据不足默认该小刀。下一步若继续应先精确对齐发射/清弹事件的逐帧窗口，以及boss剩余几何/投影，不恢复无界测量或声称sqrt加速能解决9ms。
- 所有装载/回读均串行且无构建覆盖；归因及候选日志各自保留tmp/boss*_load.log。反向基线已全量回读且三轮退出回大厅，无FAIL/underflow/AXI。默认SoA --init重建后blit.bin与tmp/boss_baseline.bin逐字节一致（SHAacd7290a5122549dd09b5954bb1bc4702d0a8e6c93d32f1382f104d491015c06），Flash保持此前固化版本，未新读Flash；COM11独立open/close通过。无push，物理冷启动未测。


## 整帧有界预算复核（2026-10-23，未采用新优化）

- 起点fonly-base/2a01ab4932f617902df2dd10f6e388160b65a5ba，工作树干净，独占docs/plan-c/.lock。只做三轮既有发行软件真实NORMAL stage18 seed191875、无移动开火测量；未构建、未JTAG、未综合、未写Flash、无push。未找到机制和数据同时支持的显著收益切片，按本轮止损条件结束，不制造优化成果。
- 原始证据logs/normal_budget_current_0.uart.log、normal_budget_repeat_{0,1}.uart.log；解析JSON同名前缀。60渲染帧块均值、RRALIGN关卡内step锚点：首高弹step291/290/288，955/963/977弹，total29.868/29.583/29.598ms；后高弹409/409/407，978/978/984弹，32.206/32.166/32.237ms。中间step349两轮861弹30.792/31.191ms，第三轮该块未达850过滤掉。不是逐帧同事件A/B，也不是p99。
- 可加整帧账：poll0.026ms + logic首5.734–5.816/后6.899–6.926ms + render首23.740–23.954/后25.167–25.212ms；total减三项仅0.071–0.075ms（报告等未归入loop区间成本，非CPU空洞）。pace约0.001ms已经在render内。engine首13.188–13.259/后13.928–13.940ms、ringwait首3.850–4.006/后4.211–4.305ms均重叠，禁止相加。离20ms尚需总墙钟约9.6–12.2ms，现有账未证明哪一个切片可兑现此量级。
- 局部render账：boss约11.46–11.75ms，其中RRS等待约2.03–2.23ms；bullet7.311–8.579ms，其中等待1.522–1.797ms；hud4.217–4.444ms，其中等待约0.25ms。去掉已记环等待的剩余仍含提交/外设等待，不能称纯CPU忙。末drain约0.038–0.045ms、present约0.016–0.017ms，不支持移动fence。
- 更新依赖核查：foe_move_all严格槽号递增，每槽BML→运动/DrawSpr→慢速→碰撞→越界回收；BML能同步发射/vanish，分配器反向查空槽，回收即改变随后分配可见性；NORMAL player_foe_hit可player_destroy并生成碎片。91%只是mx/my数学复用，不是可跨事件批处理覆盖。hot_to_foe/foe_to_hot仅命令及近身碰撞等边界往返，并非每颗稳定弹无条件全池拷贝。DrawSpr每活体维护20B，绘制再按池序过滤→sp_rec16B→op9四颗包；已有角度/尺寸缓存和紧凑视图。更新时直接生成绘制记录会遇到后续槽事件/多逻辑步及fallback画序约束，尚无真实事件/描述符对拍，不实施。
- 引擎缺口：frame_sim_soa.c的RRB窗口在d2_bg3_submit提交后立即读PER1，尚未排空，busy仅几十至几百拍/帧不能解释真实背景消费；rr_perf.c的RREV窗口包围bullet生产，覆盖之前队列工作且漏后续消费，wall_us字段实际原始100MHz ticks。blit_dma_w2.v的samp含采样等待、rwait与写回并发，不能把事件相加或反推空洞。真实核心已有4行块/4背景槽、2px采样写回和写在途；queue子命令等待真实核心完成以维持混合依赖。未证明新增模块/深度可省总工作，不启动RTL/PnR。
- 最小后续方向限定为一次消费侧归因：沿用RR_FRAME_TRACE在相同stage-step窄窗口记录boss/记录生成/提交边界，同时以命令完成序号关联PER1消费窗口（不新增中途fence，不把提交窗口当消费窗口）；先定位boss非环等待约9ms中真实几何计算和外设成本，以及背景实际busy，再选择单切片。缺互斥阶段/同时性证据前不得承诺RTL流水收益或复活9d4fe7d。本轮未做候选正确性对拍、负对照或新A/B，因为没有候选代码，未冒称验证通过。
- 三轮均正常退出回GC hub，日志无FAIL、underflow/AXI为0，COM11另独立open/close成功。高弹块最差观察值首38.836–39.495ms、后46.593–46.756ms，非尾分位，50–60fps及不降逻辑速度目标仍未完成。
- 现有payload4,950,372B SHAacd7290a5122549dd09b5954bb1bc4702d0a8e6c93d32f1382f104d491015c06；app.flash.bin4,950,404B SHA629b8ba8e405ddd6844ae91574f09d94918c8ef995a1ac5746a50ef2a6e4866c；bit SHA170de596f65278a3821ef71c1c287976e297bad7a0a393454e14ed0848942d6c。与既有固化记录一致，本轮没有重新读Flash，不能称新固化。物理冷启动仍仅用户可验。


## 正常玩法移除无用bench扫描（2026-10-23）

- 起点fonly-base/b7700dc（运行684f6ff）；独占frame-critical锁。没有重试op10，不改RTL/cache/fence/发布/画序/原interval降速。实际rr_loop.inc每逻辑步无条件扫1024槽，读spc并foe_cmd_live统计nimpl，但唯一消费者rr_bench_step只在bench激活时调用；foe_cmd_live与bml_impl_is_end均只读。切片仅将原扫描限制到rr_bench_active，正常玩法不再执行。
- 关卡内rr_stage_step按实际ST_INGAME步骤累计，RRALIGN每60渲染帧输出step/seed，两侧一致保留低频遥测。NORMAL stage18 seed191875，无移动开火，覆盖涨弹/850–1009持续/清弹。不是全局logic跨run直比，仍存在块边界8–18步差异，不报严格同帧收益百分比。
- 整帧因果：rr_poll→输入/多个逻辑步→batch_begin→render（其中环槽等待、每64条sync_cache后发布）→batch_end真实fence→present（内部再次fence，等待上一交换后提交本次交换）→pacing。total是相邻报告墙钟/渲染帧，包含多步/等待/报告；g_loop render含排空/呈现/pacing，engine忙/事件重叠不能相加。原降速仍16–32ms，fps不是逻辑Hz。
- RR_FRAME_TRACE仅归因构建，CLINT空对27tick=0.27us（不混前轮21）；仅有限边界和约每24stage步一行。baseline无用扫描step288/987活体1.363ms、312/924为1.344、336/915为1.355；双步约2.7ms。首次trace被present第二个空fence覆盖，旧“末fence仅1us”作废。修正只取首次fence，logs/normal_frame_trace_fixed_0.uart.log：step288 logic6.689ms，first6.923、fence入口31.403、done31.407、present返回31.421、end31.435ms；312入口32.544→done32.560，336入口30.750→done30.804。说明这些样本大部分等待在render内，未证明可删fence；present返回也非当前交换已显示完成。没有改栅栏。
- scripts/perf/check_bench_scan.py提取实际扫描块和真实foe_cmd_live，1000种池状态bench统计完全一致、normal零impl读取；反转bench条件负对照FAIL，显式-UNDEBUG。只读统计删除不改变游戏状态/RNG/描述符；未跑全游戏像素金标，不冒称全画面验证。
- 无trace发行三轮logs/normal_scan_base.json与normal_scan_candidate.json：首高弹基线stage297–299、930–947弹，total32.031/31.806/31.479ms；候选stage289–291、955–966弹29.784/29.575/29.608。后高弹基线stage423–425、983–992弹34.497/34.581/34.829；候选stage406–409、978–988弹32.193/32.327/32.023ms。foe首段7.292–7.453→5.701–5.730，后段8.919–9.078→6.778–6.803；engine约13.9–14.0ms、ringwait约4ms未吸收收益。整帧稳定降约2ms，但块均值不是逐帧p99。
- stage250–500遥测最差基线53.559/48.519/49.404、候选48.376/46.412/46.891ms，仅最差观察值，不称尾分位。仍约30–34绘制fps，原逻辑降速未解决，未达普通千弹50–60fps目标。
- 工具错误如实记录：首次baseline装载时并行构建覆盖blit.bin导致读回比较失败CPU halt；改不可变tmp/scan_baseline.bin重载，完整回读及独立大厅确认后才采三轮。之后装载/读回不并行构建或UART。归因首次函数section属性落在变量上编译失败已修，没有上板运行失败。
- 最终默认RR_FRAME_TRACE/RR_SCAN_BASELINE均未启用；重建bin与三轮候选逐字节一致，app/boot零浮点通过。payload4,950,372B SHAacd7290a5122549dd09b5954bb1bc4702d0a8e6c93d32f1382f104d491015c06；app.flash.bin4,950,404B SHA629b8ba8e405ddd6844ae91574f09d94918c8ef995a1ac5746a50ef2a6e4866c。实际app-only写0x200000，4,950,404B独立逐字节回读一致，另解码readback核对一致，logs/flash_20261023_121408。Flash后真实关卡冒烟955/861/978弹total29.774/30.899/32.211ms，无FAIL/underflow/AXI，回大厅且COM11独立open/close释放。配置Flash未动，物理冷启动及其他四游戏新回归未测，无push。


## op10有序记录list实验：当前证据未达默认门禁（2026-10-23）

- 实际完成RTL实现、真实链仿真、完整PnR和同位流板测。实验保存在本地experiment/ordered-list-20261023 / 9d4fe7d；默认fonly-base不含候选，恢复684f6ff。Flash两区未写，无push。
- 结构：现有sp_rec连续16B记录原来逐颗拷到每4颗20字op9环包再拆开。op10单命令base/count复用现有128bit f口，每批4条，真实sprite_batch及staging子描述符旁路不变；64B对齐不跨4KB，末组补原空弹。先sp_flush+sync_cache，源表由现有整帧真实完成fence保护，不跨帧异步复用。不盲复活旧PERF-only元素前端，不加深历史会死锁的子描述符FIFO。
- 仿真logs/list_list.log、list_legacy.log：真实sprite_batch/blit_dma_w2/EFX RAM，随机AXI背压，0/1/3/4/5/17/1024记录、4KB临界、前后普通命令，44可见描述符逐字PASS；两路径像素hash均02ae9c8f；非法对齐/地址/1025计数预期06030000及错误RLAST预期06020000均PASS。纹理6–8px、1024屏外记录，仅有界真实链验证，非真实关卡全像素金标。首次大纹理超时不算PASS；错误码X由台f_rresp未初始化，修台后重跑。
- boot+SoA每次compile前--init，零浮点门禁；tmp/list_full_build.log map/interface/pnr/pgm全PASS。XLR52185/60800（+90），RAM239/256、DSP56不增，core setup+0.490ns/hold+0.026ns；27条隐式网均既有DDR控制器。候选bit SHA53fd0b3e5c19fa43fc2d898caf56aaf432e10ce2b65995577fb135a1d16fdc0b，隔离tmp/list_candidate_artifacts。
- 同bit/app三轮on和三轮off，logs/normal_list_on.json、normal_list_off.json及UART。真实NORMAL stage18，无移动开火，seed公式18*10357+5449=191875；LST1探测和on每块60次调用/约55k记录、off稳定0及后续正常帧证明路径。六轮FAIL/underflow/AXI均0。
- 中高弹块off total34.092–35.054ms、bullet9.271–9.317，on32.541–32.891、5.008–5.069；后高弹off total33.968–34.283、bullet8.859–8.897，on33.666–34.081、4.937–4.996ms，等待4.990–5.185→5.534–5.766ms。提交段约省4ms但后段整帧几乎不变，出现等待位置迁移；当前证据未达total兑现至少0.5目标段降幅门禁，拒默认、不固化、不宣称治根/60fps。不能据此断言list永远无益。
- 统计限制：过滤850–1009弹，60帧块均值非逐帧p99；全局logic不在入关清零，标题等待令on后段729–730/off738–739漂移，未严格按关卡内逻辑事件对齐。这既限制因果量化，也足以拒绝默认。后续需关卡内相对logic锚点及消费阶段实测；约14ms引擎忙不能解释全部32–35ms，历史背景归因不能直接外推。
- 收尾：默认源码/生成物及boot/SoA已恢复684f6ff。app.flash.bin SHA128a38deb8717cef3599cc8aa9af4b477539b138d95ed48e88e13545df8fb3e0；outflow稳定bit SHA170de596f65278a3821ef71c1c287976e297bad7a0a393454e14ed0848942d6c。guard JTAG恢复成功logs/list_restore_jtag.log，从既有Flash启动；logs/list_restore_hub.uart.log大厅正常、underflow/AXI0，COM11独立open/close确认释放。候选未烧Flash，物理冷启动/全画面/其他四游戏本轮未验收。厂商直连枚举错后端后仅用既有flash_programmer_guard，未改工具。


## NORMAL 黄格稳定运动复用（2026-10-23，本轮）

- 起点 fonly-base/8f25713，工作树干净，docs/plan-c/.lock独占；不重复上一刀live_drop。仅软件，未改RTL/SoC/配置Flash。
- 新采基线 logs/normal_live_cpu_base.json（3轮），真实NORMAL内部stage18 seed191875，无移动/开火，复用normal_window.py。已核实已有idle BML、全end剔除、角度缓存、size/cell缓存、DrawSpr与两趟绘制，不重复缓存。
- 归因 logs/normal_live_cpu_detail_0.uart.log：高弹BML 2.151/1.939ms，运动数学及DrawSpr维护3.936/3.922ms，命中段0.784/0.767ms。CLINT空对21tick=0.21us，未用rdcycle；逐颗计时有扰动，仅用于归因。首次rest错误重复减math导致无符号下溢，该字段作废；生成器原有math段已重置t_m0，mv实际为后续尾段。修正后候选 logs/normal_live_motion_detail.json：BML2.094/1.957，math2.308/2.339，hit0.708/0.713，尾段1.240/1.250ms。尾段含慢速/越界判断，回收本体及扫描未独立完整测量，不能称CPU全账闭合或将嵌套段相加。
- 最小切片：gen_foe_soa.py复用FoeHot现有pad_为mx/my有效位，无RAM增长；foe_to_hot每次权威spawn/BML同步无条件失效，首次移动计算，之后稳定运动复用mx/my。pipe路径保守每步重算。热运动输入d/spd/vx/vy/xr/rank所有写点均通过foe_to_hot；变向/变速/accel及槽复用覆盖此边界。原处理顺序、RNG、计数/角度缓存、DrawSpr更新、碰撞/越界/生命周期维持原代码。诊断实测reuse52783/recompute5187与53438/5301，约91%步骤跳过运动数学。
- scripts/perf/check_motion_reuse.py提取实际生成物运动与同步、git 8f25713真实旧函数：20,000轨迹×50步=1,000,000步语义状态及DrawSpr全同，覆盖spawn/稳定复用/周期同步/正负rank/零与单位rank/负速度/pipe；故意漏同步失效的负对照失败，显式-UNDEBUG。三角辅助以同一桩输入两函数，证明运动复用与同步，不等同完整游戏状态/描述符/像素金标。
- 发行无新增探针三轮 logs/normal_live_motion_release.json：logic450–625且850–1009弹过滤，首高弹块基线33.849/34.463/33.853ms，候选31.950/31.609/32.236ms；后高弹块基线37.056/36.810ms（另一轮弹数0排除），候选34.804/34.832/34.818ms。首块foe9.664–9.877→7.304–7.556ms，engine13.362–14.045ms、ringwait3.821–4.292ms，整帧收益未全转等待。块边界logic约478–480→471–474、613→597–601，不能声称严格同帧百分比或将60帧块均值当逐帧p99。中间候选833–845弹块排除。持续仍约29–31绘制fps，逻辑仍受原游戏降速约31Hz限制，未达50–60fps。
- 同logic400–700遥测最差基线50.536/51.194/51.150ms，候选53.665/49.190/49.127ms；尖峰改善不稳定，不宣称最差收益，也不与上一轮不同测量的59ms横比。
- 默认镜像额外归因探针不存在；RR_CPU_DETAIL=1才注入命中CLINT及复用计数，RRCPU报告。生成器默认重跑逐字节一致，最终bin与三轮发行测量bin一致；app/boot零软浮点与零F指令。payload4,950,244B（+48B），SHA256 7ceace0083f621237708b6f6da1517fe09d3232c8daba7a0b8110e35e501f32e；app.flash.bin4,950,276B，SHA256 128a38deb8717cef3599cc8aa9af4b477539b138d95ed48e88e13545df8fb3e0。
- 实际已app-only写入0x200000，4,950,276B独立逐字节回读一致，另独立解码readback.hex核对SHA一致：logs/flash_20261023_094459。恢复游戏FPGA后从Flash真实stage18冒烟logs/normal_live_motion_flash_smoke.json：951/959弹total32.055/34.954ms，无FAIL/underflow/AXI，已回大厅、COM11独立open/close确认释放。未做物理冷启动、完整游戏像素金标或其他四游戏新回归。无push。


## NORMAL 黄格真实关卡回收优化（2026-10-23，已固化）

- 起点已核实：fonly-base/1e0e954，工作树干净，无checkpoint恢复；工作锁 docs/plan-c/.lock 独占。本轮只改软件，RTL/配置Flash未改。
- 黄格来自 frame_sim.c:g_hot_stages：NORMAL 内部18/16/15（显示19/17/16）。复用Board在COM11进入stage18、固定关卡seed191875、无移动/无开火输入，真实BML及全部碰撞/消散/绘制保留；板上实际达到1009弹。脚本 scripts/perf/normal_window.py；基线logs/normal_live_baseline.json，最终候选logs/normal_live_candidate_full.json及各自UART。最后回大厅，COM11释放。
- 测量支持的最小刀：foe_live_drop旧版每次回收扫描密集表，清池反复O(N²)。源foe_sim.c的RR_SOA段增加2KiB逆索引，保留原swap-last列表排列；生成器删除旧函数注入，实际foe_sim_soa.c同步。foe_init清计数，push覆盖复用位置，删除更新末项逆位置；不改变发射时刻/数量/轨迹/生命周期/碰撞/RNG顺序。新增RAM位于高DDR .rrbss，非OCR；map的foe_live_pos=0x0201e210，仅作为本镜像证据，禁止硬编码复用。
- 三轮同真实逻辑窗口400–700最差帧（RRPX，不是p99）：基线84.670/85.677/85.130ms，候选56.040/59.743/59.592ms，中位-30.0%。同次清弹所在60渲染帧遥测块最差：84.670/85.677/85.130→29.650/33.461/39.171ms；候选后两轮该块最差已不是清弹帧，不能称其为清弹单帧耗时。基线清弹最差foe64.708–64.738ms，候选首轮清弹foe10.499ms；其余发射/BML尖峰仍约30–34ms。
- 高弹遥测块（850–1009弹）平均total：基线36.648–38.327ms，候选33.481–36.905ms；engine13.367–14.036ms基本未变，ringwait基线4.737–5.117→3.908–4.398ms，未全转等待。按逻辑步增量/墙钟折算仍约31Hz，游戏自带降速未解决。遥测块边界受运行速度影响，不能把不同弹数块当严格千弹同帧A/B；没有每帧p50/p99或60fps结论。
- 正确性：scripts/perf/check_live_index.py提取真实新函数和1e0e954真实旧函数，392190个变更事件逐次表序一致（满池/重进重置/槽复用/重复删除/随机），删swap-last逆更新的负对照失败；显式-UNDEBUG。该刀只改变内部索引查找且逐事件列表保持一致；未运行完整游戏逐步状态/描述符及逐像素对拍，不能冒称全游戏金标准通过。未扩造框架。
- 构建：SoA生成物重跑逐字节一致，4,950,196B（+16B）；实际blit/boot ELF零软浮点入口/F指令。blit.bin SHA256 fcdd9bd12c2d639feff436c1a2d10c3dc574d4b0c5c6eb3cbfcd7efcf17446d5；app.flash.bin 4,950,228B SHA256 46b5c4389cfbf35c1771816c2329c36fb16df1f7499b3ed1999c685dc157c447。
- 上板：JTAG完整DDR回读4,950,196B一致（logs/dev_load.log，tmp/normal_live_load.log）；随后flash_image.py不带configuration，只写app@0x200000，独立逐字节回读一致（logs/flash_20261023_090355，tmp/normal_live_flash.log），另重新解码回读并SHA验证。恢复FPGA后真实关卡三轮复测无FAIL/underflow/AXI；物理冷启动未测，本轮未重跑其他四游戏。已有用户视觉确认属于1e0e954基线。
- 局限：foe发射/BML、运动、命中回收现有细分未在本轮逐项完整重新标定；只用真实foe总段与删除复杂度定位此刀，段嵌套不相加，未用rdcycle。千弹持续目标50–60fps/不降速仍未达成，后续优先测发射/BML实际工作，不恢复人工风暴替代验收。仅本地提交，不push。


## RV32IM 无 FPU 上板收官（2026-10-23）

- 当前基线软件提交 `7e51bd1`。活动 `ip/soc` 与 `logs/rr_soc_rv32im/ip/soc` 的官方候选配置及主要网表逐字节一致，FPU=0、FPEXT=0；`soc.v` 无 system_fpu/FpuPlugin。保留已有 CFU/缓存/外设，不手编网表。
- 经 `tmp/build_rv32im_resume.cmd` 重建 SoA 应用与 boot（--init），再跑完整 ELF 零浮点审计，通过后综合。注意 setup.bat 的 PYTHONHOME 不可给 Python38 使用：宿主步骤清除 PYTHONHOME/PYTHONPATH，调用 Efinity efx_run 前恢复 PYTHONHOME=D:/Efinity/2026.1/python311。Git Bash 启动 cmd 必须 MSYS_NO_PATHCONV=1。
- `tmp/rv32im_full_build.log`：map/interface/pnr/pgm 全 PASS。XLR 52,095/60,800，Memory 239/256，DSP 56/160；对 F-only 的 56,026/245/62 分别减少 3,931 XLR、6 RAM、6 DSP。核心 100MHz setup +0.716ns、hold +0.007ns；所有报告时钟 setup/hold 为正。VERI-2561 的 27 条均在既有 DDR 控制器文件，无新 SoC/绘制通路隐式网。
- 应用 payload 4,950,180 B，SHA256 `7fb530403184405981da6a469badfdc11d75ddb61ba520f0870ddca18433e33d`；app.flash.bin 4,950,212 B，SHA256 `6c9befefefa197bab8dedee362852c54488dea0610e6396b4d533f606a8f95c7`。blit/boot 浮点指令与软浮点入口均 0。
- 位流 outflow/riscv_hdmi.bit 2,988,024 B，SHA256 `170de596f65278a3821ef71c1c287976e297bad7a0a393454e14ed0848942d6c`；Flash 配置解码载荷 996,028 B，SHA256 `1296b39c3e282efd3fe43374b39a347986bc3eee7a91bf904072d47bbc9f2e1e`。
- 用户已明确授权本轮配置+应用烧写。`flash_image.py --configuration` 成功：应用 0x200000、配置 0x0 分别独立逐字节回读一致，游戏 FPGA JTAG 恢复。日志 `logs/flash_20261023_024330`、`tmp/rv32im_flash.log`。
- COM11 五游戏回归：shmup 移动/开火，qb 按键/暂停恢复，ecs 移动，rrootage 移动/开火/松键/五模式循环，kit 移动/暂停恢复；五款退出重入全部 PASS，最终回大厅且串口释放。证据 `logs/rv32im_games_retry_20261023.{json,uart.log}`、`tmp/rv32im_games_retry.log`。首次脚本仍期待四模式 `(1,2,3,0)`，在合法 mode=4 失败；已只修测试为 `(1,2,3,4,0)`，完整重跑通过，没有改游戏行为。
- 已完成：软件整数化、全镜像零浮点门禁、官方无FPU SoC 接入、位流构建、Flash 双区回读、五款功能回归。未完成：物理断电冷启动（只能用户操作），完整视觉观感确认和固定场景性能 A/B；不能据功能回归声称帧率无回退。性能/元素前端后续路线不属于本轮已验收成果。仅本地提交，不推远端。


## 软件整数化收官（2026-10-23，未烧录、未改RTL）

用户已确认7a68f14翼板修复成功；下方原烧录记录完整保留，其“待用户确认”属于历史状态。

- player：角度接口改player_ship_deg256，死亡坐标走rr_mul_div精确整数Q48。frame：激光/自机/标题格子/血条改Q16接口。draw2：标题直接有理数逆矩阵，保留64×19锚点(32,9)造成的半像素偏移；翼板回归Q16投影，emit_tri_i及生成器仍保持64位中间量；atlas nominal仍保存原IEEE元数据，板端整数解码倒数，不执行浮点。
- boss（被frame文本包含）：删废弃浮点镜像写入，rank换算整数；碎片起点保留旧binary32乘法舍入，整数模拟24位ties-to-even，未改变RNG调用顺序。foe剩余浮点实际来自生成器PERF尺寸链，改千分单位，HUDS的1.7改17/10。
- 真实旧函数基线固定7a68f14。check_remaining_integer.py：标题101矩形/2,969,400纹素采样0差异，矩阵最大1 Q16；自机65,536角度phase全同；翼板10,000例全部非空提交，124,707,457纹素比较104,936差异（0.08415%，最近邻边界量化），逆矩阵最大655 Q16（小尺寸）。不能称翼板逐像素完全一致或新镜像已板验。
- check_player_perf_integer.py：player_destroy 23,530例状态逐位一致、坐标≤1 Q48；PERF 701尺寸scale≤1 Q16、inverse≤16；boss碎片起点400,001值精确复现旧float乘法。check_wing_pipeline.py旧验证复跑：80,000端点、100,002三角形提交全同，负对照能抓旧32位行列式错误。
- RR_SOFTFLOAT=1 + EFINITY_RISCV_TOOLCHAIN=D:/Efinity/efinity-riscv-ide-2026.1/toolchain/bin 执行stream/scripts/build_firmware_soa.py --init成功，Built 4,950,180 B；日志tmp/integer_final_build.log。仅既存boot RWX警告。
- audit_no_float.py审计完整五游戏blit.elf及boot.elf：软浮点/浮点libm入口0，F/D指令0，fcsr/fflags/frm访问0，ELF flags=0；链接器丢弃arch attributes，不能把空attributes冒称ISA属性已证明。main/start已有__riscv_flen guard，RV32IM编译不含FPU自检/初始化；其他四游戏原本整数，完整ELF审计覆盖全部链接入口。
- blit.bin 4,950,180 B SHA256 7fb530403184405981da6a469badfdc11d75ddb61ba520f0870ddca18433e33d；app.flash.bin 4,950,212 B SHA256 6c9befefefa197bab8dedee362852c54488dea0610e6396b4d533f606a8f95c7。结构化记录tmp/integer_final_audit.json。
- 未做：新镜像板上五游戏/翼板观感/性能、Flash写入、SoC替换与综合。旧scripts/test_rrootage.py依赖Linux GCC+ASan/UBSan，当前WSL未安装，未宣称通过；本轮使用Windows Zig编译真实函数对拍。后续由主agent衔接无FPU SoC；软件镜像当前为soft ABI，禁止配到旧hard-float ABI固件。无push。


## 烧写记录：翼板修复版已写入（2026-10-23 01:06）

用户明确要求烧录。执行 `scripts/flash_image.py`（不带 `--configuration`），仅应用槽 `0x00200000` 写入 4,966,152 B；独立逐字节回读一致，随后 JTAG 恢复游戏 FPGA 成功。镜像 SHA256 为 `b589653d83403c7c701ed5663a01e4becba8c64b67cfb8b7b011c70f24266fc2`。日志 `logs/flash_20261023_010635`、`tmp/flash_wing_pipeline.log`。未更新 Flash 中的 FPGA 配置；板端翼板视觉效果及冷启动仍待用户确认。

## 当前切片：翼板数据链修复（离线通过，现已烧写）

- 纠正此前推断：首次 `szq=2570` 是展开阶段 `10/255` 的正常值，不能据此修改 `crBpl/bpn`。恢复 float 仍经过同一 stream 三角形函数，也不能排除矩阵问题；`sq` 是调用计数，不是成功绘制计数。
- 确认并修复两个缺陷：`setBossTree` 遗漏左右 `qfex` 三轴填写；`gen_draw2_soa.py` 将矩阵乘法全局从 int64 降为 int32，导致 Q16 行列式在右移前溢出（单位矩阵会算成零）。删除该降位宽替换，保留源实现的中间精度，并重新生成。
- 新验证 `scripts/perf/check_wing_pipeline.py`：提取并编译源/生成物的真实 `emit_tri_i`，对拍 100,002 组三角形完整提交参数；执行真实端点填写语句，对拍 80,000 个端点两侧三轴，全部 PASS。负对照恢复旧降位宽后，第 0 个单位矩阵即 FAIL，证明检查能抓旧故障。
- 固件命令：`EFINITY_RISCV_TOOLCHAIN=D:/Efinity/efinity-riscv-ide-2026.1/toolchain/bin` 配合 Python38 执行 `stream/scripts/build_firmware_soa.py --init`，18.2 秒通过，应用 4,966,120 B。日志 `tmp/build_wing_pipeline.log`；仅 boot.elf 既存 RWX 警告。
- `firmware/build/app.flash.bin` 4,966,152 B，SHA256 `b589653d83403c7c701ed5663a01e4becba8c64b67cfb8b7b011c70f24266fc2`。
- 没有烧写，没有修改游戏逻辑或 SoC。这里证明的是数据及描述符正确性，尚未证明完整画面或板端翼板已经恢复。
- 下一步：使用真实 tri_unit 完成像素闭环；需要板验时仅 app 烧写并逐字节回读。随后继续剩余浮点清理。两次子代理调用遭供应商鉴权失败，后续已由主代理直接执行；无需依赖子代理。


更新：2026-10-22 16:50（回退到 F-only 基线，待用户上板核对行为）
阶段：**已回退**。Plan C 全部提交归档在本地分支 `plan-c-archive`（= `1324b59`）。
当前工作分支 `fonly-base` = `8729f20`（去 D 完成、F-only 上板 59 fps）+ `94d1a73`（stageRank 一行修复）。
下一动作：等用户上板对比行为（消散特效 / 弹幕形态 / 帧率）；确认后按"行为对齐 → BML 发射器化 → 16B 紧凑记录 → 背景静态化"推进。

## 回退记录（2026-10-22 16:50）

- 为什么退：定点化重写换来两个可见回归（方向梯度抱团、击中消散特效缺失），
  而按 §10 实测它的收益只有 25 拍/颗；FD 的 main 只剩 18 XLR 会锁死后续 RTL，
  所以选 F-only 保留 4,756 XLR 余量。
- 分支：`main`=1324b59（Plan C 全部工作）、`plan-c-archive`=1324b59（同一提交，便于命名）、
  `fonly-base`=94d1a73（回退基线 + stageRank 修复）。
- 位流：map/pnr/pgm PASS，**XLR 56,026/60,800（92.15%）**、MEM 245/256、DSP 62、
  setup slack +0.258 ns；日志 `tmp/build_fonly_base.log`。
- 应用 4,967,380 B；位流配置 1,014,515 B；**两者逐字节回读一致**，
  日志 `logs/flash_20261022_164147`。
- 板上热运行确认：启动到大厅，进 rRootage 后 `bullets` 48/89/123/97、59 fps（`rr_fps=0x3b`）。
  **冷启动（断电重上电）仍待用户验证。**
- 环境：烧写时 C 盘曾满（剩 412 KB）导致回读失败（`No space left on device`）；
  已删除 `logs/flash_*` 旧目录（仅保留最新 6 个），腾出约 2 GB 后重跑通过。

## 这个基线上已知存在的 bug（用户核对清单）

1. **击中自机没有消散特效**（疑似 `draw2_sim.c` 的碎片/线段 Q16 化；先用 `RRP frags=` 判定是没生成还是画不出来）。
2. **部分弹幕形态与老版本不同：本该向外散开的现在抱团**（疑似 `bml_vm.c` 的 128 位梯度 `lin_get`）。
3. 本基线没有元素表前端（PERF 场景仍走环写入），PERF 模式行为与 M5 之前一致。


更新：2026-10-22 13:10（用户交互轮次）
阶段：M4 — F-only 固件已链接；下一步 F-only 位流
下一动作：F-only 已上板运行（rRootage 59 fps）；先查 PERF 模式 RRE 遥测缺失，
再进 M5 元素表前端。

## 已完成

- M0 基线：`docs/plan-c/M0-baseline.md`（浮点站点、资源、构建链、风险）。
- M1 元素场景热绘制：`docs/plan-c/M1-fixedpoint.md`
  - `sp_scale_fix` + `sp_make_words_fx`，元素 `Elem` 存 `sc_fix/inv_fix`；
  - 宿主 A/B：网格/边界 0 差，随机 400 万点 42 个 ±1（0.0013%），无 >1；
  - 固件 4,963,956 B 烧写回读一致。
- M2 第一片：普通关卡绘制走 `sp_make_words_c`（64 槽 sc/inv 缓存，未命中才
  用原浮点表达式计算），元素与普通两条路径都不再每颗做浮点除法。
  - 清掉元素场景已取代的 3 条定制 BML（t0/t2/t4）与 boss 的强制 program
    覆盖；弹幕 blob 回到 68 条原始程序；释放约 0.5 KB 代码/资产余量。
  - 固件 4,964,108 B，sha256
    `85c1ee91c8fcd69735c217ca743b1c18aa30fcc344e423925e7048e8d9eafd9c`，
    烧写回读一致（`logs/flash_20261022_001611`）。
- M2 第二片：`rr_fastmath.h` 去 double
  - `d2_isqrt64` 改纯整数 `rr_isqrt64_ref`（32 轮位循环），删掉 fsqrt.d + 两步校正；
  - `d2_div_d(int64_t n, int32_t d)` 改整数 64/32 除法（d==0 显式返回 0），
    更新 `draw2_sim.c` 的 5 个调用点；
  - `tests/test_rr_fastmath.c` 改为整数签名：55 万组 isqrt（穷举 7 万 + 随机
    40 万 + 完全平方邻域）+ 120 万组除法全部 PASS（zig cc 宿主）；
  - 固件 4,963,868 B（比上一版小 208 B），sha256
    `a158f949e2cb291bd0741b014b0986b72f01bf3c54a6053e18d056f197314a18`，
    烧写回读一致（`logs/flash_20261022_002455`）。
  - 代价：RV32 上这两条路径变成软件循环（约 160/300 周期），爆炸帧的
    加速器（sqrt/div）归到 M4/M5；板端帧率待 UART 恢复后测。
- M2 第三片：碎片/线段发射定点化（`draw2_sim.c`）
  - 新增 `emit_line_fx`（s16.16 端点、整数剔除、整数分段）与薄包装 `emit_line_c`；
  - `d2_frag` 的世界→屏幕（含 z 透视 `15/(15-z)`）、`width*D2_PX`、sin/cos、
    端点全部 Q16；新增 `d2_sinf_q` 保持旧 `d2_sinf` 的（历史）角度约定，
    不"顺手修正"碎片角度；
  - 分段循环从每段 4 次 int64 除法改成 2 次 + 增量（同时更快）；
  - 删除 `rr_port` 的 FPU/整数微基准与 `rr_fastmath.h` 的 `d2_sqrt_d`：
    **位流里的 `fsqrt.d` 已消失**（剩 BML 的 double 在 M3 处理）；
  - 宿主 A/B（`scripts/perf/check_frag_fx.py`，50 万组）：端点像素仅 0.145%
    差 1 px，Q16 最大偏差 685（0.0105 px），无 >1 px；
  - 固件 4,963,244 B（比上一版小 624 B），sha256
    `4911a3e939dc64cbd993da3c5aec54a279a8978eceb203c4d4e0a0d3b68f35f8`，
    烧写回读一致（`logs/flash_20261022_003650`）。
- M2 第四片：`emit_cell_ang` 的 scale 缓存（生成器注入）
  - 原来每精灵 2 次 float 除法（`scale*65536` / `65536/scale`）；Boss/自机/
    激光/回退弹每帧复用少数尺寸，改成 16 槽 key 缓存，未命中才算旧表达式；
  - 缓存放在 `gen_draw2_soa.py` 注入的 `emit_cell_ang`（真正编译的是生成物），
    源码保持原样以免破坏生成器匹配；
  - 数值与旧路径逐位相同（同一 float 表达式）；固件 4,963,340 B，sha256
    `6eeb20a97c5970a8b61c8534584dfcd79990ad372e9bdce3db376a121c058480`，
    烧写回读一致（`logs/flash_20261022_010245`）。
- M2 第五片：世界→屏幕改 Q16（`draw2_sim.c`）
  - 新增 `w2sx_q/w2sy_q`（z==0 走 1，z!=0 的透视比也是整数），
    `emit_cell_ang` 的屏幕坐标参数改成 s16.16；d2_shape、d2_laser、
    d2_ship_shape、d2_shot、d2_star、d2_core 全部改传 Q16；
  - 宿主 A/B（`scripts/perf/check_shape_fx.py`，50 万组）：屏幕像素 0.105%
    差 1 px，无 >1 px；
  - 固件 4,964,108 B，sha256
    `e1abe1687f5200959ceb48929f0008523ce16362a333927c3b72c4028d63f11e`，
    烧写回读一致（`logs/flash_20261022_010858`）。
- M2 第六片：`d2_line`/`d2_line_part` 改 Q16 + 构建改 `-Oz`
  - Boss 线/激光线直接用 `w2sx_q/w2sy_q` 与 `emit_line_fx`，不再经 float 包装；
  - 5 MB 窗口再次被 512 B 顶住，把固件优化从 `-Os` 换成 `-Oz`：app 从
    4,964,108 降到 **4,949,900 B**（腾出约 14 KB），代价是热代码可能略慢，
    板端帧率待 UART 恢复后 A/B；
  - 固件 sha256
    `166464fd9c2075c3b90181d93b5562449e0cf3ac369f64207abfeaf3ff0a66e9`，
    烧写回读一致（`logs/flash_20261022_020152`）。
- M2 d2 热路径收尾盘点（2026-10-22 02:20）
  - `emit_cell` 只剩两个活调用者：`d2_title_logo`（标题 1 张/帧，冷）和
    `emit_cell_ang` 的 |scale|>8 浮点回退（超契约弹，罕见）；`emit_cell_rs` 无调用者。
  - 因此 d2 的逐精灵热路径（弹的回退、Boss/自机/激光/自机弹/星形/核心/碎片/
    线段）已经全是 Q16/整数；下一块是 BML 的 double 梯度（M3）。
- M3 第一片：BML 梯度换 128 位整数
  - `bml_grad_t` 板端从 double 改成 `{uint64 lo; int64 hi}`（Q16.112 有符号）；
  - `lin_grad` 用新的 `rr_u128_div64_v`（完整 128 位商）做 `(dy<<64)/dx`；
    `lin_get` 做带符号的 128 位乘 + `+2^63` + 算术右移；
  - 宿主 A/B（`scripts/perf/check_bml_grad.py`，50 万组随机段）先抓到一个真实
    差异：负梯度时符号加在右移之后会差 1，已改成"先带符号加 2^63 再取高 64 位"；
    修正后 50 万组全部 PASS；
  - 固件 4,951,004 B，sha256
    `f72dc2bee29137abf5521e6ea5dbc79db49e0a3450e120bcad6487cc08880886`，
    烧写回读一致（`logs/flash_20261022_030249`）。
- M3 第二片：BML 里最后 6 处 double 乘法
  - `dir*term` / `bml_number*term` / `val*term` 原来经 `(rr_wide)`（板端 double）
    再截断；改成 `int64 * int64` 精确乘。旧 double 在 dir≈2^56 时只有 53 位
    有效，乘 term 后会丢低位；整数路径与 PC 的精确语义一致；
  - 板端 BML 的 `rr_wide` 现在只剩 PC 分支与注释，板端不再有这些 double；
  - 固件 4,950,812 B，sha256
    `e0faf0f45b5d79bf03a34670ed0d5659ae6010b5688ede20e9bcd310f63a6d08`，
    烧写回读一致（`logs/flash_20261022_040120`）。
- M4 第一探针：F-only（FPEXT=0）
  - `scripts/generate_rr_soc.py` 改成 FPEXT=0，用 Efinity IPM 生成了官方
    F-only SoC 候选：`logs/rr_soc_f_only`（GenerateIP ok，netlist 仍含
    `FpuCore`，即 F 在、D 不在）；
  - 把 `ip/soc/settings.json` 临时切 FPEXT=0 后，固件按 `rv32imf/ilp32f`
    编译，但链接 **超 8704 B**：剩余 double（Boss 的 `Q((double))`、
    `printf("%f")`、帧统计）在 F-only 下走 libgcc 软双精度，代码体积直接
    吃掉了 5 MB 窗口余量；
  - 结论：**F-only 的前置条件是先把应用里剩余 double 清零**，不是只改 SoC；
    settings 已恢复 FPEXT=1，避免主树构建被破坏。
- M4 第二片：Boss 的 `Q(double)` 改整数 `Qd(num, den)`
  - 除 `boss.x/y`（float 输入）外，battery 坐标/尺寸/rank/speed 等 18 处
    改成 `Qd(num, den)`：`(num<<48)/den` 的 128 位中间值，向零截断；
  - 宿主 A/B（`scripts/perf/check_boss_q.py`，50 万组）：**39% 的值有差异**，
    但差在旧 double 的低位——旧 `Q((double)n/d)` 在 n≈2^24 时只有 53 位有效，
    新整数是精确值，差 ~2^-48 量级（7e-14），视觉/物理不可见；
  - 固件 4,951,276 B，sha256
    `5758234abc44a2c0c65401550820317e20d825b703eded588ca4d6582ca17445`，
    烧写回读一致（`logs/flash_20261022_060204`）。
- M4 第三片：Boss 渲染的 `Q((double)boss.x/y)` 也改整数
  - `boss.x/y` 是 float；改为 `Qd((int64)(boss.x*10000.0f), 10000)`，
    不再经 double 除法。Boss 文件里 `Q((double)` 已归零；
  - 固件 4,951,420 B，sha256
    `c863a3a5cc8954d5ac08bec7809cd8698ffd89f147803c867c73941e1900acc1`，
    烧写回读一致（`logs/flash_20261022_070147`）。
  - 剩余 double：`dump_shape`/`main` 的 `%.17g`（host 诊断，板端未调用，
    `--gc` 可丢）、`rr_format` 的 `%f`、`frame_sim` 的 `double bs[3]` 与
    `g_sec_us`（host 计时）。
- M4 第四片：板端可达的 `%f` 清零 + F-only 复测
  - `shot_sim.c` 的 `SHOT_TRACE` 打印（原来把 fix_t 直接喂 `%.2f`，参数类型都
    不匹配）改成 `%d`；`draw2_sim.c` 的图集 KiB 打印从 `%.1f` 改成整数；
  - D 版固件构建通过；F-only 复测仍然失败，而且**超得更多（12800 B）**：
    说明 `%f` 不是主要来源，而是 newlib `printf` 的浮点格式化被整体拉进来；
    host 侧 `rr_game_main`/`dump_shape` 的 `%.17g` 仍让这个路径可达；
  - settings 已恢复 `FPEXT=1`。
- M4 第五片：自定义 `%f` 删除
  - `rr_format.c` 的 `case 'f'`（double 格式化）删除——板端的 `printf`/`snprintf`/
    `fprintf` 都映射到自定义实现，这就是 F-only 下软双精度的入口；
  - D 版构建通过；F-only 从超 12.8 KB 降到 **8.7 KB**（回收约 4 KB），仍未过；
  - 剩余 double：host `rr_game_main` 的 `double bs[3]`/`g_sec_us`/`printf((double))`、
    `dump_shape` 的 `%.17g`、`Q(0.x)` 常量、`Q` 的 double 形参。
- M4 第六片：Boss/帧的 double 常量清整
  - Boss 的 `Q(0.3/0.8/0.2/0.5/0.1/0.7/0.72/0.77/0.996/0.99/0.985/255/128)`
    全部换 `Qd`/移位；帧的 `double bs[3]` 与 `Q(bs[i])` 换成 `Qd`；Boss 渲染的
    `Q(boss.x/y)` 也换 `Qd`；
  - 残余 `Q(2/3/256/1.2)` 保留小 `Q`（编译期折成常量），host 的 `Q(atof)`
    仍是运行期 double，但只在 host main 里；
  - D 版构建通过；F-only 仍超 **8,704 B**，且不再随这些调用点变化——说明 8.7 KB
    是 libgcc 软双精度本身（`__adddf3` 等）被某条可达路径拉入。
- M4 第七片：按 F-only 的 map 定位软双精度调用链
  - `firmware/build/blit.map`（F-only 失败时的 map）显示：
    `rr_draw2_sim.o (__adddf3)`、`rr_foe_sim.o (__divdf3/__muldf3/__fixdfsi/__floatsidf)`、
    `libm.a(k_cos.o/s_sin.o) (__adddf3/__subdf3)`；
  - 已改：`foe_f_sqrt` 用 `rr_isqrt64(x<<48)`；`foe_init_tantbl` 用 sctbl 代替
    sin/cos；draw2 的 `d2_cache_cells` 板端三角表改用 `sctbl_shared`；
    `bsize_f→bsize` 去掉 double；
  - F-only 仍超 8,704 B，但 map 显示 libm 的 `k_cos/s_sin` 仍在链接——
    说明还有一条 cos/sin 调用在板端可达（候选：`emit_cell_rs` 的 `cosf/sinf`，
    或 draw2 的 host 分支没有被 `--gc` 完全孤立）。
- M4 第八片：删 `emit_cell_rs`，继续追 libm sin
  - `emit_cell_rs` 无调用者，整段删除（含 `cosf/sinf`）；
  - F-only 仍超 8,704 B，map 显示 `libm_a-s_sin.o` 被 `__kernel_cos/__kernel_sin/
    __ieee754_rem_pio2` 拉入；下一条可达调用是 `foe_init_tables` 里
    `sctbl[i] = (int)(sin(i*2π/1024)*256)`；
  - 下一步把 sctbl 初始化换成预计算表（或 d2 的 Q 表），去掉板端对 libm sin 的依赖。
- M4 第九片：sctbl 预计算表 + 周期发现
  - `foe_sctbl.h` 预计算 2320 项 `sin(i*6.28/1024)*256`，`foe_init_tables`
    只做一次拷贝；板端不再调用 libm sin；
  - **周期不能折成 1024**：源公式用的是 6.28（不是 2π），实际周期是 1024.5 项，
    `i & 1023` 会让部分项差 ±1（0.4%），与“逐位不变”冲突；已回退为完整 2320 项；
  - 表 4.6 KB 让 D/F-only 的 `.ddr_bss` 都超 512 B；下一步从代码腾空间，
    不采用 int8（会改变弹道/精灵刻度）。
- M4 第十片：F-only 固件链接通过
  - `D2_BOXQ_MAX` 512→64（延迟矩形队列 6 KB→768 B，每帧 UI 条远少于 64）；
  - D 版构建通过；**F-only（rv32imf/ilp32f）也链接通过**，这是 M4 的关键门槛；
  - F-only 的 app：`firmware/build/app.flash.bin`，sha256
    （见本条提交时的 sha）；settings 已恢复 FPEXT=1；
  - 仍未做：主 `ip/soc` 的 FPEXT=0 IP 重生成与位流、板端冷启动。
- M4 第十一片：主 SoC 切 F-only + 位流编译中
  - 把 `logs/rr_soc_f_only/ip/soc` 的 F-only 网表装进主 `ip/soc`
    （settings FPEXT=0，netlist 仍含 FpuCore，D 不在）；
  - `stream/scripts/build_fpga_w2.cmd` 已在后台启动（日志 `tmp/fpga_f_only.log`），
    完成后看 `outflow/riscv_hdmi.hier_util.rpt` 的资源变化与 timing；
  - 板端冷启动属于用户验证。
- M4 第十二片：F-only 位流 PASS + 上板
  - 首轮 map 失败根因：候选漏了 `--custom-instruction`，SoC 缺
    `cpu0_customInstruction_*` 端口；带 CFU 重新生成后 map/pnr/pgm 全 PASS；
  - 资源：`system_fpu_logic` 7,642→4,238 XLR（−3,404），总设计 60,782→56,026
    （−4,756），BRAM 255→245，slack 0.095 ns；
  - 位流 sha256 `7dd6ba9a…`，与 F-only app 一起烧写并逐字节回读一致
    （`logs/flash_20261022_093006`）；
  - 板子上电/恢复后进 rRootage：`rr_fps=0x3b`（59），RRS/RRPX 正常，
    underflow/AXI=0；PERF 模式可切到 `mode=4`，但 `RRE` 遥测行未出现
    （待查，元素场景 HUD/计数仍工作）。

## 回退基线上的 bug 定位与修复（2026-10-22 17:00–17:45）

**已修并上板验证：弹幕"抱团"**
- 根因：`foe_f_sqrt` 板端分支 `(uint64_t)x << 48`。x 是 Q16.48（~2^57），左移 48 位
  在 64 位里只剩低 16 位 → 结果≈0 → `speedRank=0` → `foe_move_all` 里
  `mx=my=0` → 子弹不动、全堆在发射点。
- 修复：板端恢复与 main 相同的 `sqrt((double)x/2^48)*2^48`（只在 createBoss 里几十次）。
- 板上验证：抓帧可见 76 颗放射状铺满；`bullets` 48/88/120/95、59 fps。

**已修：瞄准方向系统性偏差**
- `tantbl`（getDeg 用）之前用 sctbl 整数除法构造，截断方向与浮点相反，
  1026 项里 238 项比 main 大 1 → 瞄准角偏 ~0.35°。
- 修复：按原浮点公式预生成常量表 `foe_tantbl.h`，逐项一致。

**未修：自机/Boss 死亡消散特效不可见（已定位到"已发送但不显示"）**
- 探针（`[frs]`，每 60 帧）：`add=1`（每次死亡 80 颗碎片）、`alive=80`、
  `draw≈1360/窗口`、`emit≈1317` → **碎片在生成、也在提交给引擎**，但画面看不到。
- 同一发射器（`emit_line_fx`→`emit_seg_i`）的激光在板上可见 → 发射器本身没坏。
- 强制改用激光那条 `g_line_c` 做 A/B：emit 数几乎相同，仍不可见
  → 不是"预烘焙的碎片 cell"独有问题，问题在碎片这条调用特有的参数
  （短线段几何 / tint+AF_ADD / 深度 z / 锚点 ax,ay）。
- 已回退该 A/B，板上跑的是"sqrt+tantbl 修复"的干净版本。

**下一步（按顺序）**
1. 在 `emit_seg_i` 里对碎片调用加分级计数（进入/bbox 为空/rr_submit_affine 返回 0），
   判断是"描述符没被引擎接受"还是"接受了但像素为 0（透明/混合/UV）"。
2. 对照 main 的 `d2_frag` 参数（那时用 float 端点 + g_line_c），逐项核对 tint/add/UV。

## 死亡特效：已定位到"引擎接受了指令但没有像素"（2026-10-22 17:55）

用户上板确认：**弹幕形态已恢复正常**（sqrt 修复生效），但自机/Boss 死亡仍无特效。

分级计数（`[frs]`，每 60 帧）：
| 计数 | 读数 | 含义 |
|---|---|---|
| `add` | 1 次死亡 | 生成入口被调用 |
| `alive` | 80 | 碎片存活并进入绘制循环 |
| `draw` | ~2200/窗口 | `d2_frag` 被调用 |
| `emit` | ~2000/窗口 | 走到提交 |
| `seg=in/rej/ok/fail` | 1482 / 0 / **1482** / **0** | 全部被 `rr_submit_affine` 接受 |

⇒ 碎片指令**已经进引擎且没有被拒**，但屏幕上一个像素都没有。
同一发射器（`emit_line_fx`→`emit_seg_i`）的激光在同一帧可见；把碎片强制改成
激光那条 `g_line_c` 也不可见（emit 数不变）。
⇒ 差异只剩**碎片这次调用特有的几何/纹理参数**（短线段 38px vs 激光数百 px 的
kf/invkf、tw/th、u0/v0、tint+AF_ADD 组合），不是 cell、不是通道、不是队列。

下一步：把一条被接受的碎片描述符与一条激光描述符逐字段 dump 对比
（`g_dump_req`/`z` 已有设施，或临时在 rr_submit_affine 里打印最近一条），
定位是 UV 矩阵、tw/th 还是 blend 字段。悬赏点：短线段时 `kf≈65536` 与
`invkf≈65536` 同时成立，四角几乎退化成正方形——先验证这一点。

## 死亡特效：已二分到"线段发射路径"（2026-10-22 18:10）

探针（临时，已关）：`FRAG_PROBE_BOX` 在 `d2_frag` 同一位置用 `d2_box` 画 4×4 红块
（box 队列帧末 flush，必在最上层）；`FRAG_PROBE_IMMORTAL` 让碎片不衰减。

板上抓帧（玩家脚下 80 颗碎片）：**红色方块排成完整的星形环** —— 位置、时机、
缓冲都对；**同一位置没有任何线段**。

⇒ 结论：生成、坐标、绘制时机、缓冲、提交（`seg ok=1482/fail=0`）全部正常，
缺陷在 **`emit_line_fx`→`emit_seg_i` 这条线段发射路径**（碎片特有的参数组合），
与 cell 无关（强制 `g_line_c` 那次未做视觉确认，但位置已证明正确）。

已量到的差异化参数（碎片 vs 激光）：
| | 碎片 | 激光 |
|---|---:|---:|
| Lf | ≈2.53M（38.6 px） | 数百 px |
| kf | 65536（1.0） | ~339k（5.2） |
| invkf | 65536（1.0） | ~12.6k（0.19） |
| cell | 3×40（ax=2, ay=19） | 同 |

下一步（单一决定性实验）：保持红块探针，把碎片的 `emit_line_fx` 换成
**激光使用的同一组端点**（固定画一条 200 px 的线到同一位置）。
- 若长线可见、短线不可见 → 问题在 kf/invkf≈1 的退化（四角与 UV 同时取 1:1）；
- 若都不可见 → 问题在 alpha/blend 字段。

## 死亡特效：排除法结果（2026-10-22 18:35）

已排除（都有板上证据）：
| 假设 | 证据 | 结论 |
|---|---|---|
| 没生成 | `[frs] add=1 alive=80` | 排除 |
| 坐标/时机/缓冲错 | 同位置 `d2_box` 红块排成完整星形环 | 排除 |
| 引擎拒收 | `seg ok=1482 / fail=0 / rej=0` | 排除 |
| 线段太短（kf/invkf≈1 退化） | 同位置画 5 倍长（193px）线仍不可见 | 排除 |
| 发射器家族（seg 专有） | 改成走 `emit_cell`（子弹/自机同一入口）+ 同一矩阵仍不可见 | 排除 |

⇒ 剩下的只能是**我们传给发射器的矩阵/UV/锚点参数**（a,b,c,d 或 u0,v0 或
cell 的 ax/ay 假设）在这组几何下是错的——因为同一个 `emit_cell` 画子弹正常。

**下一步（唯一）：**
在 `emit_seg_i` 提交前打印一条碎片描述符（`src/wh/twth/m/u0/v0/tint/add`），
与一条激光描述符对比。补丁已写好（`tmp/add_dump.py`），需按"生成器内嵌 patch"
的方式重写（上次直接在 C 文本里改错位了）。拿到数字后应能一眼看出：
- `tw/th` 传成了 cell 尺寸但引擎要的是别的；
- `u0/v0` 超出纹理范围；
- 或 `m` 的 determinant/步进退化。

**可选止损**：把碎片改成用 `d2_box` 画小实心块（已证明可见）——瞬间可见，但外观
与原来的细线段不同，需用户点头。

## 死亡特效：描述符 dump 的关键结论（2026-10-22 18:45）

在 `rr_submit_affine` 入口 dump（`[affF]/[affL]`），触发点设在 `d2_frag`/`d2_line`
里紧邻发射调用之前。观察到的碎片条目是：

```
[affF] src=0030e900 wh=11x11 twth=8x8 m=65536,0,0,65536 u0=-32768 v0=-32768 tint=ffffffff
```

`twth=8x8` + 单位矩阵 = **一颗子弹**，不是碎片（碎片应是 3x40 且矩阵带旋转）。
即：**碎片设标记后，下一条提交不是它** —— 说明碎片的 `emit_line_fx` 在到达
`rr_submit_affine` 之前就返回了。

已把 `emit_line_fx` 的三个提前返回各加计数（`[frs]` 行里
`line=/nocell/cull/short`），随这一版一起在板上（`logs/flash_20261022_184406`）。
下一轮第一件事是读这三个数，据此定位到底卡在：
- `!c`（cell 为空）；
- 屏幕剔除（pad 用 c->h）；
- `Lf < 32768`（线段过短）。

拿到数字后修复点基本就确定了。

## 死亡特效：根因 = d2 角度表被烘成全 0（2026-10-22 19:25，已修 + 板上验证）

板上读到的计数：`line=664/nocell0/cull0/short378`、`emit=378` —— 到达发射器的
**每一条**碎片线都被 `Lf < 32768` 判为"太短"。加数值探针打出
`[short] dxf=0 dyf=0 Lf=0 cw=3 ch=40`：端点完全重合，cell 正确（line_unit 3x40）。
`Lf = isqrt(dxf²+dyf²)` 为 0 ⇒ `exq = eyq = 0`。`width` 是常量 QF(0.5)，
`wpxq ≈ 1.27M`，`d2_isqrt64` 与 `mul16` 都验证过 ⇒ 只剩 **sin/cos 查表为 0**。

根因（可静态证明）：

1. `d2_cells_finish()` → `d2_cache_cells()` 用 `sctbl_shared()` 烘 `g_sinq/g_cosq`；
2. 板端启动顺序是 `rr_assets_load()`（内含 `d2_init_mem` → `d2_cells_finish`）
   **先于** `foe_init_tables()`（`rr_loop.inc:31` vs `:36`，`frame_sim.c:714` vs `:725`）；
3. `sctbl_raw` 是静态零初始化 ⇒ 那一刻整张 `sctbl` 全 0 ⇒ 角度表全 0。

这是去 D 时新引入的：FD 版这里是 libm 的 `cos/sin`（与初始化顺序无关）；
Plan C 为省软浮点改成复用 `sctbl`，但没注意调用时机。

为什么"看起来其他地方都正常"：

- 弹幕走 `sp_make_words_fx`，读的是**绘制时**的 `sctbl`（已 init）⇒ 正常；
- 自机/激光/自机弹走 `emit_cell_ang`，SoA 生成器给它硬编码了
  `ang==0/256/512/768` 的快路径 ⇒ 恰好都是 0 度 ⇒ 看起来正常；
- 只有碎片线（`d2_sinf_q`，无快路径）全灭 ⇒ 自机死亡、boss 死亡特效消失。

修复：`foe_sim.c` 新增 `sctbl_const(i)`（直接读 flash 里的 `sctbl_tab` 常量表），
`draw2_sim.c` 的板端角度表改读它 —— 与初始化顺序彻底无关。

板上自证（`logs/flash_20261022_190457` / `_191201` / `_191856`，均逐字节回读一致）：

- 修复前：`[frs] ... short=378`（= 全部拒绝）；
- 修复后：`short=0..1`、`seg ok=6426 fail=0`、`frags=80`；
- 像素级：临时键 `';'`（`frag_add_ship(0,0)`）打出一圈绿/白碎片线，
  `tmp/burst2.png` 可见；清干净探针后的正式镜像里，boss 爆炸帧
  `tmp/clean.png` 也能看到经典的白线爆发 + 碎片线。

探针（`[frs]`/`[short]`/`[affF]`/`FRAG_PROBE_*`/`';'` 键/临编译宏）已全部移除，
当前镜像 `Built 4971092`、`app 4971124 B` 回读一致，FPS 59。

## 待用户验证

- **UART 输入在 flash 后无响应**（COM11/COM12 发键无效；板子停在大厅
  `GC hub idle`）。需要重插 USB 或冷启动；之后：
  - 元素场景：`auto_bench.py COM11` 跑 16/14 尺寸，确认 950/1100 仍 60 fps；
  - 普通关卡：进 rRootage 正常关卡，确认画面一致、帧率不降；特别看爆炸帧
    （碎片/线段已全程 Q16；sqrt/div 是软件循环，M4 加速器补回）；
  - 冷启动后的功能只有用户能做。
- **本轮（角度表全 0）修复后**：自机死亡 / boss 死亡特效的像素效果已在板上
  用抓帧确认过，但"实际被打死一次"的完整流程仍是玩家视角的判断项 ——
  请顺手打一关确认碎片、光圈、爆炸星都回来了。

## 已知约束/风险

- app 的 5 MB DDR 窗口只剩约 1 KB 级余量；M3 的 BML 定点化必须控制代码体积，
  或继续清理死代码/资产。
- `rr_fastmath.h` 现在依赖 D 扩展做 double 开方/除法（爆炸线段）；去 D 前
  必须换整数或专用加速器，否则爆炸帧会明显变慢。
- BML 的 `lin_grad`/`lin_get` 仍用 double 承载 Q16.112；M3 需 128 位整数
  逐位对拍（`rr_wide.h` 已有 `rr_u128_mul`/`rr_u128_div64`/`rr_grad_q112`
  的整数基础）。
- `ELEM_MAX` 已从 4096 收到 2048（标定上限 2000）。

## 证据

- `docs/plan-c/M0-baseline.md`、`M1-fixedpoint.md`
- `scripts/perf/check_sp_fix.py`、`check_frag_fx.py`、`check_shape_fx.py`、`check_bml_grad.py`（宿主 A/B）
- `tmp/build_m1.log`、`tmp/build_m2c.log`、`tmp/build_m2f.log`、`tmp/build_m2d3.log`、`tmp/build_m2e2.log`、`tmp/build_m2f2.log`、`tmp/build_m2g2.log`、`tmp/build_m3c.log`、`tmp/flash_*.log`
- 基线性能：`docs/perf-element-20261021.md`

## 备注

- 每轮先读 PLAN.md 的验收与约束；只做「下一动作」。
- 本地提交，禁止推远端。
- 改动前先留基线；不能自动验证的，写「待用户验证」并继续。
- 定时任务之间用 `.lock` 防并发：本轮结束时删除；崩溃留下的旧锁由 180 分钟规则接管。用户交互会话优先。

## 去 D 之后 PERF 测试模式为什么掉帧（2026-10-22 19:45，测量 + 归因）

用户问题："去除 D 之后测试模式帧率掉了"。实测（同场景、16px、同一标定流程）：

| 同屏弹数 | 10-21 记录（58fps 那版） | 现在 |
|---:|---:|---:|
| 1000 | 58 | 50 |
| 1500 | 53 | 38 |
| 2000 | 43 | 28 |

差距随弹数增长 ⇒ **每颗弹的边际成本涨了**（5.1 → 13.5 µs/颗），不是固定开销。

### 结论一：不是"double 变软件"

全量审计 rrootage 固件里剩下的 `double`：只在初始化（sctbl/tantbl/stageRank）、
printf/dump、自机死亡一次坐标转换、`foe_f_sqrt`（createBoss 几十次）里；
每帧路径没有 double。BML 的 mul/div 已是精确 128 位整数（`rr_fix_mul/rr_fix_div`）。

### 结论二：编译器被静默降级（已证，可修）

0663f42（10-22 02:04，"build at -Oz for DDR window headroom"）把 base 从 `-Os`
换成 `-Oz`；而 `build_firmware.py` 里"rrootage 热代码用 -O2"的规则写的是
`('-O2' if o=='-Os' else o)` —— 只匹配 `-Os`。于是从那一刻起 **整个 rrootage
（弹幕循环、线段、BML VM）都被静默降到 -Oz**，而 58fps 那份记录是 -Os base + rr -O2。

静态证据（同一份 `foe_sim_soa.c`，只换优化级别）：

| | elem_draw 大小 | sp_make_words_fx |
|---|---:|---|
| -Oz | 188 B | 独立符号（**未内联**） |
| -O2 | 704 B | 无符号（全部内联） |

1000 颗/帧的循环里，每颗多一次函数调用、且没有循环不变量提升。

`build_firmware.py` 已加 `RR_HOT` 开关（默认空 = 维持现状，逐字节复现现镜像
4,971,092 B）。**打开后 DDR 5 MiB 窗口溢出 3.3 KB**（仅 foe_sim 一个文件），
所以必须先腾窗口（linker.ld 的 gchram 机制已有先例：`*visual.o(.ddr_bss)` 等）。

### 结论三：回退丢掉了元素表→硬件展开（M5）

同场景、同 1000 颗、同为 F-only 的 10-22 12:27 记录 vs 现在：

| | bullet= | foe= | fps |
|---|---:|---:|---:|
| 12:27（M5 前端在） | 1751 µs | 6745 µs | 51-56 |
| 现在（回退掉） | 5524-9181 µs | 725 µs | 48-50 |

CPU 逐颗绘制 0.9-1.75 µs/颗 → 5.5-9 µs/颗。

### 结论四：去 D 本身的直接代价在线段/三角形路径

`emit_line_fx` 每根线一次 32 轮软件 `rr_isqrt64` + 最多 4 次软件 64/32 除法
（原 `fsqrt.d`/`fdiv.d` 一条指令）；BML 的 mul/div 从一条 `fmul.d` 变成
128 位软件乘 + 128 轮长除。PERF 外围仍打 boss，boss 每帧画线段 ⇒ `boss≈7 ms`。

### 下一步（按性价比）

1. 腾 4-8 KB DDR 窗口 → 打开 `RR_HOT`（-O2 热文件）→ 同曲线 A/B；
2. 把 M5 元素表前端接回 PERF 场景；
3. 线段/BML 的 sqrt、div 用片上加速器替代（M4 既定路线）。

## R0 基线（2026-10-22 20:30，p50 口径）

镜像：`fb2a2ef` 之后重建的 `Built 4971092`（与板上一致，逐字节回读过）。

**A. PERF 16×16（`scripts/perf/auto_bench.py`，pat=1 螺旋，+50/60 帧标定）**

| 同屏弹数 | 650 | 750 | 950 | 1000 | 1250 | 1500 | 2000 |
|---|---:|---:|---:|---:|---:|---:|---:|
| fps | 59 | 58 | 56 | **55** | 50 | 43 | 31 |

FD 文档值（10-21，同一场景 16×16）：1000 颗 58 fps、2000 颗 43 fps
⇒ 1000 颗差 3 fps、2000 颗差 12 fps（**差距随弹数放大 = 逐颗成本**）。

**B. 普通关卡 stage 0（mode 0，118 个遥测帧，含一次 `r` 重开）**

帧时 `RRL total`：p50 **16,914 µs**、p90 20,369、p99 20,947（≈59 / 49 / 48 fps）。
（首帧 34.6 s 是启动初始化跨进第一帧的伪值，非卡死：`RR frame=1` 那条。）
弹数峰值 136（游戏自身降速把密度压在 ≤140），有碎片的遥测帧 65/118。

分段 p50：`boss 6862`、`engine 7687`、`hud 4158`、`ringwait 2731`、`foe 1095`、
`bullet 561`、`bg 234`、`frag 10`；`hud` 的 p90 已达 9,941、max 12,159。

⇒ 目标 B（普通关卡 50–60）现在的短板是 `boss`+`hud`，不是弹幕绘制；
目标 A（PERF 1000）的短板是 `bullet`+`engine`。两条目标共用 engine/hud，动它们对两边都生效。

## R1 前置发现：DDR 窗口只剩 768 B

`.ddr_bss` = 0x41d00（263 KB，其中 `hw.o` 的稀疏命令环 256 KB 不可动），
段尾 0x00cffd00，窗口上限 0x00d00000 ⇒ **可用余量 0x300 = 768 B**。
所以"整套 rrootage 开 -O2"（实测 +3,328 B）放不下；只能走
**按函数 `__attribute__((optimize("O2")))`**（`elem_draw` 单函数 -Oz 188 B → -O2 704 B），
或者先腾窗口（缩稀疏环 stride / 压资产），后者都涉及 RTL 或资产重烘。

## R1 结果：-O2 不是目标 A 的杠杆（负结果，已回退，2026-10-22 20:30）

按"先治标"做了两次 A/B，都不用猜：

1. **整文件 -O2**：+3,328 B，超过窗口余量 768 B ⇒ 放不下（不是不想做）。
2. **按函数** `__attribute__((optimize("O2")))` 只加 `elem_draw`：+360 B（放得下），
   并且 `sp_make_words_fx` 确实被内联（`nm` 里该符号消失）。
   板上 A/B（PERF 16×16、~1000 颗、同 pat）：

| 段 | -Oz（R0） | elem_draw@-O2 |
|---|---:|---:|
| `bullet` | 5,559 µs | 5,424 µs（−135 µs ≈ −2.4%） |
| `ringwait` | 5,674 µs | 6,200 µs |
| fps | 55 | 55 |

⇒ 单函数的调用/序言开销不是逐颗成本的主体；这与手册 §10 的结论一致
（每颗 ~999 拍主要是固定访存：15 次 flw + 44 次 lw）。
**已回退**（镜像恢复 `Built 4971092` / app 4,971,124 B，烧写回读一致）。

**修正一条旧认识**：§11 里"rr 改 -O2 使 call 999→825 拍"是**整文件**级别的收益，
不是单函数能拿到的；要拿它必须先腾 3.3 KB 窗口（相当于动稀疏命令环 stride 或压资产），
在 R4 的 RTL/资产改动之前不划算。所以 R1 的 -O2 分支**结案：暂不做**。

## 下一步（R2 的第一刀：先拆再改）

按手册 §9/§10 的方法，先把 PERF 每颗成本拆成三段，再决定改哪里：
1. **只提交不读**（现有探针 '7'）：分离"取数"与"环写"；
2. **只读不提交**（'n' nopush）：分离"环握手"；
3. **同 cell / 抽画**（'u' / '0'）：分离纹理与 cell 表访问。
目标：确认 5.4 µs/颗里"跨数组取数"占多少 —— 若 ≥2 µs，R2 的 16 B 紧凑记录才是正解；
若 <1 µs，说明钱花在引擎等待上，应直接跳到 R4 的读等待。

`hud` 段（普通关卡 p50 4.2 ms、PERF 最差 12.2 ms）留到 R2 之后单独做，它两边都受益。

## R2 归因发现：分段计时被"引擎背压"污染（2026-10-22 20:45）

用户口径调整：**以弹幕爆炸关卡为基准，先改正常关卡**。实测支持这个方向，但有一个必须先拆掉的地雷。

普通关卡 stage 0 稳态（136 颗以内）实测：

| 段 | p50 | 同期引擎事件 |
|---|---:|---|
| `boss` | 6.7–7.6 ms | `line=22 条/帧`、`sq=34`、`ec≈136` |
| `engine` | 7.0–8.1 ms | `[RREV1] busy/wall ≈ 65%` |
| `hud` | 3.0–3.2 ms | 只画血量条 + 两组数字 + 计时 |
| `foe` | 0.4–1.2 ms | |
| `bullet` | 0.2–0.7 ms | |

`boss` 7 ms 只对应 22 条线 + 34 个方块 + 2 个星 + 5 个 core cell —— 按 §10 的
单条线成本（~1300 拍 ≈ 13 µs）算不过 ~1 ms。`hud` 段只有十几个字形，也不可能是 3 ms。
⇒ 这两段里的绝大部分是**提交到环上时等引擎**（手册 §12.3 已写过：boss 段 5.9 ms 里
3.0 ms 是环停）。**谁能等到，谁的数字就大** —— 这正是"改了又转移"的产生机制。

因此 R2 的结论修正：
1. 段计时只能当"上界"，判定必须同时看 `total`（p50）和引擎 busy（`[RREV1] busy/wall`）；
2. 目标 B 的主刀不是弹幕绘制（0.2–0.7 ms），而是**引擎吞吐**（背景 4.9 ms + 精灵读等待）
   与 boss 线框/方块的真实工作量；
3. 用户判断"把正常关卡改好，测试模式自然好"在**共用部分**成立：
   engine / boss / hud / 线路径两边共用；不共用的是弹幕来源（BML vs 元素表）
   和引擎的逐精灵边际（1000 颗时才出现，正常关卡 ≤140 颗碰不到）。
   所以顺序改成：先啃共用段（引擎等待 + boss 线框 + HUD），再回头吃 PERF 的逐颗边际。

**下一动作**：给 `draw_boss_engine` 加一次性的跳过 A/B（临时诊断键），同时读
`[RREV1] busy`，把 boss 段的"真工作量 / 等待"分开；HUD 同样处理。
先分离，再改代码 —— 不再拿被污染的段数字当目标。

## 去浮点第 1 步：HUD 点阵字（2026-10-22 20:55，已上板）

口径更新（用户）：**能仿真的不上板；上板用最省的方式（只烧 app，不带 --configuration）**。

做法：`scripts/gen_letter_int.py` 把原版 `letterdata.h` 的 float 字形表换成十进制定点
（坐标 ×100、笔画 ×10000，×0.66/×0.6 在生成期乘好），`letter_sim.c` 全整数，
`draw2_sim.c` 拆出 `d2_box_core` 给 `d2_box`/`d2_box_i` 共用。

等价性（仿真，不上板）：`scripts/check_letter_int.py` 对
42 字形 × 笔画 × ltSize(2..20) × 4 方向 = **13,832 组**比对 float32 路径 → **0 处不同**。
关键坑：Q16 定点会让 `1.15*20=23` 变成 22（Q16 表示误差 + float32 乘积舍入回 23.0），
改用十进制定点后逐位一致。

软浮点：`letter_sim.c` 在 `-mabi=ilp32` 下 **0 个** `__mulsf3/__addsf3/__floatsisf`。
提交 `a78be61`；镜像 `Built 4971148`，app 4,971,180 B 已烧并回读一致。

## 去浮点路线（后续按此顺序，每步都有仿真门禁）

| 文件 | 软浮点调用点 | 主要来源 | 门禁 |
|---|---:|---|---|
| `letter_sim.c` | 79 → **0** | 字形表 + 常数乘法 | ✅ 13,832 组 0 差异 |
| `draw2_sim.c` | 272 | `w2sx/w2sy` 浮点映射、`d2_square` 8 次/调用、`emit_cell` 矩阵 | 主机 A/B（float vs Q16，允许 ±1px 并逐项列出） |
| `frame_sim.c` | 137 | boss 几何、背景、`SEC/SECU` 的 double、`QD` | 同上 |
| `foe_sim.c` | 58 | `foe_f_sqrt` 的 double、`rr_wide` 兜底 | 整数开方 vs double，误差 <1e-12 |
| 大厅/其它 | ~90 | 各游戏 | 冒烟 |

## 去浮点第 2 步：boss 线框/翼板（2026-10-22 21:20，已上板）

- `boss_sim.c`：新增 s16.16 世界坐标镜像 `qfp/qfex/qx/qy/qz`（建 boss 时从 Q16.48 右移
  32 位填一次），与原有 float 镜像并存。
- `draw2_sim.c`：新增 `w2s_ratio_q16/w2sx_q16/w2sy_q16`（入参已是 Q16.16，省掉每角
  两次浮点转换），以及 `d2_square_q`/`d2_line_q`/`d2_line_part_q`；浮点包装删掉
  （唯一调用者是 `#ifdef RR_BENCH_DRAW` 的基准块，已改整数版）。
- `frame_sim.c`：`draw_boss_engine` 同时算 float 与 Q16 端点，线/翼板走 `_q`；
  `draw_wing_engine`/`draw_ewing_engine` 改成纯整数（含 `sz` 也是 Q16）。

数值差异上界：坐标镜像 ≤1/65536 世界单位、乘法 ≤1 LSB Q16.16、映射 ≤1 LSB Q16 像素
⇒ 合计 < 0.01 像素；三角形光栅边缘理论上最多 1 px。
板上确认：boss 线框/翼板/爆炸显示与改前一致（`tmp/boss_q16_crop.png`），
`boss` 段仍在 7.2–7.3 ms（与改前相同 ⇒ 这段是等引擎，不是 CPU）。
镜像 `Built 4971820`、app 4,971,852 B 回读一致。

**空间告警**：DDR 窗口段尾 `0x00cffd00`，上限 `0x00d00000` ⇒ **只剩 768 B**，
加上 `.text` 与 `.ddr_bss` 之间 1,148 B 的对齐空隙，下一次代码增长很容易溢出。
去浮点的后续步骤应以"删浮点库"（切 `-march=rv32im` 后 libgcc 的 `__*sf3/__*df3`
不再被引用）来回补空间。

## 去浮点第 3 步：逐颗弹幕绘制（2026-10-22 21:30，已上板）

- `D2Cell` 增加 `inv_nom`（Q16 的 1/nominal，`d2_cache_cells` 算一次）：
  `sc_fix = mul16(sizeq, inv_nom)`，逐颗不再做 `size/nominal` 浮点除法。
- 新增 `emit_cell_ang_fx(...)`（入参 sc_fix），`1/scale` 只在 scale 变化时算一次；
  原 `emit_cell_ang` 退化成薄包装（极端缩放仍走 `emit_cell`），**不再有重复函数体**。
- 新增 `d2_shape_q(wxq, wyq, sizeq, ...)`：世界坐标与尺寸都是 s16.16。
  调用方（`frame_sim` 的 drawBullets、`gen_foe_soa` 的 CPU 回退路径）改成
  `(int64)x * 429497 >> 16`（= 65536/10000 的 Q16 倒数），x 用 1/10000 单位、
  size 用 `bsize >> 32`。
- 删除随之无用的 `d2_shape`/`d2_shape_dmg` 浮点包装。

结果：`draw2_sim` 的软浮点调用点 **272 → 229**（剩下的是 emit_cell 浮点矩阵、
d2_star/d2_shot/d2_ship_shape 的入参、背景/标题）。
镜像 `Built 4971692`（比上一步 **小** 128 B）、app 4,971,724 B 回读一致；
板上普通关卡弹幕/爆炸显示一致（`tmp/bullet_q16_crop.png`）。

## 去浮点第 4 步：boss 光晕/核心环（2026-10-22 21:35，已上板）

- `d2_star` → `d2_star_q`（世界坐标 s16.16、尺寸 s16.16，`scale=2*size/nominal` 用 `inv_nom`）；
  `d2_core` → `d2_core_q`（四个环的垂直偏移是常数，硬编码 Q16）。
- `draw_boss_engine` 里 bxw/byw、x1..z2、lx..ez 这些 float 端点全部删除，
  整个 boss 绘制（线/翼板/星/核心）现在只用整数。
- 校验：RRD 的 `sq=34 / line=22 / ec=136 / box=76` 与改前**完全一致** ⇒ 几何没变；
  `qd=0`（不再有 `QD()` 的浮点转换）。
- 镜像 `Built 4971164`（再小 528 B），app 4,971,196 B 回读一致。

## 去浮点第 5 步：foe 的 double/开方（2026-10-22 21:40，已上板）

- `foe_f_sqrt` 板端分支：double `sqrt` → **纯整数牛顿**（`rr_isqrt64` 起步 +
  两次 `rr_u128_div64` 修正，N = x<<48 用 128 位表示）。仍只在 createBoss 调用。
- `foe_deg_to_unit`/`_raw`：`(deg*1024)/360` 的 double → 先除 360 再乘 DIV、余数补偿，
  截断方向与 C 一致（360 是常数除数，编译成乘法）。
- 五个 `rr_wide`（板端 = double）用法换成已有的 `rr_mul_div`（128 位精确）。
- 结果：`foe_sim` 的软浮点符号 **11 → 6**；`frame_sim` 11 → 10（`foe_f_sqrt` 不再引进 double）。
- 镜像 `Built 4971996`、app 4,972,028 B 回读一致；DDR 窗口余量约 1.7 KB。

## 去浮点验收构建（`RR_SOFTFLOAT=1`）

`build_firmware.py` 新增环境开关：强制 `-march=rv32im -mabi=ilp32`，让编译器把每一处
残留浮点都暴露成软浮点符号。当前状态：链接仍**溢出 3,328 B**，各对象剩余符号引用：

| 对象 | 软浮点符号引用 |
|---|---:|
| `rr_foe_sim` | 6 |
| `rr_frame_sim` | 10 |
| `rr_draw2_sim` | 6 |
| `rr_player_sim` | 6 |
| `rr_shot_sim` | 4 |
| `rr_port` | 3 |

剩余来源（已定位）：`foe_sim` 的 `get_distance_float`/`bsize_f` 缓存；
`frame_sim` 的背景平面（`BgPlane`/`g_bg_ox`）、`qd_of`、`stageRank` 的 double；
`player_sim`/`shot_sim` 的 float 状态；`draw2` 的 `emit_cell` 浮点矩阵与
`d2_shot`；`rr_port` 的 float 打印。

## 去浮点第 6 步：碎片绘制 + 诊断基准（2026-10-22 21:50，已上板）

- `d2_frag` → `d2_frag_q`（世界坐标/宽度都是 s16.16，映射直接用 `w2sx_q16`）；
  `frame_sim` 的碎片循环去掉 4 次 `QD()` 浮点转换。
- `rr_port` 的 `d2_frag` 基准块（诊断用，但编进镜像）同步改整数：`x<<16`、`0.5`→32768。
- 顺手删掉 `gen_draw2_soa.py` 里已失效的碎片探针补丁块（源文件里的探针早已移除）。
- `rr_port` 软浮点符号 3 → 2；镜像 `Built 4971548`（再小 448 B），app 4,971,580 B 回读一致；
  板上 FPS 59、弹幕散射正常。

**软浮点验收构建仍溢出 3,328 B**，剩余符号：frame_sim 10 / foe_sim 6 / draw2 6 /
player_sim 6 / shot_sim 4 / rr_port 2。这些都在冷路径（背景每帧十几次、初始化、
IKA/GW 的自机弹、打印），只有 `qd_of` 曾是热路径 —— 已随碎片改整数移除。
⇒ 下一步要么把剩余 34 个点也转干净，要么砍 3.3 KB 让它们以软浮点形式留着。

## 去浮点第 7 步：弹幕尺寸/热视图去浮点（2026-10-22 22:05，已上板）

- `FoeHot.bsize_f`（float）→ `sizeq`（s16.16）；`DrawSpr.size`（float）→ `sizeq`；
  绘制走新增的 `sp_make_words_sq`（按 (size,cell) 8 项缓存 sc/inv，再调 `sp_make_words_fx`）。
- `foe_sim` 删除无人调用的 `get_distance_float`；PERF 弹生成的 `bsize_f` 改 `q8<<40`。
- 生成器同步：`hot_appearance` 与 PERF spawn 补丁改锚点（`bsize_f` 已不存在）。
- 板上：FPS 59、弹幕/爆炸正常；`Built 4971596`（比第 6 步 +48 B），app 4,971,628 B 回读一致。

**软浮点验收（`RR_SOFTFLOAT=1`）**：剩余符号引用 32，仍溢出 3,328 B。
分布：frame_sim 10（背景平面/qd_of/stageRank）、draw2 6（emit_cell 矩阵、d2_shot）、
player_sim 6、foe_sim 4、shot_sim 4、rr_port 2。

## 下一步的具体做法（已勘察，下一轮直接执行）

**frame_sim 的 10 个符号**
1. `QD`/`qd_of`：已经不剩调用点，直接删宏和函数（碎片路径已改 `d2_frag_q`）。
2. 非平铺背景分支：只由 `getenv("RR_BG_LINES")` 打开（调试用），板端恒为平铺 ⇒
   连 `getenv` 行一起删，`draw_background` 里那段 `cosf/sinf` 的逐线背景整段消失。
3. `stageRank`：`rank` 改用百分之一为单位的整数累加（0.1→10、步长 1.25→125），
   最后一次 `(int64)rank100 * 2^48 / 100`；只在换关调用。
4. `d2_bg_plane_tile` 改 Q16：角度入参直接是 1024 分度（现成的 `d2_cosi/d2_sini`，
   不再需要 theta_deg/π），`phx/phy/cell_w/cell_h` 收 s16.16；`kx=64/cellw`、
   `ky=32/cellh`、`1/s_`（s_ = D2_PX*0.6 常数）在入口各算一次整数除法；
   `m00..m11/u0/v0` 全用 `mul16`；`lrintf(x*65536)` 换成 `(x+32768)>>16`。
   `g_bg_uhalf/vhalf` 也改成 Q16 整数（只在这里写、`d2_bg3_submit` 里读）。
   **注意**：`g_bg_audit_desc` 的 dd[10..15] 会原样写进硬件 BG3 参数，没有任何
   独立期望值对拍，所以舍入从 `lrintf` 换成整数四舍五入不会触发审计失败；
   但要在板上确认背景网格仍然对齐（背景是整屏 tile，1 texel 误差肉眼可见）。

## 尝试：背景平面去浮点 —— 视觉回归，已回退（2026-10-22 22:45）

做法：`d2_bg_plane_tile` 改 Q16（角度直接用 1024 分度表、`kx=64/cellw` 等整数除法），
`BgPlane` 的 w/h/z/mx/my 改 s16.16、`d1` 保持整数。结果：**背景网格被整片旋转**。

已修对的两处：`inv_s` 应该是 `(1<<32)/s_q`（我一开始写成 `1<<48`）；`d1` 是 1024 分度
不能左移 16 位。修完后网格仍然是斜的 ⇒ 剩下的错误在 `u0/v0` 或矩阵项的定点尺度，
**没有逐值对拍就上板是错的**。已 `git checkout` 回退到 `1bf8bd9`（背景正确、boss/弹幕
整数化的版本），重建 `Built 4971596` 并回读一致。

教训（写进流程）：这类"定点换浮点"的变换，必须先用同一组输入打印
**旧 float 路径的 dd[10..15] 与新整数路径的 dd[10..15]** 逐值比较，通过再上板；
背景是整屏 tile，1 个 texel 的错都肉眼可见。

## 附带发现：去 FPU 的尺寸障碍已经消失

同一份源码在 `RR_SOFTFLOAT=1`（rv32im/ilp32）下现在能**链接通过**，`Built 4,963,804`，
比 F 构建还小 8 KB —— 说明"没有 F 也能装下"已经成立。
剩下的只是"零浮点纯度"：还有 30 个软浮点符号引用（frame_sim 8 / draw2 6 /
player_sim 6 / foe_sim 4 / shot_sim 4 / rr_port 2），全部在冷路径。

## 去浮点第 8 步：qd_of 删除 + stageRank 整数（2026-10-22 22:55，已上板）

- `qd_of`/`QD` 宏删除（碎片已改 `d2_frag_q`，已无调用点），`g_n_qd` 保留为兼容字段。
- `stageRank`：百分之一为单位的整数累加，`rank100 * 2^48 / 100`。
  离线逐个关卡比对（-1..40）：与原 `(double)rank * 2^48` 偏差 **0 处 >1 LSB**。
- 板上：背景网格正确、boss/弹幕/HUD/GAME OVER 文字都正常，FPS 59。
- `Built 4971580`（比上一步小 16 B），app 4,971,612 B 回读一致。

## 背景那次失败的确切原因（下一轮直接修）

`BgPlane` 的初始化列表多写了一个 `0`：结构体是
`{xn, yn, wq, hq, zq, mxq, myq, d1, cell, alpha}`，而那次写成了
`{8,16,3<<16,2<<16,-(10<<16), 0, 0, 3277, "line_bg0", 100}` —— `d1` 拿到 3277、
`mx/my` 都成了 0，于是平面被转了一个大角度且不滚动。正确值：

| 平面 | d1 | mx (Q16) | my (Q16) |
|---|---:|---:|---:|
| 0 | 0 | 0 | 3277 (0.05) |
| 1 | 32 | 2621 (0.04) | 3277 |
| 2 | 992 | -2621 | 3277 |

矩阵公式本身（`kx=(64<<32)/cellwq`、`inv_s=(1<<32)/s_q`、`m00..m11/u0/v0` 全 `mul16`）
已按此推导核对过；下轮按上表改正初始化，再按"先打印 dd[10..15] 对拍、后上板"的顺序做。

## 去浮点第 9 步：背景平面（修正版，已上板）

上次的根因是初始化列表多一个 `0`（`d1` 拿到 3277、`mx/my` 全 0），不是矩阵公式。
这次先做**离线逐值对拍**再上板：

| 平面 | 旧(float) dd[10..15] | 新(整数) dd[10..15] |
|---|---|---|
| d1=0 | 60324, 0, 0, -45243, -9619111, 10838700 | 60309, 0, 0, -45232, -9616672, 10836016 |
| d1=32 | 59165, -11769, -8827, -44374, -6665085, 12042301 | 59150, -11765, -8824, -44363, -6663546, 12039296 |
| d1=992 | 59165, 11769, 8827, -44374, -12202221, 9217819 | 59150, 11766, 8825, -44363, -12199157, 9215456 |

相对误差 ~2.5e-4（表量化 + Q16 舍入），折合背景网格偏移 < 0.001 texel。

落地：`BgPlane` 改 `{xn,yn,wq,hq,zq,mxq,myq,d1,cell,alpha}`，初始化按上表；
`bg_move`/`draw_background` 全整数；`d2_bg_plane_tile_q` 用 1024 分度表 +
`kx=(64<<32)/cellwq`、`inv_s=(1<<32)/s_q`、`m00..m11/u0/v0` 全 `mul16`；
删掉只被 `getenv("RR_BG_LINES")` 打开的非平铺逐线分支。
板上：网格横平竖直、FPS 59；`Built 4966024`，回读一致。
`RR_SOFTFLOAT=1`：`Built 4,963,820` 链接通过，剩余软浮点符号 **30**。

## 去浮点第 10 步：自机弹（shot_sim + d2_shot）全整数（2026-10-22 23:20）

- `Shot` 结构体：`float x,y,mx,my,d,width,height` → `int32_t xq,yq,mxq,myq,hq; int d(1024 分度)`。
- `addShot`/`moveShots` 全整数（`429497>>16` 换算、`sctbl*4096*256/10000` 算速度、`hq` 每帧 +13422）。
- `d2_shot` → `d2_shot_q(wxq,wyq,ang1024,color,hq)`，缩放走 `inv_nom`。
- 结果：`rr_shot_sim` 4→0、`rr_port` 2→0；总软浮点符号 **30 → 24**
  （frame_sim 8 / draw2 6 / player_sim 6 / foe_sim 4）。
- `RR_SOFTFLOAT=1` 构建 `Built 4,962,488` 链接通过；F 版 `Built 4,965,384`，已烧写回读一致。

## 回归：boss 翼板不显示（2026-10-22 23:40，处理中）

用户反馈：翼板的**逻辑存在**（打上去有反馈），但**画面上看不见**。

已做：把 `d2_square_q` 的内部恢复成原 float 实现（`d2_square_f`，逐字照抄
9d40325 之前的版本），`d2_square_q` 只负责 Q16→float 换算。
理由：`sq=34`（命令数正常）说明提交没丢，问题在坐标/矩阵；先排除我改的矩阵换算。
镜像 `Built 4965768` 已烧写。

**待用户确认**：翼板是否恢复。
若仍未恢复 ⇒ 说明问题不在 `d2_square`，而在上游：`bt->qfp/qx/qy/qz` 的 Q16.16 镜像
（`(int32_t)(x[m] >> 32)`）或 `szq = wing.size >> 32`。下一步用一次性探针打印
第一个翼板四边形的 12 个入参（Q16 与 float 两版）逐值对比。

### 翼板回归：恢复 float 实现后仍然不显示（2026-10-23）

用户确认：`2423446`（`d2_square_q` 内部恢复原 float 实现）烧上板后**翼板仍然不显示**。
⇒ 问题不在 `d2_square` 的矩阵换算，而在**上游入参**。

已核对的：
- `wing.size` 每帧由 `boss_prepare` 系函数写入（`crBpl/255` 或 `/128`，Q16.48），
  所以 `szq = size>>32` 应该是 ~65536，不是 0（否则 `szq<=65` 会提前 return）。
- `qfp/qx/qy/qz` 镜像是 `(int32_t)(x>>32)`，填充点在 `setBossTree`/`setBossWing`，
  与 float 镜像同一循环，左右两侧都写了。
- `sq=34` ⇒ 四边形命令确实在发（`g_n_sq++` 在 `if(!tri)` 之前），但可能**退化成零面积**：
  `emit_tri_i` 的 bbox ≤0 时直接返回，而 `g_n_sq` 早已加过 —— 与"看不见但逻辑在"吻合。

**下一步（需要新会话，本会话上下文已满）**：在 `draw_wing_engine` 里加一次性探针，打印
第一个翼板的 `szq`、`wingNum`、`qx/qy/qz[0][0..1]`、四角 Q16 值、以及 `d2_square_f`
里算出的 `vx[]/vy[]`；如果四角重合 ⇒ 就是 `qmul16(qx,szq)` 或 `szq` 为 0；
如果四角正常但 `emit_tri_i` 提前返回 ⇒ 看它内部的 `bw/bh` 判据（alpha=64 那条路径）。
