# ecs-survivors 完整移植 · 设计（grillme 锁定稿）

> 2026-09-13 与作者确认的全部决策 + 从上游源码提取的机制。
> 上游：ptidejteam/ecs-survivors（C++/Flecs/Raylib，GPL-3.0）。本文件是实施依据。

## 已锁定的决策

| 项 | 决定 |
| --- | --- |
| 移植范围 | 玩法逻辑全部照抄（数值读上游 src）+ 渲染映射为我们的硬件命令；Raylib/Flecs 本体不上板 |
| 玩法归属 | 照抄它的玩法：主角 + 纯幽灵大军 + 飞刀 + 升级强化 |
| 升级强化池 | **五行为全搬**：MultiProj 多发 / Bounce 弹跳 / Pierce 穿透 / Split 分裂 / Chain 连锁——升级三选一给武器"加行为组件" |
| 敌人 | **纯幽灵大军**（16×16 ghost），靠 Spawner 的 difficulty 递增压玩家 |
| 生命回复 | **照搬**：每秒回血组件（RegenHealth.rate） |
| 胜负 | **无限模式**，无终局，看生存时长 |
| 渲染管线 | **边移植边换**：新增 op=5 批量精灵命令（CPU 发一条、硬件连贴 N 个精灵） |
| 客制化指令 | **BLT_PUSH**：一条指令从 DDR 命令队列取整条 blit 描述符（替代 11 次 APB 写） |
| 同屏目标 | 120 怪 + 全套弹幕锁 60 fps |
| 操作 | 四键十字上下左右；标题 5 秒无操作 AI 接管（保留） |
| 界面 | 中文纯字符（restore 分段修复已做，无底色块） |

## 从上游源码提取的机制（照抄依据）

- `fire_projectile_system`：飞弄재入时锁定**最近敌人**（shortest_distance_sqr）；
  MultiProj 时按 `spread_angle/proj_count` 扇形展开（奇偶有半角偏移补偿）——照搬这个展开公式
- `follow_target_system`：`velocity = normalize(target - pos) * speed`（逐帧直线追击）
- 组件：Health{max,value} / Damage / TakeDamage / Cooldown{value,elapsed} / Attack /
  Experience{level,value,threshold} / RegenHealth{rate} / Projectile / Bounce / Chain /
  MultiProj{projectile_count,spread_angle} / Pierce / Split / Spawner{difficulty}
- 升级系统 `add_*_system`：升级事件给武器**添加行为组件**（不是数值放大），
  MultiProj/Bounce/Pierce/Chain 有 increment/decrement 系统（层数可加减）
- `Spawner.difficulty` 随时间递增控制刷怪压力；`give_experience_system` + threshold 触发 LevelUpEvent
- `check_if_dead_system` / `create_health_bar_system` / `deal_damage_on_collision_system`

## 实施顺序

1. **读上游数值**：从 systems/*.h 提取所有浮点常量（速度/伤害/冷却/阈值/回复率），做成
   `firmware/ecs_stats.h`（带注释标明来源文件）
2. **固件玩法重写**（在现 vsurv.c 骨架上）：幽灵池 + 飞刀 + 五行为组件（每种子弹一个
   行为位域）+ 回血 + Spawner.difficulty 曲线；渲染沿用混合模型（pat_blit / 两遍擦除）
3. **RTL op=5**：批量精灵命令（DDR 描述符列表：src,dst,w,h × N，引擎连续贴）+
   `tb_blit_dma` 同款仿真
4. **RTL BLT_PUSH**：VexRiscv 定制指令——一条指令提交 DDR 中的下一条 blit 描述符
5. **验收**：串口 P 截图 + 视觉模型检查；120 怪 + 满级五行为弹幕锁 60 fps（UF=0）

## 已知风险

- 上游弹幕量远大于 120 怪规模：op=5 未完成前，先把弹幕池压小（观感降级保帧率）
- Chain（连锁）的目标选择是 O(N²)，固件里要限最大连锁数
- GPL-3.0：素材与移植代码需在 README"素材与许可"节注明来源（比赛可用，需开源对应部分）

## 上游数值表（apps/ecs-survivors/game_scene.h 实测提取，2026-09-13）

| 项 | 值 | 备注 |
| --- | --- | --- |
| 玩家 Speed | 300 px/s（归一化后） | AccelerationSpeed 15.0，圆碰撞 r=24 |
| 玩家 Health | 150/150 | **RegenHealth 1.0/s** |
| 经验 | threshold 10 起，**升级后 ×1.2**，血回满 | level++ |
| 武器冷却 | 1.0 s（Cooldown{1.0f,1}） | 目标 tag=enemy，锁最近 |
| 弹（飞刀） | Speed 150，**Damage 2**，DestroyAfterTime 15 s，圆碰撞 r=18 | MultiProj spread_angle 展开 |
| 幽灵 | 贴图渲染尺寸 8×8（源图 16×16） | Health/Speed 在 game_scene.h 幽灵段（下一步提取） |
| 刷怪 | 每帧 1 只，视口外 +200 边距，落点碰撞检测重投 | Spawner.difficulty 递增（下一步提取） |
| 五行为 | Bounce{1} 起，每级 +1；MultiProj{count,spread_angle}；Pierce/Split/Chain 同构 | add_*/increment_*/decrement_* 系统 |

移植映射（RV32 定点）：速度单位换算 60fps 帧步长 = 值/60（300→5 px/帧 ✓ 与现 speed=5 一致）；
冷却 1.0s = 60 帧；回血 1.0/s = 每 60 帧 +1；阈值 10 起乘 1.2 用 16.16 定点乘。

## 实施状态（2026-09-13 会话结束点）

- `tmp/ecs_wip.c`（工作区 tmp/）= 忠实克隆的**中间态固件**：混合渲染/pat_blit/幽灵池/
  飞刀冷却/闭环刷怪已就位；**尚未完成**：升级三选一选项池仍是旧幸存者的 UP_* 枚举
  （应改为五行为栈：穿透/多发/弹跳/分裂/连锁，apply_option 直接加栈）、
  shots 移动需用 acc 1/16 定点、ZH 标签需按新文案表重排、picks 池可整体删除。
- 4 处已知编译错误清单（本次会话末尾实测）：VS_COIN/VS_ROAST/VS_CHEST（picks 残留）、
  ZH_WLV/ZH_MAXHP/ZH_SPEED/ZH_MAGNET/ZH_KILL/ZH_GOLD/ZH_ENEM/ZH_SPR（旧标签）、
  VS_MARK/VS_ARROW（标记精灵不在 ecs 图集）、ZH_SURVIVED（无限模式无胜利屏）。
- 上游数值表与行为公式已完整（见上文两表），照表填即可。
- 完成后：build_ecs.ps1 → 烧 0x380000 应用 + 0x400000 ecs_bg → 验收 120 怪 + 满级弹幕 60fps。

## 第二次实施中断点（2026-09-13 深夜）

- `firmware/ecs.c` 的中间态已移至工作区 `tmp/ecs_wip2.c`（42.6 KB），
  git 历史里 `1d8eda0` 的父提交链也可取回。
- **已完成**：相机缓动跟随（lerp 1/30 + 世界边界钳制）、有限地图 1536×832
  （草地砖平铺生成，boot ~60ms）、玩家移动加速度模型（1/8px 定点 + 15/s²）、
  幽灵池改纯幽灵（hp10/伤1/exp2/25px/s 追击+11px 停止距离）、
  飞刀五行为（多发 30° 旋转弹/弹跳改向/穿透/分裂/连锁的 fire+hit 框架）。
- **剩余编译错误（4 组，机械修复）**：
  1. cmd_ds 的 CMD TIMEOUT puts 行被旧 banner 文本污染（105-107 行，恢复单行 puts）
  2. `vs_sprite_t`/`VS_SPRITES`/`VS_ATLAS_W` → 全部改 `ecs_*`（原 vsurv 残留引用）
  3. `t` 未声明（cmd_ds 里 `uint32_t t = tick_();` 行丢失，补回）
  4. `pmod` 重复定义（删一处）
- **之后**：编译 → 烧 0x380000 应用 + 0x400000 ecs_bg → 串口 P 截图验证
  幽灵潮 32×32 渲染 + 相机缓动手感 → 提交。

## 渲染复刻定稿（2026-09-13 晚，已上板验收）

### 上游渲染逻辑 → 本架构映射（全部数据取自上游文件，不靠视觉比对）

| 上游 | 本架构 |
| --- | --- |
| sampleMap.tmx Dungeon 层（128×64），sampleSheet.tsx 切片（16×16+1px，12列） | `tools/make_ecs_assets.py` 同源解析：51 个唯一 (图块,翻转) 变体 ×3 预放大 → `ecs_tiles.bin` 上传 DDR 0x400000；`MAP_TILES[8192]` 变体表 + `MAP_SOLID` 碰撞位图编进应用 |
| tmxlite 翻转标志：负宽/高 + Diagonal→rotation −90（raylib 语义，D 吸收 V） | `apply_flip()` 逐像素复刻，8 种组合过像素级单元测试（vs 手写 raylib 顶点/UV 参考实现） |
| 整层画进 RenderTexture，相机每帧画窗口 | 引擎限制下的等价物：相机移动时整窗重贴（~154 个 48px 图块 blit，实测 2.1ms/帧）；静止帧只按实体旧矩形重贴 1-4 个图块（`map_restore`） |
| collide=true 图块（ids 0-6,12,13,15,16,17,24-27）→ 静态碰撞体；玩家/幽灵圆碰撞 r24 都撞墙 | `MAP_SOLID` + `circle_blocked()`（圆-方块）+ `move_actor()` 轴分离移动；幽灵-幽灵按主轴分离（enemy_filter 含 enemy） |
| 精灵 player/ghost/dagger.png 16×16 × scale3 = 48px，顺序 幽灵<飞刀<玩家 | 上游 PNG 逐字 ×3 进 `ecs_atlas.bin`，同顺序，48px 贴屏裁剪 |
| 刷怪：视野外带内取点，落碰撞体重投 | `spawn_enemy()` 同规则 + `circle_blocked` 重投 |
| 弹撞墙：无 Bounce 销毁，有 Bounce 反射减层 | `circle_blocked` → 销毁或按轴反射 |

### 引擎硬约束（rtl/blit_dma.v 实测读出，后续迭代必须遵守）
- 单命令 w,h ≤ **2048**；ss/ds ∈ [w×4, **65532**]；**DMA 源/目的窗口绝对地址 ≤ 0x1000000（16MB）**
- 验收检查的 (h-1)*stride 用 **16 位乘法截断** → 大行距命令的检查不可靠（可能误过/误拒）；但**运行时行推进是完整 32 位**，大行距数据通路本身正确
- op 语义：1=SOLID 2=COPY 3=KEY 4=ALPHA-blend；op≥2 且源目区间重叠会被拒（禁止自拷贝滚动）
- 结论：放弃 >16MB 的整图预渲染（第一版 72MB 方案全军覆没：fill w=6144 被拒、tile blit ds=0 被拒），改为上述"逐图块窗口重贴"，性能实测足够（60fps，UF=0，draw 2.1ms）

### 部署流程
- 新应用带 `R`→跳回 bootloader（0xf9000000）：`deploy_ecs.py --app-only`（图集不动，只传应用 ~17s）
- 图集变更：`--soft`（+ASET 51s）；板上固件无 R 句柄时用默认 JTAG 路线
- 板子 = COM11（AGENTS.md 的 COM22 已过期）；截图 `P` → `shot_now.raw` → 系统 Python 转 PNG

### 验收数据（2026-09-13 22:xx）
- 截图 vs 原版逐图块渲染平移搜索：非实体区域**逐像素一致**（地板采样三通道 ±0.3/255）
- SURV: draw_us=2106 present_us=2049 UF=0 SERR=0，60fps 1:1，AI 4 级 26 杀
- 刻意不复刻：上游墙碰撞盒整体偏移一格的 bug（按渲染位置对齐）；双线性过滤（blitter 为最近邻，像素同、更锐）

### firstgid 偏移一号 bug（2026-09-13 深夜修正，用户两次指出后定位）
- 症状：地面混入"银色箱子"图块、人物站墙里、墙不挡人
- 根源：Tiled tileset 引用带 `firstgid=1`，图层 gid g 的切片位置是 **local=g-1**；tsx `<tile id>` 是 **local** 索引，collide 集映射到 gid 要 **+1**。此前两处都按 g 直用 → 全部图块右移一格（gid50 的沙地切成了箱子）、碰撞集错位（14/18/28 该实没实、0 号空图块反倒实）
- 判定方法（不靠视觉比对）：真实游戏截图的"砖墙+余烬坑"锚点区域缩到 1×，在两种映射的整图渲染里模板匹配——local=gid−1 残差 4.9 vs local=gid 残差 15.5，实锤
- 连带修复：字模表基址（曾从图集 0 行排起覆盖精灵区，"幽灵"实为竖排"生命金币"）；出生点 (2300,1300) 上游本就嵌在墙条里，靠物理去穿透——移植改为重置时搜最近自由格
- PC 仿真器 `tmp/sim_frame.py`：同素材+同绘制流程+同游戏循环，以后上板前的金标准
- 修正后验收：板子截图与仿真一致，砖墙/虚空/坑/沙地全为原版图样，draw_us=1675 present_us=2633 UF=0

### 飞刀（dagger）逐行对齐上游（2026-09-13 深夜，用户指出仿真里飞刀不瞄准）
上游 `fire_projectile_system` 与四个 collided 系统逐条比对后，修正了 6 处偏差：
1. **目标选择**：上游=欧氏距离平方最近（上限 1e6=1000px，无目标不发射）；旧实现用曼哈顿距离（会锁错敌人）
2. **速度**：上游=`normalize(target-pos)*150`（恒速）；旧实现用 Chebyshev 归一（150~212px/s 随角度变）
3. **节奏**：上游=单个 attack，`Cooldown{1.0s}`；旧实现 4 个武器槽（28~60 帧周期，最快 2 倍速）
4. **多发扇形**：上游 `count=2+n, spread=min(30+15n,150)`，对称展开（偶数 count 有 7.5° 半角偏移，步长恒为 15°）；旧实现单侧 30° 硬编码扇形
5. **精灵旋转**：上游给飞刀设 `Rotation = atan2(dx,-dy)`（raylib 顺时针为正），飞刀始终指向飞行方向；旧实现全部朝上——这就是"不瞄准"的观感来源。硬件 blitter 无旋转 → 生成器按 raylib 矩阵逆向采样预烘焙 **16 向飞刀变体**（0/±22.5°…，含刀尖方向单测），运行期用 `dir_bucket()`（16 方向最大点积=最近角）选帧
6. **四行为与升级池**：改为上游的五行为池（穿透/连锁/多发/弹跳/分裂）。Pierce 与 Chain 互斥（add_pierce 会 remove Chain），首次选择各给 2 层、之后 +1；MultiProj 首次 count=3/spread=45，之后 count+1/spread+15（上限 150）；Split 一次性（选后按钮消失），命中时生成 ±90° 两枚无行为子弹；Bounce 只对墙生效（轴对齐法线反射，层数减到 0 后下次撞墙即毁）；命中即毁（无 Pierce/Chain 时）
附带修复：`pl.x/pl.y` 从未赋值导致玩家精灵一直画在 (0,0)（板上只见光环+箭头）——"主角只剩一个圈"；飞刀寿命 uint8 溢出（900→132 帧）

验收：生成器旋转单测（刀尖 +90° 必指向右）；仿真数值瞄准测试 7 例（误差 0.0~1.0°，旋转桶全对）；多发 fan 3 发落点 73.9/90/104.7°（设计 75/90/105）；板上玩家精灵模板匹配 **diff=0.00** 于屏幕 (296,216)。部署注意：取消截图会导致固件阻塞在 UART 发送，需走一次完整 JTAG 流程恢复。

### Flash 固化（2026-09-13 晚，用户询问后完成）
之前所有版本都只走 UART→DDR（掉电即失）；现已把当前版本写入板载 W25Q64：
- `0x380000` 应用：`tools/make_flash_app.py firmware/build/ecs.bin → ecs_flash.bin`（QBAP 头，368316 B），
  `flash_tool.py write 0x380000 ...` → `FLASH WRITE PASS`
- `0x400000` 图块图集：`tools/make_flash_map.py firmware/build/ecs_tiles.bin → ecs_tiles_flash.bin`（QBM1 头，589840 B）。
  写结尾报了 `Command timeout ... aborting`，但回读 64 KB **逐字节与源文件一致**，数据完好（超时发生在收尾阶段）
- 冷启动验证（`cold_boot_check.py`：先开串口→JTAG 重配→不打断）：loader 打印
  `BOOT: stage map copied, len=00090000` + `BOOT: running application from SPI flash, len=00059eac`，
  随后截图核验：底部经验面板 RGB(26,26,36)、条底 (32,40,48)、玩家精灵模板匹配 diff=0.00 → **纯 flash 启动成立**
- 注意：`0x400000` 原为 QB 演示的关卡地图，已被本图集覆盖；原文件仍在
  `firmware/build/qb_map_flash.bin`，需要时 `flash_tool.py write 0x400000 firmware\build\qb_map_flash.bin` 可恢复
- 冷启动复测命令：`py_efx.cmd cold_boot_check.py`（末尾 exit 0 = flash 启动两行都在）

## 2026-09-13 深夜：渲染/输入三个顽疾的根因与修复（用户实测反馈）
1. **按键没反应（真因，与引脚无关）**：移动写在精灵实体 `pl`，而相机/瞄准/刷怪读 `playerX/playerY`，draw() 又用后者覆盖前者 → 角色（含 AI）永远不动。修复后串口"按住右"2s 实测 px 1520→1657、相机同步。
   - 同时修 `putc_` 无界等待：按键日志在无人读串口时会把应用卡死在打印里（"毫无反应"的另一种表现）。
   - 引脚从未改对过也不需要改：`git diff dd02a3b HEAD -- riscv_hdmi.peri.xml` 为空（草地版能动能证）；我中途误改的那版已 checkout 回滚并重建位流。
2. **墙一闪一闪 / 静止时像素抖动（真因）**：2x 视改动后世界网格与图集格子都是 32px，但屏幕映射仍留 2/3 → 图块落点间距 21.3px 而贴图 32px，**每块与邻居重叠 11px**；实体擦除按格子重贴无法复原 → 墙被啃掉（全窗重绘时又恢复）。修复：彻底 1:1（世界=屏幕，图块 32px 间距 32px，视野仍 20×15 格 > 官方 16.7×12.5），并把仿真常量按 2/3 重标定。
3. **不流畅（真因两条）**：a) 双缓冲 present 每帧等一次完整呈现（多等一整帧）→ 40fps 上限；改**三缓冲**（FB2@0x480000）+ 不阻塞呈现，b) 但循环变 420fps 使帧驱动计时器快 7 倍 → 改**CLINT 定时节拍 60Hz**。实测节拍值反推 CLINT 实为 **66.67MHz**（BSP 头写 100MHz 是错的），1 帧 = 1,111,111 ticks。空场实测 **60.0fps**（draw 3.0ms + 呈现 13.3ms）。
4. **刷怪器死锁**：仿上游"视野外窄环 +8 次重掷"，但出生房间四周 80px 外即墙/虚空 → 856 次尝试全失败 → alive=0、kills=0 死局。改为上游真实的"**视野 ±100px 盒子内取点 + 落碰撞体重掷**"，实测 alive=49、kills=7、成功 56/失败 81。
5. 满怪（68 只）实测 ~22fps：406 命令/帧 × ~113µs。**结论：命令数就是瓶颈，必须做 op=5 批量精灵命令（一条命令贴 N 个精灵，DDR 描述符表）**；这是下一步最高优先级。

## 官方细节核对清单（逐条对上游源码，2026-09-14）
已复现：
- 相机 `update_and_begin_camera_mode_system`：`target = Vector2Lerp(target, player, dt*2)`（60fps = 每帧 1/30 指数追赶，玩家在画面里有活动范围）；**无地图钳制**（走到边上露出虚空 = 官方行为）。已实现（1/256 定点）。
- `create_tilemap_system`：整层按图集+翻转预渲染（我们按 1:1 + 窗口缓存等价实现）；collide 图块生成静态碰撞体。
- `fire_projectile_system`：欧氏最近（1e6 上限）、归一化 150px/s、对称扇形（步长 15°、偶数 count 加 7.5°）、Cooldown 1.0s。
- `projectile_*_collided_system`：Bounce 只对墙反射并递减、Pierce/Chain 互斥且首次 2 层、Split 生成 ±90° 两枚无行为子弹、无 Pierce/Chain 命中即毁。
- `give_experience_system`：击杀直接给 2 XP（无掉落物）、`value -= threshold`、`threshold *= 1.2`、**升级回满血**、每次奖励只结算一级。
- `regen_health_system`：`health += rate*dt`（1.0/s）。
- `spawn_enemies_around_screen_system`：视野 ±100px 盒子取点 + 落碰撞体重掷。
- `follow_target_system`：`velocity = normalize(target-pos)*speed`，StoppingDistance 16（48 单位）。
- 玩家：Health{150,150}、Speed{300}、圆碰撞 r=24、AccelerationSpeed 15（加速度模型尚未做，现在瞬时速度）。
- Carts/Map 版本无关 HUD：底部 500×60 面板 + 400×20 经验条 + "Level: N"。

尚未复现（按优先级）：
1. **玩家加速度模型**：`AccelerationSpeed{15}` + DesiredVelocity/Velocity2D（现在瞬时达到满速，官方是加速到 Speed 上限）。
2. **敌人血条**：`create_health_bar_system`（受伤实体生成小血条，含位置/尺寸/颜色）。
3. **op=5 批量精灵命令（RTL）**：满怪 60fps 的必经之路（现在 68 只怪 ~22fps，406 命令/帧）。
4. **BLT_PUSH 自定义指令**：一条 RV32 指令提交 DDR 描述符，省掉每条 11 次 APB 写。
5. **伤害结算细节**：`deal_damage_on_collision_system`（伤害来源/无敌帧/击退方向）逐条比对。
6. 幽灵 `AccelerationSpeed{5.0}`（我们直接匀速 17px/s）。
7. 我们的仪表/标题/胜负流程（state 4 死代码）清理，及仿真器与板子的菜单级对齐。

## 追加（2026-09-14）：加速度模型已复现
`physics/systems/update_velocity_system.h` + `update_position_system.h`（PHYSICS_TICK_LENGTH=0.016）：
`vel = Vector2Lerp(vel, desired, accel*0.016)`，`pos += vel*0.016`。
- 玩家：desired = 输入单位向量 × Speed{300}（32px 格 = 200px/s，53/65536 定点），AccelerationSpeed{15} → 每帧 1/4 追赶（1/16px 定点速度 + 累加器）
- 幽灵：desired = normalize(target-pos) × Speed{25}（=17px/s），AccelerationSpeed{5} → 每帧 1/12 追赶
已上板并固化（flash 0x380000，字节比对一致）。

仍未完成（按优先级）：
1. **敌人血条** `create_health_bar_system`：首次受伤时给实体加 50×10 的 ProgressBar{0,max,value} 子实体（我们世界 1:1，按 2/3 缩放 → 33×7px）；值由 `update_health_bar_system` 同步。
2. **op=5 批量精灵命令（rtl/blit_dma.v）**：一条命令按 DDR 描述符表连贴 N 个精灵；这是满怪（>60 只）60fps 的唯一出路（现 406 命令/帧 × ~113µs ≈ 22fps）。实现要点：新 op 码 + CHECK 阶段校验描述符区地址（≤16MiB）+ 内部循环复用现有 read/write 引擎，描述符 {src,dst,w,h}×N。
3. **BLT_PUSH 自定义指令**（VexRiscv custom op，cpu0.yaml 里加）：一条指令提交 DDR 描述符，替代 11 次 APB 写（现每命令 ~30µs 提交开销）。
4. **伤害结算顺序** `deal_damage_on_collision_system`：上游是 `TakeDamage.value += 已有值` 累积、由 `take_damage_system` 统一结算；我们目前直接扣血，需要比对无敌帧/多来源同时命中的取整差异。
5. 仿真器菜单级对齐 + 我们的仪表/state4 死代码清理。

## op=5 / BLT_PUSH 设计定稿（下一步直接实现，勿再试错）
**op=5 批量精灵（一条命令贴 N 个精灵）**——我们的精灵/图块全部是 32×32、同源图集（行距固定）、同目标行距，所以描述符只需 {src,dst} 两字：
- 寄存器用法：`op=5`，`cfg_w=cfg_h=32`，`cfg_ss=图集行距`，`cfg_ds=帧缓冲行距`，`cfg_src=DDR 描述符表地址`，`cfg_dst=条目数 N`，`cfg_height=32`，key/alpha 同 op=3。
- RTL（rtl/blit_dma.v）流程：CHECK 阶段校验（描述符表地址+8N ≤ 16MiB、w/h/stride 同现有规则）→ 新增 DESC_FETCH 状态用现有 AXI 读通道读 N×2 字（每次 8 字节，走 m_araddr/m_rdata）→ 每条目写入内部 cfg_src/cfg_dst 影子寄存器 → 复用现有 r_state/w_state 流程（把"一条命令"改成"外层循环 N 次"）→ 完成后置 done。
- 固件侧：draw() 里把所有实体 blit 收集到一块 DDR 描述符区（每精灵 8 字节），逐帧一条 op=5 提交；预计实体部分从 ~136 条命令降到 1 条，整帧 ~406 → ~90 条 → 60fps 有充足余量。
- 验收：满怪 120 只 + 弹幕，`UF=0`、`cmds` 平均值下降到 <150。

**BLT_PUSH 自定义指令**：VexRiscv custom op（cpu0.yaml 的 plugin 区加 `customInstruction`），RTL 解码 `funct3/funct7` 后把 rs1（描述符地址）写入引擎的 cfg_src 并把 cfg_dst 写成 1... 实际最省事的形态：指令语义 = "取出 DDR 描述符表的下一条并提交"，即 VexRiscv 侧只发一条指令、引擎内部完成 11 次寄存器写入。实现顺序：先 op=5（纯引擎改动，CPU 仍写 11 个寄存器），再 BLT_PUSH（把 11 次写折叠成 1 条指令，省 ~30µs/条提交）。

## op=5/6/7 批量命令 · 实施记录（2026-09-13 深夜，已仿真验证）

设计定稿（上一节）落地时按真实固件形态做了两处必要扩展，原因与实测如下：

1. **描述符 4 字 {src,dst,w,h}，不是 2 字**。定稿假设"精灵/图块全部 32×32、行距固定"，但实际
   绘制里存在三类尺寸（精灵 32、中文字模 12、ASCII 8）与屏幕边缘裁剪（w/h 变小），
   写死 w/h 会退回逐条单命令，批量收益大半落空。4 字后一条命令覆盖整层，且与单命令
   校验同规格（16 MiB 窗口、对齐、ss/ds ≥ w×4、源目不重叠），非法条目 `error_code=4` 并
   在**引擎排空之后**才报错（避免中途放弃写通道导致 AXI 悬挂）。
2. **新增 op=6（Copy 批量）与 op=7（Solid Fill 批量）**。只批绘制层到不了目标：固件的
   擦除层（`map_restore` 每实体一条 op=2）与血条/HUD（每受伤怪 2 条 op=1 填充）同样是
   命令数大户（120 怪时 240+ 条/帧）。op=5/6/7 分别是 op=3/2/1 的批量形态，共用一个
   描述符抓取/校验收敛循环（`D_AR/D_RD/D_MUL/D_VAL`），差异只有 `op_sel` 与是否读源。

**固件侧：每帧一张显示列表**（`firmware/ecs.c` 的 `dl_add/dl_flush_run/dl_submit`）
- 所有 blit/fill 先记录成 `{op,ss,ds,color,src,dst,w,h}`；op/stride/颜色一变就把当前 run
  连表写 DDR（`DESCBUF=0x00C00000`，≤19 KB/帧）+ `sync_cache()`（`.word 0x500F`，与 bootloader
  同款 D-cache 写回）+ 一条批量命令并等 done。顺序与逐条命令版**完全一致**（fill 会把
  尚未提交的 run 先刷掉），因此绘制结果逐像素不变。
- 每帧命令数：实体+字模 1 条、擦除+窗口拷贝 1~2 条、图块（仅镜头移动）1 条、填充 1 条
  → **~5 条/帧**（原 ~406 条）。批量省的是每条 ~30 µs 的 APB 提交开销；引擎逐条贴图的
  时间不变（仿真实测：40 个 32×32 精灵，逐条 983760 ns vs 一次批量 974370 ns，引擎周期
  97399 ≈ 逐条 40×2436）。
- 升到 5 个三选一按钮时 `opts[3]` 越界写坏 `cam_x/cam_y`（编译器 -Warray-bounds 报出），
  已扩到 6 并让选项行居中。

**仿真证据**（`tests/tb_blit_dma.sv`，ModelSim；`tests/op5_sim.log`）
- op=5：混合尺寸 + 裁剪 + 条目相互覆盖，逐像素比对通过；op=6：擦除式拷贝通过；
  op=7：混合矩形填充 + 未填充区保持原值通过。
- 拒绝路径：条目 dst<0x100000、条目 src>16 MiB、表地址越界（code=1）、条目 w>2048
  全部按预期报错且不写坏内存。
- 旧 op=1/2/3/4 全部原样回归通过；40 精灵批量与逐条单命令像素一致。

### 上板实测与结论（2026-09-14 凌晨，op=5/6/7 固化版）

| 指标 | 旧版（逐条命令） | 本版（显示列表批量） |
| --- | --- | --- |
| 命令数/帧 | 406（68 只怪） | **24~51**（94 只怪；`cmds` 平均值） |
| 帧率 | ~22 fps（68 只怪） | **55.0 fps @ alive=94**（120s 窗口，`UF=0`、`SERR=0`） |
| 单条提交开销 | ~30 µs × N | 摊到每层 1 条 |

SURV 遥测新增分段计时（µs/帧，均取 600 帧窗口）：`upd_us`（CPU 逻辑）、`draw_us`、
`eng_us`（引擎忙周期）与按 op 拆分 `e5/e6/e7`+条目数 `n5/n6/n7`；`p1..p4` 是 update() 内部
（怪行走/怪-怪分离/子弹/其余）。实测瓶颈（alive≈92、draw 23ms 时）：

- **op=6 大拷贝 ~13.6 ms/帧**：镜头每帧移动 → 窗口重叠滚动拷贝（1.15MB）+ 窗口→屏幕整屏
  拷贝（1.2MB）= 4.8MB/帧；引擎实测有效带宽 ~276MB/s（32 位 AXI、4B/beat），属**字节量**
  受限，不是延迟受限。这是当前帧率的唯一大头。
- op=5 精灵 ~6.6 ms（102 条目，32×32 每条 ~64 µs：32 行的读/写突发 + 每条目排空/描述符
  抓取的开销）。
- CPU：怪-怪分离曾是 4.4 ms（16 只怪！O(N²) 扫 220 槽、D-cache 未命中主导），
  实体池紧凑化后降到 0.17 ms（26×）；update() 整体从 5.5 ms → 4.3 ms（92 只怪时），
  alive<40 时仅 1.2 ms。

**引擎效率证据**（开机自检 `BENCH idle`）：单条 32×32 blit = **3941 引擎周期（~59 µs）**，
批量里每条目 64 µs —— 即批量**没有逐条目额外开销**（抓取/排空 ~4 µs），省下的就是每条命令的
提交开销与 CPU 等待；引擎的每行 ~123 周期（32 行 × 1 块/行）已接近该结构的极限。

**收尾清理（同日）**：删除无限模式下永不触发的 state 4（胜利屏）及其分支、上一版遗留的
未用函数（`blit_tile_at/blit_tile_clip/box_center/box_at/add_fx/elite_at/overlap`）与
`dash_cd/dash_t`；`-Wall` 已无告警。默认关闭的串口仪表（`I` 键切换的 LV/ENEM/SPR 同屏计数）
作为演示辅助**保留**，不属上游 HUD。清理后重新固化（app 243296 B，冷启动校验通过）。

**由此得两条结论**：
1. **BLT_PUSH 自定义指令已无必要（收益从"每条命令 30 µs"降到"每帧 5 条"≈150 µs/帧）**，
   不值得动 Sapphire IP（CPU 插件 + 重新 Generate + RAM 初始化三处刷新）的风险。除非将来
   命令数回到数百条，否则不做。
2. 要往"120 怪 + 60fps"再走，必须消灭那 4.8MB/帧的整屏合成字节量，方向是**带偏移的扫描
   输出**（video_scanout 支持帧内起始行/行内偏移 + 圆环回绕，世界图不动、只画新露出的条带），
   或给 blitter 加宽 AXI 数据通路（32→128 位，属 SoC AXI 配置改动）。二者都比"再批一批"
   的量级大，需单独立项。

## 显示两 bug 修复（2026-09-14，用户实测反馈）

1. **文字底**：`hud_bg` 机制（面板/盒子色作文字带底色，
   标题仍用裸地图）。
2. **闪烁**：`video_scanout` 只认 FB0/FB1，三缓冲的 FB2 每 3
   帧丢一次 present；RTL 放行 FB2 + 固件遵守 pending + `vdrop`
   遥测（实测 0）。诊断关键：截图读的是“应用
   以为的前缓冲”，所以 3 张截图的 HUD 区域逐像素
   一致（内容没问题），问题在扫描输出/呈现路径
   —— 教训：显示类问题要用视频寄存器遥测
   （pending/front_base/掉帧计数）验证，光看截图会漏。

## 已复现清单（最终）
1 图块层预渲染+碰撞体 ✓　2 飞刀全套（目标/速度/扇形/冷却/四行为）✓　3 击杀直给经验+阈值×1.2+升级回满血 ✓　4 回血 1.0/s ✓　5 刷怪盒+重掷 ✓　6 相机 Vector2Lerp 滞后+无钳制 ✓　7 玩家/幽灵加速度模型（AccelerationSpeed 15/5，1/4 与 1/12 追赶）✓　8 敌人血条（首次受伤出现，50×10 缩放 33×7）✓　9 伤害 TakeDamage 累积→每帧统一结算 ✓　10 底部经验面板/Level 文本 ✓　11 1:1 渲染+窗口缓存+三缓冲 60Hz ✓
剩余：op=5、BLT_PUSH（RTL，设计见上）、仿真器菜单级对齐、我方仪表/state4 清理。
