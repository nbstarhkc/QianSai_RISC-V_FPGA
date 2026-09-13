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
