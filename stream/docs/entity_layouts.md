# 五款实体热字段 / SoA 布局

玩法、字段值、池容量不变。只改**内存布局/扫描方式**。

## rRootage

| 池 | 旧 | stream |
| --- | --- | --- |
| Foe 1024×224B AoS | `foes[]` 全槽扫 | `BulletSoa` dense `live_idx[]` + 热平行数组 |
| 冷态 morph/BML | 在 Foe 尾 | 仍留 Foe（`FoeHot` 只镜像热字段） |
| Frag 512 | AoS `Frag` | `FragSoa`（entity_soa.h） |
| Shot 64 | AoS `Shot` | `ShotSoa` |
| 绘制 | 每帧 get_deg + float 除 | `DrawList` 缓存 ang；`st_drawlist_submit_d2` 与旧 d2_shape **同表达式** |

同步点：spawn/kill/BML 后 `st_foe_import*`；move 后 `st_foe_export*`。
BATTERY 不进弹体 dense 表（与旧 drawBullets 跳过 BATTERY 一致）。

## Kit

`KEnemy` 32B×384 已紧凑 + `foe_live_flag` 式影子（AGENTS）。热字段顺序维持
spc/位置/速度/伤害优先；冷字段（成长缓存可再拆）不进扫描。

## Shmup / QB / ECS

共用 `hw.c` 提交路径自动吃 **64bit 双像素写**（本支硬件）。
实体池保持原 struct 以免改玩法；扫描可仿 `FragSoa` 拆 x/y/mx/my/cnt/live。

## 禁止

- 改 `BML_MAX_STACK`/`CMD_MAX_IMPL`/池上限
- 改字段数值语义或命令顺序
- 在 SoA 迁完前动 `desc_hash=81b3d2084fa82a52`
