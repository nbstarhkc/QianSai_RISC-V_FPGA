# Kit 史诗风格化 · 批量重生成提示词（v1）

> 交付给图像生成 agent 的完整提示词包。目标：把 `src_original/`（Survivors
> Roguelike Kit 1.7，283 张 Q 版像素素材）整体重做为**史诗暗黑风**——同一个
> 角色/怪物/道具，画风从"可爱 chibi"升级为"炫酷史诗"，游戏整体气质拉满。
>
> 文件夹结构：
> ```
> art/kit_epic/
> ├── PROMPTS.md            ← 本文档（提示词总包）
> ├── generate_list.json    ← 要生成的 249 张清单（含宽高+类别，以此为准！）
> ├── stale_list.txt        ← 32 张游戏不读的旧残留（不要生成）
> ├── sizes.json            ← 全部 283 张原图宽高（参考用）
> └── src_original/         ← 原素材副本（作参考图/结构对位用）
> ```
>
> **用量核实（2026-10-08 构建管线审计）**：283 张 PNG 里只有 **249 张**
> 进游戏（70 张图集单元 + 48 动画帧 + 130 特效/阴影/溶解 + 1 地面）。
> 32 张是上一轮导出的重复命名残留（如 034_bat1.png，与现行 035_bat1.png
> 同图不同名）、1 张 contact 预览、3 张 gif 预览——**都不要生成**。
> 另：id 057_firstlevel 是打包但从不绘制的死重，也已排除。

---

## 0. 使用方式（给批量 agent 的作业规程）

1. **逐张对照生成**：任务清单以 `generate_list.json` 的 249 个键为准；
   每个任务 = 读 `src_original/<文件名>` 作参考图（结构/姿态/构图对位）+
   下方对应类别的英文提示词 + 该资产的"主题行"（§5 表格）。
2. **输出**：同名 PNG，宽高必须与 `sizes.json` 中该文件完全一致（游戏渲染
   管线的裁剪盒/图集打包/半像素锚点都绑死尺寸，改尺寸=游戏内错位）。
3. **缩放管线**：AI 直接生成 32×32 会糊。统一：
   **按目标尺寸的 8 倍生成（如 32×32→256×256）→ 最近邻（nearest-neighbor）
   缩小 8 倍 → 去杂散像素**。生成时提示词里写明目标像素栅格（如
   "32×32 pixel-art grid, chunky pixels"），让模型在 256×256 里用 8×8 的
   大像素块作画。
4. **透明底**：纯 RGBA 透明背景（不要白底再抠图——像素图抠图会留边）。
   提示词统一带 `isolated on transparent background`；若模型不支持透明，
   生成纯黑底(#000000)后用脚本转透明。
5. **命名与数量**：文件名一字不改、一一对应（见 sizes.json 的 283 个键）。

---

## 1. 全局风格圣经（每条提示词开头都要拼接这段）

```
EPIC DARK-FANTASY PIXEL ART. Same character/design as the reference image,
reimagined in a dramatic epic style: heroic silhouettes, glowing rim light
(cool cyan or warm gold), luminous energy accents, runic glow, rich jewel-tone
palette (deep indigo/purple shadows, saturated crimson/gold/cyan highlights),
subtle volumetric glow around light sources, crisp clean pixel edges with
no anti-aliasing, nearest-neighbor pixel art, [TARGET]×[TARGET] pixel grid
with chunky pixels, isolated on transparent background, game sprite asset,
masterpiece quality, consistent art set style: single light source from
upper-left, painterly shading with 4-6 color ramps per material.
```

**风格对照表（中文说明）**：

| 原风格 | 史诗化方向 |
|---|---|
| Q 版三头身 chibi | 保持头部比例辨识度，但轮廓英雄化：披风/护甲发光纹路、武器附能 |
| 柔和马卡龙色 | 宝石色系：深靛阴影 + 猩红/鎏金/冰青高光 |
| 平涂可爱脸 | 保留表情辨识度，眼神加发光高光，表情更凌厉 |
| 暗色符文技能环 | 保留暗铁环轮廓（UI 一致性），符文改为发光蚀刻 + 能量溢出 |
| 纯色魔法球 | 能量核心 + 外层等离子湍流 + 尾迹粒子 |
| 绿色平地形块 | 保留可平铺结构，加史诗草甸质感：苔藓层次、发光小花、暗角 |
| 单色阴影椭圆 | 保持柔边灰椭圆不变（引擎锚定件，见 §4G） |

**全套一致性规则（set consistency）**：全 283 张必须像出自同一位画师——
统一左上光源、统一色板（阴影#1a1033 系、主色饱和、高光偏青白）、
统一描边风格（暗色 1px 轮廓+内侧 1px 发光边）。

---

## 2. 硬性约束（违反=游戏内损坏，必须逐条检查）

| # | 约束 | 原因 |
|---|---|---|
| C1 | 宽高逐张等于 `sizes.json` | 渲染引擎裁剪盒/图集/锚点绑死尺寸 |
| C2 | 文件名与 `src_original/` 一字不差 | 构建脚本按名打包图集 |
| C3 | RGBA 透明底，主体外零像素 | 透明块跳过优化+半透明行是引擎特性 |
| C4 | 像素边缘干净（无 AA 毛边） | 最近邻采样下毛边=脏边 |
| C5 | 死亡帧 `_0/_8/_16` 是同一怪物的三段溶解（见 §4F） | 18 帧死亡溶解由这 3 张插值生成 |
| C6 | 阴影类（`*_shadow*`/`PlayerShadow*`）保持灰度软椭圆 | 引擎脚底锚定柔边投影 |
| C7 | 动画帧 00-15 主体位置/脚底基线逐帧一致 | 64×64 帧序列换帧不跳动 |
| C8 | 图标保留"圆形暗环"外轮廓 | UI 网格里大小观感一致 |

---

## 3. 分类提示词模板（英文主文，[SLOT] 换主题行）

### A. 英雄全身像（024_fighter / 026_assassin / 028_mage，32×48）
```
{STYLE_BIBLE with TARGET=32x48, portrait orientation}
[SLOT_A: e.g. "Epic warrior hero, full body, 3/4 facing left, battle stance,
glowing rune-forged greatsword, ornate gold-trimmed plate armor with cyan
energy seams, tattered crimson cape flowing, determined expression"]
Readable at tiny scale: bold silhouette, minimal fine detail, 4-6 color ramps.
Feet anchored at bottom edge of the canvas.
```

### B. 英雄立绘（025/027/029_*_portrait，64×96）
```
{STYLE_BIBLE with TARGET=64x96}
[SLOT_A 的英雄描述] + close-up bust portrait, dramatic heroic angle,
glowing eyes with cyan flare, detailed armor engraving, epic background
vignette absorbed into transparency at the edges.
```

### C. 英雄动画帧（animation/<Hero>_00..15.png，64×64）
```
{STYLE_BIBLE with TARGET=64x64}
Same epic hero design as reference. Sequence [N/16]: [00-07 idle breathing
loop, 08-15 running cycle — 见 §5C 逐帧描述]. Character centered, feet
baseline identical across all 16 frames, weapon glow trail consistent.
Pixel-exact same costume/colors in every frame.
```
**交付要求**：3 角色×16 帧（00-07 idle 呼吸循环、08-15 跑步循环），可附回
`<Hero>.gif` 预览（仅预览用，引擎不读 gif）。

### D. 技能图标（000-009 + effects/技能图，32×32 系）
```
{STYLE_BIBLE with TARGET=32x32}
Epic skill emblem: dark forged-iron round medallion ring (keep ring
silhouette), [SLOT_D: e.g. "twin crossed spectral blades glowing cyan"],
runic glow etched into the ring, energy wisps escaping the frame,
centered composition, bold readable glyph shape.
```

### E. 被动图标（010-023，32×32）
```
{STYLE_BIBLE with TARGET=32x32}
Epic passive attribute medallion: dark crimson-tinted iron ring (keep ring
silhouette), [SLOT_E: e.g. "glowing red greatsword glyph for Might"],
luminous glyph with ember particles, centered, instantly readable at 32px.
```

### F. 怪物精灵（030-051 系，32×32 为主，见 sizes.json）
```
{STYLE_BIBLE with TARGET=size from sizes.json}
[SLOT_F: e.g. "Evil cherry monster, round body with mischievous grin,
leaf stem on top"] — epic villain restyle: menacing glow, dark aura wisps,
glowing eyes, same species/pose/orientation as reference image.
Bold silhouette readable at tiny scale.
```

### G. 魔法弹（*_magic，32×32）
```
{STYLE_BIBLE with TARGET=32x32}
Epic magic projectile orb: [SLOT_G: e.g. "blue arcane energy"], molten
plasma core, swirling energy turbulence layers, radiant glow halo,
tiny trailing spark particles, centered, symmetric.
```

### H. 死亡溶解关键帧（effects/*_death_0/_8/_16）
```
{STYLE_BIBLE with TARGET=size from sizes.json}
[Epic monster design as §F 描述], death dissolve keyframe at phase
[SLOT_H: 0 = intact just struck, glowing ember cracks spreading;
8 = half body dissolving into glowing ash and embers, silhouette crumbling;
16 = mostly embers and glowing fragments, few solid pieces left].
Same silhouette origin as the living sprite; embers glow warm orange/cyan.
```

### I. 阴影（effects/*_shadow / PlayerShadow* / PropShadow*，42×10 等）
**注意**：这类**不做史诗化**，保持原样或等价重绘：
```
Soft dark-gray elliptical ground shadow on transparent background,
feathered edges, pure grayscale, low opacity (~40%), no color.
```

### J. 地形/地面（053-059_terrain_*、052/057_firstlevel、ground/grassland 256×256）
```
{STYLE_BIBLE with TARGET=size from sizes.json}
[SLOT_J: e.g. "grass terrain tile, top-down 2x2 pixel-game perspective"]
Seamless tileable edge-to-edge. Epic grassland: layered moss tones, tiny
glowing flowers, subtle magic sparkle, dark vignette corners, same tile
structure as reference (obstacle pixels in same positions: rocks/grass tufts).
```

### K. 道具（061-070 系，24×24 为主）
```
{STYLE_BIBLE with TARGET=24x24}
[SLOT_K: e.g. "gold coin purse overflowing with glowing coins"],
epic loot aesthetic: radiant glow, sparkle highlights, bold silhouette
readable at 24px, centered.
```

### L. 世界内技能特效（effects/BothSide.png 等 11 张，32×30 系）
```
{STYLE_BIBLE with TARGET=size from sizes.json}
[SLOT_L: e.g. "twin spectral blade arcs, symmetric left-right crescent
slashes, cyan energy trails with motion streaks"],
in-game effect sprite, strong glow, dynamic motion feel, transparent bg.
```

---

## 4. 主题行总表（[SLOT] 换成这里的内容）

### A/B. 英雄（6 张 + 动画帧共用设计）
| 文件 | 主题行 |
|---|---|
| 024/025 Fighter | Epic warrior hero, greatsword, gold-trimmed plate armor with cyan energy seams, tattered crimson cape |
| 026/027 Assassin | Epic shadow assassin, twin glowing daggers, dark hooded leather armor with purple rune stitching, cyan ghost-flame wisps |
| 028/029 Mage | Epic arcane mage, glowing runic staff, dark indigo robe with gold sigils, floating mana orbs, cyan arcane aura |

### D. 技能图标主题（000-009 + effects 同名技能图）
| 文件 | 主题行 |
|---|---|
| bothside | twin crossed spectral blades glowing cyan |
| effect(001) | pure white light burst core |
| bouncing | golden fireball with spiral flame rune |
| chain | dense blue starlight burst cluster |
| circularattack | molten gold sun-orb with flame corona |
| circularmotion | rotating cyan rune-clockwork ring |
| fourcorner | twin corner anchor beacons (4-way symmetric) |
| insidescope | crimson blood-moon sphere with dark core |
| random | golden blade raining down with light pillar |
| tonearest | silver-blue rapier with cyan speed streaks |

### E. 被动图标主题（010-023）
| 文件 | 主题行 |
|---|---|
| might | glowing red greatsword glyph (力量) |
| armor | dark red plate armor glyph (护甲) |
| hpmax | crimson heart with ember glow (生命上限) |
| recovery | glowing crimson cross with holy light (回复) |
| cooldown | crimson hourglass with falling time-sand (冷却) |
| area | crimson expanding aura ring glyph (范围) |
| skillspeed | crimson winged boot speed glyph (技能速度) |
| duration | crimson clock dial glyph (持续) |
| amount | crimson multi-arrow volley glyph (数量) |
| movespeed | crimson double chevron speed glyph (移速) |
| magnet | crimson horseshoe magnet glyph (磁力) |
| growth | crimson radiant growth sprout glyph (成长) |
| greed | golden coin pile with ember glow (贪婪) |
| curse | dark crimson horned skull glyph (诅咒) |

### F. 怪物主题（42 个精灵格，按种归并）
| 种 | 主题行 | 说明 |
|---|---|---|
| CherryMonster | evil cherry, mischievous grin, leaf stem | 红樱桃恶魔 |
| ClockMonster | haunted clock with single eye, brass gears | 发条眼钟 |
| CompassMonster | void vortex compass, purple dark energy swirl | 紫漩涡罗盘 |
| GarbageMonster | golden sun-blob garbage beast, single eye, spiky rays | 金色垃圾太阳兽 |
| Bat1 | blue ice bat, glowing eyes, spread wings | 蓝冰蝠 |
| BoyFairy | green forest fairy boy, leaf wings | 绿精灵少年 |
| Crow | dark shadow crow, glowing red eyes | 暗影乌鸦 |
| CrystalHealerFairy | cyan crystal healer fairy, gem wings, healing light | 水晶治疗精灵 |
| EyeBall1 | giant bloodshot eyeball monster, tendrils | 巨眼怪 |
| Fairy | pink arcane fairy girl, butterfly wings | 粉仙女 |
| FlameDancerFairy | flame dancer fairy, fire hair and wings, ember trails | 火舞精灵 |
| FlySkull1 | flying skull with bat wings, spectral flame | 飞骷髅 |
| ForestGuardianFairy | forest guardian fairy, antlers, vine armor | 森林守护精灵 |
| FrostCrystalFairy | frost crystal fairy, ice shard wings, snow aura | 冰晶精灵 |
| Gear1 | dark iron gear construct, glowing core | 齿轮机兵 |
| Ghost | pale spectral ghost, tattered shroud, cyan glow | 幽灵 |
| PinkFairy | pink medic fairy, glowing cross, small wings | 粉医疗精灵 |
| Slime1 | toxic green slime, bubbling acid surface | 绿酸液史莱姆 |
| PencilMonster | cursed pencil golem, sharpened tip, graphite dust | 铅笔魔像 |
| RockMonster | rocky spider-limb monster, glowing magma cracks | 岩石蛛怪 |
| SkullMonster | ancient battle skull, rune-etched, dark flames | 符文骷髅 |
| WoodMonster | haunted treant, glowing amber heartwood | 树精 |
| (root 重复格) | 同种取同设计，姿态/朝向按原文件对位 | bat1×2、slime1×2 等多格 |

### G. 魔法弹主题（5 张）
| 文件 | 主题行 |
|---|---|
| bluemagic | blue arcane plasma orb |
| greenmagic | toxic green acid orb |
| redmagic | crimson fire orb |
| snowmagic | ice-blue frost orb with snow crystal core |
| pinkmagic | pink holy light orb with cross spark |

### J. 地形主题
| 文件 | 主题行 |
|---|---|
| ground/grassland.png (256×256) | seamless epic grassland meadow tile, top-down |
| terrain_0..5 (32×32) | 同款草甸平铺变体，障碍物像素位置与原图一致（岩石/草丛/蛛网/石块） |
| firstlevel (128×72 系) | 关卡地图底图（按原图构图） |

### K. 道具主题（6 种 15 格）
| 种 | 主题行 |
|---|---|
| Exp40/Exp60（missing_exp） | cyan crystal experience gem (two sizes of glow) |
| Prop | wooden supply crate with iron trim |
| Purse | gold coin pouch overflowing |
| ReplyHp | roasted drumstick with holy light (heal) |
| Suck | dark gravity orb with purple energy swirl (magnet pickup) |
| TreasureBox | golden treasure chest with glowing seams |

### L. 世界内技能特效主题（11 张）
| 文件 | 主题行 |
|---|---|
| BothSide | twin crescent blade arcs, left+right symmetric |
| Bouncing | bouncing fireball trail sprite |
| Chain | chain-lightning link sprite |
| CircularAttack | circular flame ring sweep |
| CircularMotion | rotating orbit blade sprite |
| FourCorner | 4-way corner anchor beacon |
| InsideScope | inner-range blood aura ring |
| Random | random-strike light pillar |
| ToNearest | homing missile blade with streak |
| SlowBuff | slow-debuff frost mist |
| Prop | pickup prop glow sprite |

---

## 5. QA 验收清单（批量 agent 交付前自查）

- [ ] 283 张齐、文件名逐一比对 `sizes.json` 的键
- [ ] 每张宽高 == `sizes.json` 值（脚本可验）
- [ ] 每张 RGBA、透明底、无白边/黑边
- [ ] 无抗锯齿毛边（放大 8 倍看边缘应是硬像素台阶）
- [ ] 死亡 3 连（_0/_8/_16）轮廓同源、溶解递进
- [ ] 阴影类保持灰度软椭圆
- [ ] 动画帧 16 连脚底基线一致、颜色逐帧一致
- [ ] 图标保留圆形暗环轮廓
- [ ] 全套左上光源、色板统一（抽查 3×3 交叉对比）
- [ ] 缩到 32×32 实际大小目视可辨（怪物种类/图标类别一眼可认）

---

## 6. 交付

生成完成后输出目录建议：`art/kit_epic/generated/`（保持原目录结构），
另附一张 `contact.png` 拼图（同 src_original/contact.png 的排布）方便
人工目检。接入游戏时按 `AGENTS.md` 的素材流程走（图集重打包 +
`sync_cache()+blit_textures_changed()`）。
