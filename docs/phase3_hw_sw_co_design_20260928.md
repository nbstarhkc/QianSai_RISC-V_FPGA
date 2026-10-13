# 第三期方向：软硬协同分工 + GPU 前端补全（2026-09-28）

参照：知乎 DBinary《从零开始制作一个属于你自己的GPU》（Zynq7020 + PainterEngine FPGA GPU），
https://zhuanlan.zhihu.com/p/714400366

## 0. 背景（为什么是现在）

满池（nf≈1000）整帧 45~80ms（逻辑步 ~20ms + 渲染命令组装 ~28ms + 引擎填充 ~14ms），
60fps 物理不可达。QSC1 已把弹幕解释下沉 FPGA（4.6→2.2ms），暴露的下一层瓶颈
在 CPU 侧：命令组装与池扫描。用户既定思路：**CPU 只做上层调度和关键决策，
数据面重活交给 FPGA 并行**。

## 1. 帖子 vs 我们的引擎（对照结论）

| 维度 | 帖子（Zynq/PainterEngine） | 我们（Efinix/自研引擎） | 结论 |
|---|---|---|---|
| 命令通道 | **每图元写 AXI-Lite 寄存器**（opcode+参数，16+16 个寄存器） | **DDR 描述符环 + 引擎 fetcher 自排水**（零逐批握手） | 我们领先：1000 弹/帧若走寄存器就是 1000 次总线往返（正是我们踩过的 APB 接口税坑）。**不要倒退** |
| 光栅化/混合 | Blender+Rasterizer 流水线，重心法，行块 FIFO | blit2 引擎（仿射/ADD-max 混合/四组行缓冲） | 同级；方法一致 |
| 帧缓冲输出 | VDMA 双缓冲 → HDMI | frame_pipeline 三缓冲 → 扫描输出 | 同级 |
| 顶点/几何展开 | CPU 做顶点变换，GPU 做片元（"顶点少，CPU 快 8 倍"） | **CPU 逐弹展开 80B 描述符（~28µs/弹）——缺失的正是这一层的硬件化** | **第三期主攻** |
| 异步模式 | 提到"发完 opcode 立即返回、下个事务前再等完成"是高效模式，但作者为免数据不一致没采用 | 环天然异步（drains itself, no per-batch kick/join） | 我们领先，保持 |
| 验证方法论 | 软渲染 golden reference + PX_GPU_ENABLE 宏切换，软硬结果一致 | A/B 臂 + HUBAUDIT 逐像素 + 抓帧比对 | 同一套纪律，沿用 |
| BRAM vs DDR 取舍 | Z-buffer 放 DDR 延迟太差 → 干脆不做；BRAM 只有 1MB | 教训直接适用：热状态进 BRAM，大块数据走 DDR 流 | 弹表 1024×32B≈32KB，BRAM 装得下 |
| 专用流水线思想 | "鸡蛋倒下楼"比喻 + 串行任务定制电路流水线 | 与 CFU/QSC1 实践一致 | 一致 |

**帖子可借鉴四点**：①功能模块按"行块流 + FIFO 跨时钟域"组织，读写重叠（我们行缓冲已有，
新前端沿用）；②**memcpy 式 DDR-DDR DMA 让 CPU 彻底旁路**（我们纹理上传已有，弹列表
照此办）；③软硬双路径逐像素一致作为验收铁律；④**DDR 随机访问是坑**——热状态
（弹表、碰撞对）放 BRAM，别学它的 Z-buffer 教训。

**帖子要避开的坑**：逐图元寄存器命令（大数量小图元场景 = 总线税灾难）；
同步空等 GPU 完成（浪费 CPU——它自己都承认是偷懒设计）。

## 2. 第三期路线图（按性价比排序）

### P1 弹渲染前端下沉（最大头，~20ms）
- CPU 每弹只写 ~16B 紧凑记录（x/y/角度 sctbl 下标/尺寸/弹型+色/标志）进
  **现有 DDR 环的新段**；引擎 fetcher 侧加"前端"：查 sctbl ROM（1024 项 sin/cos，
  小 BRAM）→ 生成现有 80B 仿射描述符 → 进现有光栅化。
- CPU 收益：~28µs/弹 → ~1-2µs/弹（写记录+flush），满池省 ~20ms。
- 风险低：不碰游戏逻辑，弹幕行为零改动；验收 = 抓帧逐字节比对（现成手段）。
- 接口纪律：CPU 侧只 flush 发布 + 状态经环回读，**不做热路径寄存器轮询**。

### P2 弹池与碰撞下沉（~10ms 量级）
- 弹表（位置/速度/存活位图）驻 **BRAM（~32KB）**，硬件搬移器每步流水线更新
  （foe_pipe 已有雏形——当年败在 APB 批量拷贝接口，重做时数据面走环/DMA，
  配置面走 APB，热结果经 CFU/环回读）。
- 自机碰撞（1000 弹 × swept test）天然并行 → 同一块 BRAM 上加碰撞比较单元。
- 验收：与 CPU 软移动逐帧逐弹 A/B（等价性要求与 QSC1 相同：位置/存活位图一致）。

### P0 池扫描软优化（半天，先做）
- foe 槽位用**空闲链表**替代线性扫描（slotscan ~6123/步）：分配 O(1)、
  释放回链。纯软件、零风险，先白拿 1-2ms。

### 不下沉（CPU 保留）
Boss AI / 状态机 / 计分 / 输入 / 音频触发 / 场景切换——串行规则逻辑，
CPU 干这个正合适（帖子同理："顶点少且有 FPU，CPU 算不亏"）。

## 3. 软硬协同分工准则（铁律，写进所有后续设计）

1. **CPU = 决策与编排，FPGA = 重复与并行**。串行规则留 CPU；同型重复 ≥ 几百次/帧
   的活才配硬件化。
2. **数据面不过寄存器**。批量结构化数据 = DDR 环/DMA；热路径标量 = CFU；
   APB/AXI-Lite 寄存器只做慢配置与门铃。接口税优先于运算核设计。
3. **热状态进 BRAM，大块数据流 DDR**。DDR 随机访问延迟是坑（帖子 Z-buffer 教训）。
4. **先软优化再硬下沉**（freelist/剔除/缓存布局），能软件解决的别花 RTL。
5. **每步 A/B 逐像素/逐弹等价验证**，软路径永远保留为 golden reference
   （帖子 PX_GPU_ENABLE 模式 = 我们的既有纪律）。
6. **异步发布、迟同步**：CPU 发完就回去干下一帧逻辑，完成状态经环/计数器迟到核对。

## 4. 终局判据

满池（nf≈1000）整帧 ≤16.7ms（P1 后 ~25ms → P2 后 ~12-15ms）→
**爆炸密度 60fps 满速满帧**，"弹多变慢/操控笨重"物理消失。
每阶段按本文档 §2 验收方式上板证明后才算交付。

---

## FEP2 实施规格（2026-09-28 深夜定稿，RTL 级证据齐备，待综合窗口执行）

### RTL 级证据（本轮实读）
- `rtl/foe_pipe.v`（198 行，FEP1）：搬移核心完整可用——7 库 M9K BRAM、积分、
  越界（pre-move 口径与 SW 一致）、ship AABB 早拒、1 记录 2-3 拍。
  **已被从 SoC 顶层移除**（ddr3_example_top.v:529 "Page 0x05 ... (was foe_pipe)"，
  现为 QMTH）——上次 A/B 测的是旧位流，"APB bulk copy 更差"的结论仍成立但
  对象已不在位流里。
- 病根 = **接口**：APB 单字门，每步 ~14000 次往返（7 字 × 1024 记录 × 写+读），
  核心比门快 ~1000×。与 SPC1 geom_hw（12 次 CFU/弹）、ring_flush_all 全量死等
  同属"接口税"家族。
- `axi_read_mux` DEPTH=4 只挂了 3 客户端（a=blitter 4B 窄、b=scanout 16B、
  c=fetch 16B），**OW=2 位天然支持第 4 客户端**；写通路走 blit_queue→
  axi_bridge_128（引擎写帧缓冲的既有路径）。

### FEP2 设计（数据面零寄存器）
**SoA 平面表**（DDR arena，4KB/平面 × 7）：x/y/mx/my/flg/px/py 各 1024×4B。
CPU 职责：spawn/remove/事件改写时更新平面（增量），每步前写 mx/my 变化者；
绘制列表/碰撞副作用直接顺序读平面（缓存友好，零新接口）。
**foe_pipe_axi.v**（新模块，~250 行）：
- AXI 读客户端（挂 read_mux 客户端 'd'，4B 窄拍与 blitter 同款）：每记录
  读 x/mx/my/y/flg 5 拍 → 积分（复用 FEP1 的 nx/ny/oob/hit 组合逻辑，4 份并行
  吃 16B 拍可后置）→ **AXI 写主**（克隆 axi_bridge_128 的 AW/W/B 握手）写回
  x/px/py/flg 平面（4 写拍）；
- APB 页只留配置/门铃：signature "FEP2"、tbl_base、ship_x/y、hit_w、bound_x/y、
  nrec(10b)、start、status(done/hit_count)。**数据面零 APB**（铁律 2）。
- 顶层改动三处：read_mux 加客户端 'd'（OW 已 2 位）、写仲裁（借
  axi_bridge_128 模式）、顶层实例化 + 约束。位流重综合一次（30-90min）。

### 每步预算（FEP2 后）
mv 4.9ms/步 → **~0.3-0.6ms/步**（7000 拍 AXI @ 窄拍 + 积分）；帧 −12~14ms。
配合 P1 中段细分与 P3 ctx 终止跳过，满池 60fps 进入可达范围。

### 执行 runbook（下一轮，一次综合窗口）
1. 写 rtl/foe_pipe_axi.v（本规格可直接翻译）；
2. ddr3_example_top.v：read_mux 客户端 'd' + 写仲裁 + 实例化 + APB 页译码
   （0x05 与 QMTH 共存或换页——注意别破五个游戏）；
3. firmware：平面表 arena 分配 + 增量维护 + g_foe_pipe=2 分支（FEP1 对照臂保留）;
4. `scripts/build_fpga.cmd` 综合 → JTAG 载位流 → A/B：g_foe_pipe=0/2 逐弹
   位置/存活/命中位图等价 + RRFT mv 分项对照；
5. 通过后固化（--configuration）+ 冷启动。

### FEP2 进度（2026-09-28 深夜二轮）
- ✅ **rtl/foe_pipe_axi.v 已写出**（完整模块）：AXI 读客户端（客户端 'd' 契约：
  单拍窄 burst、同拍链发下一字段、d_valid 持稳换址）+ 7 库 BRAM（FEP1 语义逐位
  复用：pre-move oob、hit 早拒不移除、xReverse 归 CPU）+ APB 门（配置/门铃/
  流式回读）。F_MOVE 一拍完成积分+写回。
- ⏳ 待做（一次综合窗口）：axi_read_mux 加客户端 'd'（仲裁体已读透：pick 链、
  sel_valid、m_* 选择、d_ready/d_rvalid 各一行，OW=2 位天然支持）；顶层
  ddr3_example_top.v 实例化 + APB 页译码（0x05 现被 QMTH 占用，换页或扩展）；
  firmware 平面表增量维护 + g_foe_pipe=2 分支；build_fpga 综合 → JTAG A/B。
- 已知 v1 取舍：回读仍走 APB 流端口（~1.8ms/步），写主（平面直接写回 DDR）
  是 v2；mv 4.9→~3ms/步（v1）/ ~0.5ms/步（v2）。

## 4. P1-boss：boss 几何前端（2026-09-29 定案，phase3 缺失层的第一个客户）

### 修正后的满池账（FEP2 写回上线后实测，33.3ms/帧 = 30fps）
| 块 | µs/帧 | 性质 |
|---|---|---|
| 引擎忙 + 等 ring | 8348+3772=12120 | FPGA 填充吞吐（与 CPU 重叠） |
| boss 命令组装 | 7343 | **纯 CPU，本项目标** |
| FEP2 读回脚手架（logic 相） | ~4300 | CPU 侧压缩，非本项 |
| bullet+hud+bg | ~4300 | 小项 |

注：RRP 的 `foe=` 是逻辑相 foe_move_all（与 RRL logic≈相等），不是渲染段——
此前误归因渲染，已修正。RRP[0..6]=frame_sim 的 SEC(0..6) 渲染节。

### 为什么 boss 是前端的第一客户
- 形状树（bossShape.tree：部件锚点 fp、翼方向 fx/fy/fz、wingNum、端点 epNum）
  **每关静态**；每帧只有全局参数：boss.x/y、r/g/b（受击闪色）、cnt（自转）、
  逐翼 size（qd_of(wing[j].size)）、diffuse。
- 现在每帧重走整棵树：112 个三角（emit_tri_i：1 次 64/32 除法求逆 + 4 角 bbox
  + 裁剪 + rr_submit_affine）+ ~100 条骨架线（emit_line_c：投影+分割）+ 星/核。
  7.3ms 全是"静态形状 × 动画参数"的重复展开。
- 56 次 d2_square 的 cell 查找已缓存（g_tri_c），剩余成本在逐三角定点数学与
  ring 提交——正是硬件展开单元的靶心。

### 数据面 ABI（先定契约，CPU 参考展开先行，RTL 展开随后——同 ABI）
- **每关一次（stage load）**：形状记录流写 DDR——per 部件：
  {type(line/wing/ewing/star), 锚点 fp(j) 相对 boss 中心（Q16 定点，z 分离）,
  翼方向 fx/fy（定点）、wingNum、epNum、diffuse0}；骨架线段表（fp 相邻对）。
- **每帧一次**：全局参数包 {boss.x/y（定点）、r/g/b、cnt、逐翼 size[]、state}——
  几十字节，经现有 DDR 环新段（memcpy 式，CPU 彻底旁路）。
- **展开侧**：投影 w2sx/w2sy 的 z 缩放对静态 z 是每部件常数 → 记录里预乘；
  三角逆矩阵的 1/det 在 RTL 用迭代除法（112 三角 × ~32 拍 ≈ 3.6k 拍，相对
  16.7ms=1.67M 拍可忽略）；输出直接走现有 rr_submit_affine 描述符格式。
- **验收**：CPU 定点参考展开先行（golden）→ RTL 展开逐位比对 → 抓帧；
  软路径保留 'b' 键 A/B（沿用既有纪律）。

### 收益与顺序
- boss 7.3ms → 预期 <1ms（CPU 只写全局参数包）；渲染组装 11.7 → ~5ms。
- 实施顺序：①固件记录写入器 + 定点参考展开（本轮设计，下个工作块实现，
  纯固件即可先拿 2-3ms——浮点/查表/分支消除）；②fetcher 前端 RTL（真"搬
  FPGA"，同 ABI 无缝切换）；③A/B 固化。
- GPU 化对齐：记录 ABI 就是未来 kernel 的输入面；展开单元是第一个"可编程
  前端"固化点。引擎 2px/clk（内存系统层）与本项正交，按上一节顺序在后。

## 5. 前端搬运总规范（2026-09-29 定案：整条组装侧下机的执行蓝图）

### 架构决策（侦察收口）
- **前端不碰引擎**：独立展开单元，读 CPU 写的"帧记录流"（DDR），展开成现有
  20 字描述符写回 blit2 环；引擎零改动。CPU 路径保留按键 A/B（逐帧切换）。
- **不新增总线客户端**：前端与 FEP2 分属渲染相/逻辑相，两个相位复用器共享
  现有 读客户端 d（axi_read_mux 前）与 写客户端 B（axi_write_arb 前）；
  已验证的仲裁器/复用器不动。
- **环槽协议**：CPU 经 APB 给前端 ring 基址+槽号；前端顺序填 n 条描述符、
  上报计数；CPU 推进 desc_count 并敲门铃 —— 槽位管理留在 CPU（现有簿记不变）。

### 关键事实（本轮侦察）
- 全部图元（线/翼/星/核/bullet/实心块）最终都汇入 rr_submit_affine —— 唯一环
  格式 = 20 字描述符（s[0]=4 AFFINE / BL2_SOLID 等，见 rr_port.c 影子环）。
- rr_submit_affine 的 640x480→480x360 适配（scale_edge + UV 修正 + du/dv/ru/rv
  的 rr_div3）**全是整数** —— RTL 逐位复刻；唯一非逐位接缝 = d2 浮点投影
  （w2sx/w2sy）定点化（亚像素差异，抓帧验收）。
- **bullet 投影 z=0**：f(z)=1，纯缩放偏移无除法；角度 = 1024 档整数查表；
  cell = 8 弹型 × 4 色 = 32 项 ROM（addr/w/h/ax/ay/nominal）；每弹 1 次除法
  （size/nominal）。d2_shape 数学全量已读（draw2_sim.c:1292）。
- boss 内部剖析（初步，待复测）：翼板三角仅 ~19%（1.44ms），骨架线段+星光+
  核心 ~81%（6.0ms）—— 线段 LINE_SPLIT 每段一描述符是量大户。

### 帧记录流布局（DDR，CPU 每帧顺序写，前端流式取）
```
[FRAME] magic,nrec,nbullet,nglyph,boss_params{...}   ← 帧头
[BULLET × n] = 现有 RrDrawEnt 20B（P1a 列表原地复用，指针直发！）
[GLYPH × m] {char_idx, x, y, size, color}            ← 字形笔画表 APB 预载
[BOSS] 形状 = BRAM（每关 APB 写入）；每帧参数在 FRAME 头（x/y/rgb/cnt/state/size[]）
[END]
```
CPU 每帧写量 ≈ 21.5KB 顺序存（draw list 本来就写）+ 帧头 ≈ **0.5ms（vs 16.3ms）**。

### 展开单元 RTL（rtl/d2_frontend.v，新模块）
- 记录取数：相位复用读客户端（流式，顺序突发）
- bullet 通路：投影(2 乘) → 角度 LUT + sctbl BRAM(1024×sin/cos) → cell ROM(32)
  → 1 除法 → emit_cell_ang 定点式 → 适配层(逐位复刻) → 20 字描述符 → 环写
- boss 通路：形状 BRAM（每关 APB 写入）+ 帧参数 → 线（解析逆矩阵 1 开方 3 除
  + LINE_SPLIT 分段）/翼（4 角投影含 2 次动画 z 除法 + 2 三角设置）/星/核
- glyph 通路：笔画表 BRAM（letterdata 定点化，APB boot 写入）→ 16 笔画实心块
- 除法单元：迭代恢复式 32/16（112+ 次/帧 × ~32 拍 ≈ 可忽略）
- 环写：相位复用写客户端 B → axi_write_arb → io_ddrMasters_0

### 验收协议
- 软路径保留（'b' 类键逐帧切换 CPU 组装 vs 前端）→ 抓帧比对（亚像素边缘差
  可接受，结构性伪影零容忍）；RRP 分节对照（boss/bullet/hud → ~0）。
- 分阶段交付（每阶段独立烧写+A/B）：
  ① bullet 切片（通路全链贯通：取数→展开→适配→环写→引擎渲染）——2.1ms→~0
  ② boss 记录类型（线/翼/星/核）——7.3ms→<1ms
  ③ glyph 记录类型——2.0ms→<0.5ms；组装侧 16.3ms 全下机，渲染相引擎封顶

## 6. 西瓜：CPU 每帧把池子扫了 ~7000 次（2026-09-29 定案）

### 实测账（满池 ~1010 弹，pipe2+分块读后 total 65.5ms）
| CPU 遍历 | 次数/帧 | 耗时 | 备注 |
|---|---:|---:|---|
| 读回循环（4 页 × 3 步 × 256） | 3072 槽 | **9.1ms** | rb；已用分块读消掉别名税 |
| bml/命令循环（3 步 × 1024） | 3072 槽 | **8.3ms** | QSC1 每步 5 次硬件仪式的脚手架 |
| 绘制列表构建（1 帧 × 1024） | 1024 槽 | ~5ms | 含 atan2 + 224B 结构体随机读 |
| 渲染组装 boss+bullet+hud | 逐图元 | **11.3ms** | 前端的目标 |
| 引擎填充 + 等环 | — | ~17ms | 硬件；**正常游玩时这是最大单块** |

### 结论
**CPU 每帧对池子做 ~7000 次带结构体访问的遍历**，这才是西瓜——不是让遍历更快
（芝麻），而是让遍历消失。FEP2 只搬走了其中最便宜的算术部分（算术本来就被访存
延迟盖住），所以看起来白干。

### 方案（按收益）
1. **FEP2 直接产出绘制记录**（消掉 rb + 列表构建 ≈ 14ms）：FEP2 手里有 x/y/mx/my，
   可自己算 sx/sy（定点）与方向角 d（get_deg 同式：1 除法 + 表）；cnt 由硬件
   每步 +1；bsize_f/bshape/color 在发弹时静态写进平面表扩展字段。CPU 改为顺序
   读一份紧凑记录表（16B/弹，cache 友好），不再碰 224B 结构体。
2. **前端展开单元**（消掉 11.3ms 组装）：消费上面的紧凑记录 → 20B 描述符（第 5 节）。
3. **bml 脚手架**（8.3ms）：合并进读回遍历 + 降低 QSC1 每步 5 次仪式的成本。
4. **引擎吞吐**（正常游玩的最大单块）：2px/clk 写通路（内存系统层）。

顺序：1 → 2 → 3，第 4 项独立并行（RTL，需 P&R 窗口）。

## 7. boss 前端 ABI（2026-09-29 定案，第 5 节的第一个落地对象）

### 静态形状（每关/每次换弹幕写一次，CPU → DDR，前端流式读）
源结构：`BossTree tree[BATTERY_GROUP_MAX]`，每棵：
```
{ posNum, epNum, diffuse,
  fp[posNum][3],              // 骨架点（已含 boss 中心偏移前的相对坐标，Q16.16 定点）
  fex[epNum][3],              // 端点
  wing[posNum-1]{ fx[2][2], fy[2][2], fz[2][2], wingNum, size },
  eWing[epNum]{ fx[2][2], fy[2][2], fz[2][2], wingNum, size } }
```
记录流布局（4B 对齐，前端按 type 流式解析）：
```
[SHAPE_HEAD] magic, ntree
[TREE] ntree × { posNum, epNum, diffuse, wingNum[], eWingNum[], size[] ... }
[PTS]  fp/fex 定点数组
[WING] 翼方向 fx/fy/fz 定点数组
```

### 每帧参数包（几十字节，CPU 每帧写一次，走现有环或 APB）
```
{ boss.x, boss.y (int32, 游戏单位), r,g,b, cnt, state, stateCnt,
  shield, wd, cwd,                       // HUD 用（留在 CPU 侧更省事）
  wingSize[posNum-1], eWingSize[epNum] } // qd_of(wing[j].size) 每帧值
```

### 前端展开（rtl/d2_frontend.v 的 boss 通路）
```
对每棵树 t、每段 j：
  x1 = bxw + fp[j][0]; y1 = byw - fp[j][1]; z1 = fp[j][2]      // bxw= boss.x/RATIO
  x2 = bxw + fp[j+1][0]; ...                                    // 定点加减
  emit_line(x1,y1,z1, x2,y2,z2)                                 // 含 LINE_SPLIT 分段
  if state∈{ATTACKING,LAST_ATTACK,DESTROIED}: draw_wing(j, size[j])
  端点：emit_line(lx,ly,lz, fex[j]) + draw_ewing(j)
  星/核：diffuse>0 → d2_star ×2；d2_core 按 cnt 自转
```
关键：`w2sx/w2sy` 的 z 缩放 `15/(15-z)` 对静态 z 是**每段常数** → 记录里预乘；
`emit_tri_i` 的 1/det 用迭代除法（112 次 × ~32 拍 ≈ 3.6k 拍，相对 1.67M 拍/帧可忽略）；
LINE_SPLIT 的段数由前端算（一条长线 → 多段），这正是现在 CPU 最贵的地方。

### 验收
CPU 侧先写一份**定点参考展开器**（与前端同式），与现有浮点路径抓帧比对；
然后前端 RTL 与参考逐位比对；软路径保留按键 A/B。
